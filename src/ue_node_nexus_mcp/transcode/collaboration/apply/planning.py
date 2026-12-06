"""Merge states first, then derive each execution delta from current UE."""

from __future__ import annotations

from copy import deepcopy

from ...diff.service import build_plan
from ..semantic.interfaces import tree as interface_tree
from ...scene.diff import build_plan as scene_plan
from ...scene.model import from_document as scene_model
from ...sync.dependencies import document_dependencies
from ...errors import SyncError
from ..merge.trees import resolve_base
from ..semantic.decode import physical_ids, to_document
from ..semantic.normalization import normalize_snapshot
from ..semantic.validation import validate
from .observe import scene_selector
from .ordering import execution_order, prerequisites
from ...raw.identity import native_ids


def snapshot(workspace, identifier: str | None) -> dict | None:
    return workspace.store.objects.data(identifier, "snapshot") if identifier else None


def selected_assets(workspace, source: str, paths) -> list[str]:
    """What a publication covers: ``paths``, or everything this workspace answers for.

    A sparse worktree holds its own selection; the rest of the tree is inherited
    history it never had in hand. Publishing it by default is what let one
    unrelated Blueprint elsewhere in the project block a single-material push.
    What the branch carries beyond the editor's history is included wherever it
    lies, so a merge or deletion it brings still reaches the editor.
    """
    from ..workspace.files import filename, select

    submitted, base = workspace.history.entries(source), workspace.history.entries(workspace.state["base"])
    entries = {**submitted, **base}
    if not paths:
        if not workspace.state.get("sparse"):
            return sorted(entries)
        return sorted(set(workspace.state["files"]) | carried(workspace, source))
    # Only an asset with no projected file needs its name derived from state.
    files = dict(workspace.state["files"])
    for asset, value in entries.items():
        if asset not in files:
            files[asset] = filename(asset, snapshot(workspace, value))
    return select(workspace.root, files, paths)


def carried(workspace, source: str) -> set[str]:
    """Assets whose state in ``source`` differs from what it shares with the editor's history.

    The workspace base cannot answer: completing a merge moves it to the result,
    so a change merged in from another branch differs only from the common
    ancestor with ``refs/ue/observed``. Criss-cross history has several; a state
    differing from any of them is carried.
    """
    history = workspace.history
    submitted = history.entries(source)
    observed = workspace.store.ref("refs/ue/observed")
    if not observed:
        return set(submitted)
    result = set()
    for ancestor in history.merge_bases(source, observed) or [None]:
        shared = history.entries(ancestor)
        result.update(asset for asset in submitted.keys() | shared.keys() if submitted.get(asset) != shared.get(asset))
    return result


def dependencies(workspace, source: str, assets) -> set[str]:
    entries, result = workspace.history.entries(source), set()
    for asset in assets:
        value = snapshot(workspace, entries.get(asset))
        if value:
            result.update(document_dependencies(to_document(value), value["semantic"]["kind"], workspace.schema))
    return result


def scope(workspace, source: str, assets: list[str], explicit: bool) -> tuple[set[str], set[str]]:
    """What the observation must cover beyond ``assets``, and what it must measure.

    A narrowed selection has to be closed over its dependencies, because even an
    untouched member is published when the editor holds it dirty. A full
    workspace already observed every asset the project had, so there only an
    edited one can point somewhere new and the rest need no decoding.

    The second set is the first estimate of what the publication guards: the
    edited assets and what they reference. ``guarded`` states the exact set once
    the plan exists.
    """
    entries, base = workspace.history.entries(source), workspace.history.entries(workspace.state["base"])
    edited = set(asset for asset in assets if entries.get(asset) != base.get(asset))
    own = dependencies(workspace, source, edited)
    partial = explicit or bool(workspace.state.get("sparse"))
    wider = (dependencies(workspace, source, set(assets) - edited) | own) if partial else own
    return wider - set(assets), edited | own


def guarded(batch: dict) -> set[str]:
    """Every asset whose revision an execution of this plan sends UE to verify."""
    result = set()
    for asset, item in batch["units"].items():
        if not item["empty"] and asset not in batch["errors"]:
            result.add(asset)
            result.update(item["dependencies"])
    return result


