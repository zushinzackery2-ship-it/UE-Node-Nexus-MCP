"""Only receipt-owned, completed payloads can be reclaimed."""

import json
import pytest

from ue_node_nexus_mcp.safety import tools
from ue_node_nexus_mcp.safety.isolation.service import validation_root


def fixture(tmp_path, monkeypatch, state="validated"):
    monkeypatch.delenv("UE_NEXUS_VALIDATION_DIR", raising=False)
    project = tmp_path / "Game/Game.uproject"
    project.parent.mkdir()
    project.write_text("{}")
    identifier = "a" * 32
    root = validation_root(str(project)) / identifier
    holding = root.parent / ".del" / identifier
    (holding / "Project/Content").mkdir(parents=True)
    (holding / "Project/Content/Test.uasset").write_bytes(b"asset")
    root.mkdir()
    report = dict(validation_id=identifier, source_project=str(project), validation_root=str(root),
                  state=state, finished_at=1, cleanup=dict(exit_confirmed=True, launched=False),
                  retention=dict(retained=True, holding=str(holding), moved=["Project"]))
    (root / "receipt.json").write_text(json.dumps(report))
    return project, root, holding, report


def test_preview_and_cleanup_preserve_receipt_and_are_idempotent(tmp_path, monkeypatch):
    project, root, holding, _ = fixture(tmp_path, monkeypatch)
    preview = tools.safety_cleanup(str(project))
    assert preview["ok"] and preview["data"]["rows"][0]["action"] == "eligible"
    assert holding.is_dir()
    applied = tools.safety_cleanup(str(project), dry_run=False)
    assert applied["ok"] and applied["data"]["rows"][0]["action"] == "removed"
    assert not (holding / "Project").exists()
    report = json.loads((root / "receipt.json").read_text())
    assert report["reclamation"]["state"] == "removed"
    assert tools.safety_cleanup(str(project), dry_run=False)["data"]["rows"][0]["action"] == "absent"


@pytest.mark.parametrize("state", ["executing", "failed", "cancelled", "interrupted"])
def test_active_and_failed_evidence_stays(tmp_path, monkeypatch, state):
    project, _, holding, _ = fixture(tmp_path, monkeypatch, state)
    response = tools.safety_cleanup(str(project), dry_run=False)
    assert response["data"]["rows"][0]["action"] == "retained"
    assert (holding / "Project/Content/Test.uasset").is_file()


def test_foreign_receipt_cannot_authorize_deletion(tmp_path, monkeypatch):
    project, root, holding, report = fixture(tmp_path, monkeypatch)
    report["source_project"] = str(tmp_path / "Other/Other.uproject")
    (root / "receipt.json").write_text(json.dumps(report))
    result = tools.safety_cleanup(str(project), validation_ids=[root.name], dry_run=False)
    assert not result["ok"]
    assert (holding / "Project").exists()


def test_live_worker_identity_blocks_cleanup(tmp_path, monkeypatch):
    project, root, holding, report = fixture(tmp_path, monkeypatch)
    report["worker"] = dict(instance=dict(pid=1, process_created="created", executable="editor.exe",
                                         project_path=str(root / "Project/Game.uproject")))
    (root / "receipt.json").write_text(json.dumps(report))
    monkeypatch.setattr("ue_node_nexus_mcp.safety.isolation.retention.is_alive", lambda identity: True)
    result = tools.safety_cleanup(str(project), dry_run=False)
    assert result["data"]["rows"][0]["reason"] == "worker_exit_unverified"
    assert (holding / "Project").exists()


def test_baseline_lease_is_the_authority_for_its_held_payload(tmp_path, monkeypatch):
    project, _, _, _ = fixture(tmp_path, monkeypatch)
    identifier = "b" * 32
    source = project.parent / "Saved/Nexus/SafetyBaseline" / identifier
    holding = project.parent / ".del/SafetyBaseline" / identifier
    holding.mkdir(parents=True)
    (holding / "copy.uasset").write_bytes(b"baseline")
    journal = source.parent / ".leases" / (identifier + ".json")
    journal.parent.mkdir(parents=True)
    journal.write_text(json.dumps(dict(id=identifier, project=str(project), root=str(source),
        state="archived", finished_at=1, holding=str(holding), validation_state="validated")))
    result = tools.safety_cleanup(str(project), validation_ids=[], baseline_ids=[identifier], dry_run=False)
    assert result["ok"] and result["data"]["rows"][0]["action"] == "removed"
    assert journal.exists() and not holding.exists()


def test_identifiers_cannot_select_arbitrary_paths(tmp_path, monkeypatch):
    project, _, holding, _ = fixture(tmp_path, monkeypatch)
    response = tools.safety_cleanup(str(project), validation_ids=["../escape"], dry_run=False)
    assert not response["ok"] and response["error"]["code"] == "invalid_request"
    assert holding.exists()


def test_baseline_consumer_lock_keeps_payload(tmp_path, monkeypatch):
    from ue_node_nexus_mcp.coordination.file_lock import FileLock

    project, root, holding, _ = fixture(tmp_path, monkeypatch)
    with FileLock(root / "reclamation.lock"):
        result = tools.safety_cleanup(str(project), dry_run=False)
    assert not result["ok"]
    assert (holding / "Project").exists()


def test_unrecorded_id_is_a_structured_rejection(tmp_path, monkeypatch):
    project, _, holding, _ = fixture(tmp_path, monkeypatch)
    result = tools.safety_cleanup(str(project), validation_ids=["f" * 32], baseline_ids=[], dry_run=False)
    assert not result["ok"] and result["data"]["errors"][0]["id"] == "f" * 32
    assert holding.exists()


def test_cleanup_unlinks_overlay_entries_without_deleting_their_sources(tmp_path, monkeypatch):
    project, _, holding, _ = fixture(tmp_path, monkeypatch)
    original = project.parent / "Content"
    original.mkdir()
    (original / "keep.uasset").write_bytes(b"original")
    (holding / "Project/LinkedContent").symlink_to(original, target_is_directory=True)
    result = tools.safety_cleanup(str(project), dry_run=False)
    assert result["ok"]
    assert (original / "keep.uasset").read_bytes() == b"original"


def test_receipt_path_cannot_traverse_a_directory_link(tmp_path, monkeypatch):
    project, root, holding, _ = fixture(tmp_path, monkeypatch)
    root.rename(root.with_name("actual"))
    root.symlink_to(root.with_name("actual"), target_is_directory=True)
    result = tools.safety_cleanup(str(project), validation_ids=[root.name], baseline_ids=[], dry_run=False)
    assert not result["ok"]
    assert (holding / "Project").exists()
