"""Legacy native maps retain emitter ownership through save and failed apply."""

from types import SimpleNamespace

from tests.transcode.semantic.test_niagara_inherited_identity import inherited_raw
from ue_node_nexus_mcp.transcode.raw.codec import document_from_raw
from ue_node_nexus_mcp.transcode.raw.identity import native_ids
from ue_node_nexus_mcp.transcode.diff.service import build_plan
from ue_node_nexus_mcp.transcode.push.apply import commit_snapshot
from ue_node_nexus_mcp.transcode.push.diagnostics import apply_diagnostics
from ue_node_nexus_mcp.transcode.push.model import Prepared, PushOptions, PushResult
from ue_node_nexus_mcp.transcode.push.prepare import live_base, prepare_item
from ue_node_nexus_mcp.transcode.push.recovery import load_recovery, record_failure
from ue_node_nexus_mcp.transcode.sync.files import base_document, load_base, materialize
from ue_node_nexus_mcp.transcode.sync.project import ProjectContext
from ue_node_nexus_mcp.transcode.sync.state import SyncState
from ue_node_nexus_mcp.transcode.sync.status import AssetStatus


def prepared(tmp_path):
    raw = inherited_raw()
    root = tmp_path / "mirror"
    context = ProjectContext(root, "Game", root / "Game", raw["schema_key"])
    document, text, file, _ = materialize(context.project, raw, None)
    file.parent.mkdir(parents=True, exist_ok=True)
    file.write_text(text, encoding="utf-8")
    base = load_base(context.project, raw["asset_path"])
    status = AssetStatus(raw["asset_path"], raw["kind"], "local-modified", file, None, None, None)
    return context, raw, document, text, file, base, status


def test_legacy_plan_sends_original_guids_for_both_emitters(tmp_path):
    context, raw, document, text, file, base, status = prepared(tmp_path)
    file.write_text(text.replace("initialize_particle_2 : InitializeParticle(Lifetime=2)",
                                 "initialize_particle_2 : InitializeParticle(Lifetime=3)"), encoding="utf-8")
    item = prepare_item(None, context, status, PushOptions(), PushResult())
    assert item is not None
    assert list(item.plan.ids.values()).count("M-2") == 2
    assert all("/" not in value for value in item.plan.ids.values())


def test_commit_and_recovery_keep_both_native_aliases(tmp_path, monkeypatch):
    context, raw, document, text, file, base, status = prepared(tmp_path)
    plan = build_plan(document, document, raw["kind"], native_ids(document))
    item = Prepared(status, document, plan, file, text, base)
    response = dict(ok=False, data=dict(id_map=plan.ids))
    record_failure(context, item, response, ["save failed"])
    recovery = load_recovery(context.project, raw["asset_path"])
    assert recovery["id_map"] == plan.ids
    assert list(recovery["id_map"].values()).count("M-2") == 2
    pending = tmp_path / "pending.json"
    from ue_node_nexus_mcp.transcode.sync.files import write_json

    write_json(pending, raw)
    monkeypatch.setattr("ue_node_nexus_mcp.transcode.push.prepare.export_raw", lambda *args: {raw["asset_path"]: pending})
    monkeypatch.setattr("ue_node_nexus_mcp.transcode.push.prepare.ensure_root_registered", lambda *args: {})
    recovered = live_base(None, context, status, base, recovery)
    assert native_ids(base_document(recovered)) == plan.ids
    commit_snapshot(context, SyncState(), item, raw, response["data"])
    assert native_ids(base_document(load_base(context.project, raw["asset_path"]))) == plan.ids


def test_ambiguous_native_guid_diagnostic_is_not_assigned_to_one_emitter():
    raw = inherited_raw()
    document, _, _ = document_from_raw(raw)
    for index, (_, decl) in enumerate(document.iter_decls()):
        decl.line = index + 1
    item = SimpleNamespace(document=document, plan=SimpleNamespace(ids=native_ids(document), verbs=[]))
    result = PushResult()
    apply_diagnostics(dict(ok=True, data=dict(diagnostics=[dict(node_id="M-2", message="invalid input")])),
                      item, "water.nexus", result)
    assert len(result.diagnostics) == 1
    assert result.diagnostics[0].line is None