def merge(workspace, source: str, target: str, assets: list[str], force_local=False) -> dict:
    """The fixed three-way inputs of a publication: ancestor, submitted state, UE.

    Merging them is the session's job, preview or not, so that a preview and the
    session it would open cannot report different conflicts.
    """
    history, store = workspace.history, workspace.store
    # The ancestor only has to agree about what this publication merges. Resolving
    # it project-wide is what dragged unrelated historical assets, and their stale
    # validation findings, into a single-asset push.
    resolved = dict(base=target, bases=[target], conflicts=[]) if force_local else resolve_base(history, source, target, workspace.schema, store, assets)
    if resolved["conflicts"]:
        return dict(base=resolved["base"], ancestors=resolved["bases"], ours=None, theirs=target, candidate=None,
                    conflicts=resolved["conflicts"], base_pair=resolved["pair"], base_inputs=resolved["inputs"])
    base, ancestors = resolved["base"], resolved["bases"]
    baselines = history.entries(base)
    source_entries, target_entries = history.entries(source), history.entries(target)
    # A partial publication consumes only the submitted state of each asset.
    # Resolutions remain incorporated even when the source branch keeps editing.
    selected = set(assets)
    for record in store.records("integration"):
        if record["asset"] not in selected or record["workspace_id"] != workspace.state["id"]:
            continue
        if force_local or history.is_ancestor(record["published_commit"], source):
            # A canonical publication already in this branch is represented by
            # the DAG ancestor. Its old author snapshot must not replace it.
            continue
        if history.is_ancestor(record["source_commit"], source) and history.is_ancestor(record["published_commit"], target):
            if record.get("source_snapshot"):
                baselines[record["asset"]] = record["source_snapshot"]
            else:
                baselines.pop(record["asset"], None)
    ours = dict(target_entries)
    for asset in assets:
        submitted = source_entries.get(asset)
        if submitted == baselines.get(asset):
            # Ours equals the ancestor, so the merge takes UE's state: re-encoding
            # text nobody changed could only fail or drift. The submission itself
            # stays in place, so the publication still reports and integrates it.
            if submitted is None:
                ours.pop(asset, None)
            else:
                ours[asset] = submitted
            continue
        try:
            reference = snapshot(workspace, target_entries.get(asset))
            if asset in baselines and baselines[asset] != target_entries.get(asset):
                base_snapshot = normalize_snapshot(snapshot(workspace, baselines[asset]), reference, workspace.schema)
                baselines[asset] = store.objects.put("snapshot", base_snapshot)
            if submitted is None:
                ours.pop(asset, None)
            elif submitted != target_entries.get(asset):
                normalized = normalize_snapshot(snapshot(workspace, submitted), reference, workspace.schema)
                ours[asset] = store.objects.put("snapshot", normalized)
        except SyncError as exc:
            raise exc.attribute(asset=asset, stage="merge")
    return dict(base=history.tree(baselines), ancestors=ancestors, ours=history.tree(ours), theirs=history.tree(target_entries))


def align_aliases(current: dict, candidate: dict) -> dict:
    result = deepcopy(current)
    desired = candidate["semantic"]["sections"]
    for scope, section in result["semantic"]["sections"].items():
        if section["name"] not in ("graph", "function", "macro"):
            continue
        other = desired.get(scope, dict()).get("entities", dict())
        for identifier, entity in section["entities"].items():
            if identifier in other:
                entity["alias"] = other[identifier]["alias"]
    return result


def unit(workspace, asset: str, candidate: dict | None, current: dict | None, raw: dict | None, options: dict) -> dict:
    kind = (candidate or current)["semantic"]["kind"]
    # Validation guards what a merge would write. A candidate equal to what UE
    # holds writes nothing, so UE's own state never blocks its publication.
    same = candidate is not None and current is not None and candidate["semantic_hash"] == current["semantic_hash"]
    findings = validate(candidate, workspace.schema) if candidate and not same else []
    if findings:
        raise SyncError("candidate_invalid", "merged candidate failed semantic validation", dict(asset=asset, diagnostics=findings))
    if kind == "stub" or kind == "niagara_emitter":
        if not current or not candidate or candidate["semantic_hash"] != current["semantic_hash"]:
            raise SyncError("read_only", "this asset kind is inspectable but has no writer", dict(asset=asset, kind=kind))
        return dict(asset=asset, kind=kind, empty=True, payload=dict(), dependencies=[])
    if candidate is None:
        if not options.get("allow_delete"):
            raise SyncError("delete_not_allowed", "asset deletion requires allow_delete=true", dict(asset=asset))
        if kind == "scene":
            desired = dict(map_path=raw["map_path"], name=raw["name"], actors=[])
            plan = scene_plan(raw, desired, scene_selector(asset, current), True)
            return dict(asset=asset, kind=kind, empty=False, payload=dict(kind=kind, delete_scene=True), scene_plan=plan, dependencies=[], risky=True)
        if any("opaque" in entity for section in current["semantic"]["sections"].values() for entity in section["entities"].values()):
            raise SyncError("restoration_unsupported", "this asset contains objects the bridge cannot recreate from a snapshot", dict(asset=asset))
        payload = dict(asset_path=asset, kind=kind, delete_asset=True, plan=[], ids=dict())
        return dict(asset=asset, kind=kind, empty=False, payload=payload, dependencies=[], risky=True)
    document = to_document(candidate)
    dependencies = sorted(document_dependencies(document, kind, workspace.schema))
    if kind == "scene":
        if raw is None:
            raise SyncError("base_missing", "scene publication needs a current map observation")
        physical = dict(raw, aliases=physical_ids(candidate))
        desired, aliases = scene_model(document, physical)
        selector = scene_selector(asset, current)
        plan = scene_plan(raw, desired, selector, bool(options.get("allow_delete")))
        return dict(asset=asset, kind=kind, empty=not plan["ops"] and not raw.get("dirty"), scene_plan=plan, aliases=aliases,
                    payload=dict(kind=kind), dependencies=dependencies, risky=any(row["op"].startswith(("remove_", "delete_")) for row in plan["ops"]))
    aligned = align_aliases(current, candidate) if current else None
    base = to_document(aligned) if aligned else None
    plan = build_plan(document, base, kind, native_ids(base) if base else {}, workspace.schema)
    if plan.has_errors:
        raise SyncError("plan_invalid", "candidate cannot be expressed by this bridge", dict(asset=asset, diagnostics=[item.format() for item in plan.diagnostics]))
    if plan.risky() and not options.get("allow_delete"):
        raise SyncError("delete_not_allowed", "candidate removes entities; allow_delete=true is required", dict(asset=asset, plan=plan.summary()))
    from ....safety.publication.risk import node_classes
    return dict(asset=asset, kind=kind, empty=plan.empty and not (raw or dict()).get("dirty"), payload=plan.to_payload(),
                dependencies=dependencies, interface_changed=plan.interface_changed, summary=plan.summary(), risky=bool(plan.risky()),
                node_classes=node_classes(to_document(aligned) if aligned else None, document) if kind in ("material", "material_function") else dict())


