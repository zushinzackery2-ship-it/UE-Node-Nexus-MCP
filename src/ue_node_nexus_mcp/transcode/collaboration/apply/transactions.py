"""Durable apply requests, native receipts and atomic publication metadata."""

from __future__ import annotations

from copy import deepcopy
import time
from uuid import uuid4

from ...blueprint.node_ids import GRAPH_SECTIONS
from ...storage.paths import object_path
from ...errors import SyncError
from ...sync.project import apply_operation
from ..semantic.snapshot import from_raw
from ...storage.io import atomic_write, canonical, digest
from ..store.refs import move_ref
from .receipt import verify_request
from .failure import describe as describe_failure
from ....diagnostics.contracts.workflows import retain_record, stored_fields


def save(workspace, record: dict) -> None:
    roots = [record[key] for key in ("source", "candidate", "target", "published") if record.get(key)]
    record["generation"] = workspace.store.put_record("apply", record["id"], record, roots, record.get("generation", 0))
    directory = workspace.store.root / "transactions" / record["id"]
    atomic_write(directory / "apply.json", canonical(record))
    workspace.store.event("apply", workspace_id=workspace.state["id"], apply_id=record["id"], phase=record["phase"], asset=record["asset"])


def request(workspace, item: dict, source: str, candidate: str, target: str, observation: dict, options: dict, *, consume=True) -> dict:
    from ..jobs.state import current_id

    identifier = uuid4().hex
    directory = workspace.store.root / "transactions" / identifier
    payload = deepcopy(item["payload"])
    payload.update(apply_id=identifier, collaboration_version=1, repository=str(workspace.store.root), dry_run=False,
                   compile=options.get("compile", True), save=True, out_dir=str(directory / "after"))
    live = observation["revisions"].get(item["asset"])
    if live:
        payload["expected_revision"] = live["revision"]
    else:
        payload["expected_absent"] = True
    read_set = []
    entries = workspace.history.entries(target)
    for dependency in item["dependencies"]:
        revision = observation["revisions"].get(dependency)
        if not revision:
            raise SyncError("read_set_missing", "dependency needs a fresh observation", dict(asset=item["asset"], dependency=dependency))
        snapshot = workspace.store.objects.data(entries[dependency], "snapshot")
        read_set.append(dict(asset_path=dependency, kind=snapshot["semantic"]["kind"], expected_revision=revision["revision"]))
    payload["read_set"] = read_set
    operation = apply_operation(item["kind"])
    if item["kind"] == "scene":
        plan = dict(item["scene_plan"], request_token=identifier)
        plan_file = directory / "plan.json"
        atomic_write(plan_file, canonical(plan))
        payload.update(plan_file=str(plan_file), out_file=str(directory / "after" / "scene.json"),
            scene_plan=plan, selector=dict(plan["selector"], map_path=plan["map_path"]), asset_path=plan["map_path"])
        operation = "scene_apply"
    record = dict(id=identifier, workspace_id=workspace.state["id"], asset=item["asset"], kind=item["kind"], phase="prepared",
                  source=source, candidate=candidate, target=target, request=payload, operation=operation,
                  interface_changed=bool(item.get("interface_changed")),
                  request_digest=digest(payload), generation=0, response=None, consume=consume,
                  job_id=current_id(), requested_at=time.time())
    save(workspace, record)
    return record


def envelope(value) -> dict:
    if not isinstance(value, dict):
        return dict(ok=False, error=dict(code="protocol_mismatch", message="bridge returned a non-object response"))
    return value


def verify(workspace, record: dict, receipt) -> dict | None:
    """A receipt counts only for the request, asset and schema it names."""
    if not isinstance(receipt, dict):
        return None
    if receipt.get("apply_id") != record["id"]:
        raise SyncError("receipt_invalid", "receipt belongs to another execution",
                        dict(apply_id=record["id"], received=receipt.get("apply_id")))
    verify_request(record, receipt)
    after = receipt.get("after")
    if isinstance(after, dict):
        reported = after.get("asset_path")
        if reported and object_path(reported) != record["asset"]:
            raise SyncError("receipt_invalid", "receipt reports another asset",
                            dict(apply_id=record["id"], expected=record["asset"], received=reported))
        key = after.get("schema_key")
        if key and workspace.schema and key != workspace.schema.key:
            raise SyncError("schema_stale", "result was produced under another schema environment",
                            dict(apply_id=record["id"], expected=workspace.schema.key, received=key))
    return receipt


