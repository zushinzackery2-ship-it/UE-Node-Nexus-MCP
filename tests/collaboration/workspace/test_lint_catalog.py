"""Lint reads the candidate function catalog that committing the same selection validates.

A sparse workspace holds one consumer file while its provider exists only in the
index tree. Lint used to build its catalog from the selected files alone, so it
could not see the provider and passed a call the commit then refused.
"""

import pytest

from ue_node_nexus_mcp.transcode.collaboration.history import History
from ue_node_nexus_mcp.transcode.collaboration.semantic.snapshot import capture
from ue_node_nexus_mcp.transcode.collaboration.store import Store
from ue_node_nexus_mcp.transcode.collaboration.workspace.lint import lint
from ue_node_nexus_mcp.transcode.collaboration.workspace.service import checkout
from ue_node_nexus_mcp.transcode.errors import SyncError

PROVIDER = "/Game/Look/BPC_LookCycle.BPC_LookCycle"
CONSUMER = "/Game/BP_Control.BP_Control"
HEADER = "nexus: 1\nasset: {}\nclass: Blueprint\n"
CALL = ("[variables]\nCycle : Object(/Game/Look/BPC_LookCycle.BPC_LookCycle_C)\n[graph EventGraph]\n"
        "cycle : VariableGet(Cycle)\nstate : CallFunction(/Game/Look/BPC_LookCycle.BPC_LookCycle_C.GetState)\n"
        "branch : Branch\ncycle.Cycle -> state.self\nstate.State -> branch.Condition\n")


@pytest.fixture
def stores():
    opened = []
    yield opened
    for store in opened:
        store.db.discard()


def sparse_workspace(tmp_path, stores, provider_body):
    """The provider is recorded history; only the consumer is checked out as a file."""
    store = Store(tmp_path / "repository")
    stores.append(store)
    history = History(store)
    texts = {PROVIDER: HEADER.format("/Game/Look/BPC_LookCycle") + provider_body,
             CONSUMER: HEADER.format("/Game/BP_Control") + "[graph EventGraph]\n"}
    entries = dict((asset, store.objects.put("snapshot", capture(text, None, "seed", "blueprint")))
                   for asset, text in texts.items())
    root = history.create(history.tree(entries), [], "import")
    store.move("refs/heads/main", root, None)
    workspace = checkout(store, root, assets=[CONSUMER])
    assert list(workspace.state["files"]) == [CONSUMER]
    file = workspace.root / workspace.state["files"][CONSUMER]
    file.write_text(HEADER.format("/Game/BP_Control") + CALL, encoding="utf-8")
    return workspace


def test_sparse_lint_and_commit_accept_a_pure_member_call_to_an_indexed_provider(tmp_path, stores):
    workspace = sparse_workspace(tmp_path, stores, "[function GetState() -> (State: int) {Pure, Public}]\n")
    report = lint(workspace, [CONSUMER])
    assert report["error_count"] == 0, report["diagnostics"]
    assert workspace.commit("read the look state", all_files=True)["action"] == "committed"


def test_sparse_lint_reports_every_finding_the_commit_rejects(tmp_path, stores):
    workspace = sparse_workspace(tmp_path, stores, "[function Other()]\n")
    report = lint(workspace, [CONSUMER])
    with pytest.raises(SyncError) as rejected:
        workspace.commit("read the look state", all_files=True)
    assert rejected.value.code == "candidate_invalid"
    findings = rejected.value.details["diagnostics"]
    assert "unknown_function" in [item["conflict_type"] for item in findings]
    assert report["error_count"] == len(findings), report["diagnostics"]
    for item in findings:
        assert any(item["reason"] in line for line in report["diagnostics"]), item