def settled(asset: str, raw: dict | None, candidate: dict, current: dict, ours: dict) -> dict | None:
    """Nothing to apply here: identical merged and observed states, saved memory.

    Snapshots are content addressed, so agreement is one comparison. Publishing
    a whole project must not pay to decode every asset that no one touched.
    """
    if candidate.get(asset) != current.get(asset) or (raw or dict()).get("dirty"):
        return None
    if ours.get(asset) == current.get(asset):
        return dict(skip=True)
    # The workspace still submitted this state; the integration record is what
    # lets a later push know its source was published in full.
    return dict(asset=asset, kind="", empty=True, payload=dict(), dependencies=[])


def preflight(workspace, merged: dict, observation: dict, assets: list[str], options: dict) -> dict:
    with interface_tree(workspace.store, workspace.history.entries(merged["candidate"])):
        return preflight_candidates(workspace, merged, observation, assets, options)


def preflight_candidates(workspace, merged, observation, assets, options):
    from ....hlsl.ownership import publication_conflict

    candidate, current = workspace.history.entries(merged["candidate"]), workspace.history.entries(merged.get("theirs", observation["commit"]))
    ours = workspace.history.entries(merged["ours"]) if merged.get("ours") else dict()
    base = workspace.history.entries(merged["base"]) if merged.get("base") else dict()
    units, errors, documents = dict(), dict(), dict()
    conflicted = set(item["asset"] for item in merged["conflicts"])
    for asset in assets:
        if asset in conflicted:
            errors[asset] = dict(code="conflict", message="resolve the semantic conflicts")
            continue
        if asset not in candidate and asset not in current:
            continue
        conflict = publication_conflict(workspace, asset, ours.get(asset), base.get(asset), current.get(asset), candidate.get(asset))
        if conflict:
            errors[asset] = conflict
            continue
        unchanged = settled(asset, observation["raw"].get(asset), candidate, current, ours)
        if unchanged is not None:
            if not unchanged.get("skip"):
                units[asset] = unchanged
            continue
        desired, before = snapshot(workspace, candidate.get(asset)), snapshot(workspace, current.get(asset))
        try:
            units[asset] = unit(workspace, asset, desired, before, observation["raw"].get(asset), options)
            if desired:
                documents[asset] = (desired["semantic"]["kind"], to_document(desired))
            missing = set(units[asset]["dependencies"]) - current.keys() - candidate.keys()
            if missing:
                raise SyncError("dependency_missing", "candidate depends on unavailable assets", dict(assets=sorted(missing)))
            absent = (set(units[asset]["dependencies"]) & candidate.keys()) - current.keys() - set(assets)
            if absent:
                raise SyncError("dependency_not_selected", "select the required new assets", dict(assets=sorted(absent)))
        except SyncError as exc:
            errors[asset] = dict(code=exc.code, message=str(exc), details=exc.details)
    ordered = execution_order(workspace, units, current, documents, assets)
    for asset in ordered:
        blocked = prerequisites(units[asset]) & errors.keys() if asset in units else set()
        if blocked:
            errors[asset] = dict(code="dependency_failed", message="blocked by invalid dependencies", assets=sorted(blocked))
    deleted = set(current) - set(candidate)
    if deleted:
        for asset, identifier in candidate.items():
            state = snapshot(workspace, identifier)
            references = document_dependencies(to_document(state), state["semantic"]["kind"], workspace.schema) & deleted
            for target in references:
                errors[target] = dict(code="referenced_asset", message="remaining candidate still references the deleted asset", consumer=asset)
    return dict(units=units, order=ordered, errors=errors, selected=list(assets))
