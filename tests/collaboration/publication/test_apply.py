from pathlib import Path

import pytest

from tests.collaboration.fake_bridge import ProtocolUe
from tests.collaboration.support.publication import ASSET, call, edit, project as project, value
from ue_node_nexus_mcp.transcode.errors import SyncError
from ue_node_nexus_mcp.transcode.sync.service import run_sync


def test_scoped_checkout_reuses_the_same_workspace_by_default(tmp_path):
    ue = ProtocolUe()
    env = dict(UE_NEXUS_TRANSCODE_DIR=str(tmp_path / "mirror"))
    first = run_sync(ue, "checkout", [ASSET], env=env)
    reused = run_sync(ue, "checkout", [ASSET], env=env)
    fresh = run_sync(ue, "checkout", [ASSET], dict(reuse=False), env=env)
    assert first["workspace_id"] == reused["workspace_id"] != fresh["workspace_id"]
    assert reused["reused"] and reused["file_paths"] == first["file_paths"]


def test_apply_preview_plans_worktree_change_without_moving_head(project):
    ue, env, a, _ = project
    edit(a, "BLEND_Translucent", "BLEND_Opaque")
    before = call(project, "status", a)
    preview = run_sync(ue, "apply", [ASSET], dict(agent_id="A", dry_run=True), env=env)
    assert preview["status"] == "preview" and preview["plans"], preview
    assert preview["execute"]["action"] == "apply"
    after = call(project, "status", a)
    assert (after["head"], after["index"]) == (before["head"], before["index"])
    assert value(ue, "BlendMode") == "BLEND_Translucent"

    result = run_sync(ue, "apply", [ASSET], dict(agent_id="A"), env=env)
    assert result["status"] == "published" and result["applied"] == 1, result
    assert value(ue, "BlendMode") == "BLEND_Opaque"


def test_apply_with_ambiguous_workspace_fails_before_bridge_contact(project):
    _, env, _, _ = project

    def bridge(*_args):
        pytest.fail("workspace selection must complete before contacting UE")

    with pytest.raises(SyncError) as error:
        run_sync(bridge, "apply", [ASSET], env=env)
    assert error.value.code == "workspace_ambiguous"


def test_apply_lint_failure_leaves_worktree_history_and_ue_alone(project):
    _, env, workspace, _ = project
    before = call(project, "status", workspace)
    Path(workspace["file_paths"][ASSET]).write_text("invalid nexus input", encoding="utf-8")

    def bridge(*_args):
        pytest.fail("lint must complete before contacting UE")

    with pytest.raises(SyncError) as error:
        run_sync(bridge, "apply", [ASSET], dict(workspace_id=workspace["id"]), env=env)
    assert error.value.code == "invalid_document"
    after = call(project, "status", workspace)
    assert (after["head"], after["index"]) == (before["head"], before["index"])