def execute(bridge, workspace, record: dict) -> dict:
    record["phase"] = "applying"
    save(workspace, record)
    try:
        response = envelope(bridge(record["operation"], record["request"]))
    except (OSError, SyncError) as exc:
        response = dict(ok=False, error=dict(code="transport_lost", message=str(exc)))
    record["response"] = response
    retain_record(record, response)
    receipt = (response.get("data") or dict()).get("receipt")
    error_code = (response.get("error") or dict()).get("code")
    preflight_error = error_code in ("stale_target", "protocol_mismatch", "save_required", "idempotency_mismatch")
    if preflight_error and isinstance(receipt, dict) and not receipt.get("apply_id"):
        receipt = None
    if not receipt and not preflight_error and (not response.get("ok") or not response.get("data")):
        try:
            recovered = envelope(bridge("transcode_recover", dict(apply_id=record["id"], repository=str(workspace.store.root))))
            receipt = (recovered.get("data") or dict()).get("receipt")
            if not record.get("runtime_diagnostics"):
                retain_record(record, recovered, origin="recovery_probe")
        except (OSError, SyncError):
            receipt = None
    record["receipt"] = verify(workspace, record, receipt)
    if receipt and receipt.get("phase") == "ue_committed":
        record["phase"] = "ue_committed"
    elif receipt and receipt.get("phase") in ("rolled_back", "rejected"):
        record["phase"] = receipt["phase"]
    elif preflight_error:
        record["phase"] = "rejected"
    else:
        record["phase"] = "recovery_required"
    save(workspace, record)
    if record["phase"] != "ue_committed":
        from .observe import forget

        # UE either rolled this back or is holding a state nobody recorded; the
        # remembered package evidence no longer describes what it now has. A
        # rejected precondition says the same of whichever guarded asset failed
        # it, and the bridge checks the target before any dependency.
        guarded = [record["asset"]] + [row["asset_path"] for row in record["request"].get("read_set", [])]
        forget(workspace.store, guarded)
        error = response.get("error") or dict()
        origin = dict(asset=record["asset"])
        plan = record["request"].get("plan", [])
        if plan and all(verb.get("op") == "refresh_function_calls" for verb in plan):
            functions = sorted(set(verb["function"] for verb in plan))
            origin.update(stage="refresh_function_calls", functions=functions)
            if len(functions) == 1:
                origin["function"] = functions[0]
        raise SyncError(error.get("code", "recovery_required"), error.get("message", "execution did not produce a committed receipt"),
                        dict(apply_id=record["id"], phase=record["phase"], **describe_failure(workspace, record, response),
                             stale=(response.get("data") or dict()).get("stale"), diagnostics=diagnostics(response, receipt), **origin,
                             **stored_fields(record)))
    return record


def adopt(observation: dict, record: dict, published: str, history, units: dict | None = None) -> None:
    """Fold a committed receipt into the running observation of a publication.

    Invalidate measured states affected by native recompilation. Revision
    evidence for independent assets remains usable within this publication.
    """
    raw = record["receipt"]["after"]
    observation.update(commit=published, tree=history.commit(published)["tree"])
    asset, kind = record["asset"], record["kind"]
    affected = {asset}
    if kind in ("blueprint", "material_function", "scene") or record.get("interface_changed") or raw.get("exists") is False:
        affected = invalidated_observations(observation, units or {}, asset, kind)
    # Compiling this asset may rebuild a package it read. Retain independent
    # observations while rechecking any of those dependencies a later unit uses.
    affected.update(entry["asset_path"] for entry in record["request"].get("read_set", ()))
    observation["current"].difference_update(affected)
    observation["current"].add(asset)
    if raw.get("exists") is False:
        observation["raw"].pop(record["asset"], None)
        observation["revisions"].pop(record["asset"], None)
    else:
        observation["raw"][record["asset"]] = raw
        observation["revisions"][record["asset"]] = dict(revision=raw["live_revision"], editor_epoch=raw["editor_epoch"], dirty=raw.get("dirty", False),
                                                       saved_hash=raw.get("saved_hash", ""), content_revision=raw.get("content_revision"))


def invalidated_observations(observation, units, asset, kind):
    affected = {asset}
    if kind == "scene":
        return set(observation["current"])
    pending = [asset]
    while pending:
        source = pending.pop()
        for candidate, unit in units.items():
            if candidate not in affected and source in unit.get("dependencies", ()):
                affected.add(candidate)
                pending.append(candidate)
    # A Blueprint compile can reinstance unloaded inheritance relationships.
    # Unplanned measurements have no complete dependency set for this batch.
    affected.update(candidate for candidate in observation["current"] if candidate not in units)
    if kind == "blueprint":
        affected.update(candidate for candidate, unit in units.items() if unit.get("kind") == "blueprint")
    return affected


