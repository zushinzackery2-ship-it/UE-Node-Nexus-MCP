"""Project receipts survive process exit and retain the last confirmed write."""

import json
from pathlib import Path
import subprocess
import sys

import pytest

from tests.support.bridges import RoutingBridge
from ue_node_nexus_mcp.facade.entry import ue_execute
from ue_node_nexus_mcp.instances.session import instance_manager
from ue_node_nexus_mcp.tasks import queue


@pytest.fixture
def project(tmp_path, monkeypatch):
    queue.reset_for_tests()
    monkeypatch.setenv("UE_NEXUS_RUNTIME_DIR", str(tmp_path / "runtime"))
    file = tmp_path / "Test.uproject"
    file.write_text("{}", encoding="utf-8")
    monkeypatch.setattr(instance_manager, "current", lambda: dict(project_path=str(file), instance_id="editor"))
    yield file
    queue.reset_for_tests()


def test_task_receipt_is_found_by_id_in_an_unbound_process(all_features, use_bridge, project):
    new_map = "/Game/NewMap"
    use_bridge(RoutingBridge(dict(
        level_current_get=dict(ok=True, data=dict(package_name="/Game/Before")),
        level_open=dict(ok=True, data=dict(map_path=new_map)),
        editor_save_all=dict(ok=True, data=dict(saved_packages=[new_map])),
    )))
    operations = [dict(operation="level_open", payload=dict(map_path=new_map, dry_run=False)),
                  dict(operation="editor_save_all", payload={})]
    identifier = ue_execute("task_submit", dict(operation="batch_execute", payload=dict(operations=operations)))["data"]["task_id"]
    assert queue.wait_for_task(identifier, 10)
    code = "import json, sys; from ue_node_nexus_mcp.tasks.queue import task_result; print(json.dumps(task_result(sys.argv[1])))"
    process = subprocess.run([sys.executable, "-c", code, identifier], capture_output=True, text=True, check=True, timeout=15)
    receipt = json.loads(process.stdout)["data"]
    assert receipt["project_path"] == str(project)
    assert receipt["status"] == "succeeded" and receipt["completed"]
    assert receipt["initial_map_path"] == "/Game/Before"
    assert receipt["current_map_path"] == new_map and receipt["saved_maps"] == [new_map]
    assert [step["index"] for step in receipt["steps"]] == [0, 1]
    assert receipt["result"]["ok"] and Path(receipt["result_path"]).is_file()


def test_restart_marks_the_dispatched_step_unknown(all_features, project):
    code = """
from types import SimpleNamespace
from ue_node_nexus_mcp.tasks.store.records import Receipt, new_id
import sys
record = SimpleNamespace(task_id=new_id(), operation='batch_execute', submitted_at=1, payload={'operations': [{}, {}]})
receipt = Receipt.admit(record, {'project_path': sys.argv[1]})
receipt.start(2)
receipt.map_started('/Game/Start')
receipt.step(0, 'editor_save_all', {'ok': True, 'data': {'saved_packages': ['/Game/Start']}})
receipt.step(1, 'level_open')
print(record.task_id)
"""
    process = subprocess.run([sys.executable, "-c", code, str(project)], capture_output=True, text=True, check=True, timeout=15)
    task_id = process.stdout.strip()
    result = ue_execute("task_status", {"task_id": task_id})["data"]
    assert result["status"] == "interrupted" and result["done"]
    assert result["resume_hint"] == dict(confirmed_steps=1, saved_maps=["/Game/Start"], saved_packages=["/Game/Start"],
                                         last_confirmed_map="/Game/Start", first_unconfirmed_step=1, outcome_unknown_step=1)


def test_receipt_finish_failure_keeps_the_public_task_error(all_features, use_bridge, project, monkeypatch):
    from ue_node_nexus_mcp.tasks.store.records import Receipt

    def fail_finish(self, outcome):
        raise OSError("receipt volume is full")

    monkeypatch.setattr(Receipt, "finish", fail_finish)
    use_bridge(RoutingBridge(dict(
        level_current_get=dict(ok=True, data=dict(package_name="/Game/Before")),
        editor_save_all=dict(ok=True, data=dict(saved_packages=["/Game/Before"])),
    )))
    identifier = ue_execute("task_submit", dict(operation="editor_save_all", payload={}))["data"]["task_id"]
    assert queue.wait_for_task(identifier, 10)
    for operation in ("task_status", "task_result"):
        result = ue_execute(operation, dict(task_id=identifier))["data"]
        assert result["status"] == "failed" and result["completed"], result
        assert result["error"] == dict(code="task_receipt_failed", message="receipt volume is full"), result
        assert result["finished_at"] is not None, result