def diagnostics(response: dict, receipt) -> list:
    """Compiler and validation messages, wherever this failure carried them.

    A rolled back apply answers with a fresh error envelope, so the body's own
    ``data`` is gone; the receipt still holds the response data the run produced.
    """
    for source in (response.get("data"), (receipt or dict()).get("response_data"),
                   ((receipt or dict()).get("response") or dict()).get("data")):
        items = (source or dict()).get("diagnostics") if isinstance(source, dict) else None
        if items:
            return items
    return []


def actual_snapshot(workspace, record: dict) -> dict | None:
    receipt = record["receipt"]
    raw = receipt.get("after")
    if not raw:
        raise SyncError("receipt_invalid", "saved receipt has no verified result snapshot", dict(apply_id=record["id"]))
    if record["request"].get("delete_asset") and raw.get("exists") is not False:
        raise SyncError("receipt_invalid", "deletion receipt still reports an existing asset", dict(apply_id=record["id"], asset=record["asset"]))
    if record["request"].get("delete_scene"):
        from .readback import verify_scene_deletion

        verify_scene_deletion(record, raw)
        return None
    if raw.get("exists") is False:
        return None
    candidate = workspace.history.entries(record["candidate"]).get(record["asset"])
    prior = deepcopy(workspace.store.objects.data(candidate, "snapshot")) if candidate else None
    data = (receipt.get("response") or dict()).get("data") or receipt.get("response_data") or dict()
    if prior:
        for binding in prior.get("bindings", dict()).values():
            if prior["semantic"]["kind"] == "blueprint":
                section = prior["semantic"]["sections"].get(binding["scope"], dict())
                if section.get("name") not in GRAPH_SECTIONS:
                    continue
            physical = data.get("id_map", dict()).get(binding["alias"])
            if physical:
                binding["physical"] = physical
                binding["meta"]["guid"] = physical
    from .function_context import function_context
    from .readback import verify_result

    with function_context(workspace, record, raw):
        actual = from_raw(raw, prior, schema=workspace.schema)
        verify_result(workspace, record, prior, actual)
    return actual


def publish(workspace, record: dict, *, recovery_target: str | None = None) -> str:
    if record["phase"] == "completed":
        return record["published"]
    store, history = workspace.store, workspace.history
    target = store.ref("refs/ue/observed") or record["target"]
    expected = recovery_target if recovery_target is not None else record["target"]
    if target != expected:
        raise SyncError("publication_moved", "observation changed before this receipt was published", dict(apply_id=record["id"], expected=record["target"], actual=target))
    try:
        actual = actual_snapshot(workspace, record)
    except SyncError as exc:
        if exc.code in ("apply_result_mismatch", "receipt_invalid", "ambiguous_identity"):
            record.update(phase="result_rejected", verification_error=dict(code=exc.code, message=str(exc), details=exc.details))
            save(workspace, record)
        raise
    entries = history.entries(target)
    if actual:
        entries[record["asset"]] = workspace.snapshot(actual)
    else:
        entries.pop(record["asset"], None)
    identifier = history.create(history.tree(entries), [target], "Publish " + record["asset"], workspace.state["agent_id"],
                                "publish", source_commit=record["source"], applied_assets=[record["asset"]], apply_id=record["id"], partial=True)
    old_published = store.ref("refs/ue/published")
    record.update(phase="completed", published=identifier)
    with store.db.connection(write=True) as connection:
        move_ref(connection, "refs/ue/published", identifier, old_published, workspace.state["id"], "publish")
        move_ref(connection, "refs/ue/observed", identifier, target, workspace.state["id"], "publish")
        if record.get("consume", True):
            integration = dict(workspace_id=workspace.state["id"], asset=record["asset"], source_commit=record["source"],
                               source_snapshot=history.entries(record["source"]).get(record["asset"]), candidate_snapshot=history.entries(record["candidate"]).get(record["asset"]),
                               published_commit=identifier, apply_id=record["id"])
            key = workspace.state["id"] + ":" + record["asset"]
            previous = store.record("integration", key)
            roots = [record["source"], record["candidate"], identifier]
            store.put_record("integration", key, integration, roots, previous["generation"] if previous else 0, connection)
        record["generation"] = store.put_record("apply", record["id"], record, [record["source"], record["candidate"], identifier], record["generation"], connection)
    atomic_write(store.root / "transactions" / record["id"] / "apply.json", canonical(record))
    store.event("published", workspace_id=workspace.state["id"], apply_id=record["id"], commit_id=identifier)
    return identifier
