"""Two-phase viewport screenshot tests on the live facade path."""

from __future__ import annotations

from pathlib import Path
from typing import Callable

import pytest

from ue_node_nexus_mcp.registry.specs import get_operation_spec
from ue_node_nexus_mcp.facade.entry import ue_execute

from tests.support.bridges import RecordingBridge


def test_viewport_operations_carry_expected_metadata() -> None:
    capture = get_operation_spec("viewport_capture")
    assert (capture.kind, capture.group, capture.local_mcp) == ("write", "core", False)
    assert capture.bridge_operation == "viewport_capture"

    status = get_operation_spec("viewport_capture_status")
    assert (status.kind, status.local_mcp, status.bridge_operation) == ("read", True, None)


def test_capture_request_goes_to_bridge_unchanged(all_features: None, use_bridge: Callable) -> None:
    bridge = use_bridge(
        RecordingBridge(
            {
                "ok": True,
                "data": {"file_path": "C:/Proj/Saved/Screenshots/before_fix.png", "requested": True},
                "diagnostics": [],
                "warnings": [],
            }
        )
    )
    result = ue_execute("viewport_capture", {"filename": "before_fix", "show_ui": False})
    assert result["ok"] is True
    assert bridge.calls[0] == ("viewport_capture", {"filename": "before_fix", "show_ui": False})


@pytest.mark.parametrize("wait_seconds", [-1, 61, True, float("nan"), "10"])
def test_capture_rejects_invalid_wait_before_submission(all_features, use_bridge, wait_seconds):
    bridge = use_bridge(RecordingBridge())
    response = ue_execute("viewport_capture", {"wait_seconds": wait_seconds})
    assert not response["ok"] and "wait_seconds" in response["error"]["message"]
    assert not bridge.calls


def test_capture_zero_wait_returns_followup_without_polling(all_features, use_bridge, monkeypatch):
    from ue_node_nexus_mcp.safety.capture import status as capture

    file_path, capture_id = "C:/Project/shot.png", "a" * 32
    bridge = use_bridge(RecordingBridge(dict(ok=True, data=dict(file_path=file_path, capture_id=capture_id, state="queued"))))
    monkeypatch.setattr(capture, "status", lambda *_: pytest.fail("zero wait must return without polling"))
    result = ue_execute("viewport_capture", {"wait_seconds": 0})
    assert bridge.calls == [("viewport_capture", {})]
    assert result["data"]["state"] == "queued"
    assert result["data"]["next"]["args"]["payload"] == dict(file_path=file_path, capture_id=capture_id)


def test_capture_default_wait_returns_verified_receipt(all_features, use_bridge, monkeypatch):
    from ue_node_nexus_mcp.safety.capture import status as capture

    submitted = dict(file_path="C:/Project/shot.png", capture_id="a" * 32, state="queued")
    use_bridge(RecordingBridge(dict(ok=True, data=submitted)))
    complete = dict(state="completed", done=True, width=32, height=16, sha1="digest", producer_view=dict(view_key=5))

    def verify(file_path, capture_id):
        assert (file_path, capture_id) == (submitted["file_path"], submitted["capture_id"])
        return capture.envelope(True, complete)

    monkeypatch.setattr(capture, "status", verify)
    result = ue_execute("viewport_capture", {})
    assert result["ok"]
    assert result["operation"] == "viewport_capture"
    assert result["data"] == {**submitted, **complete, "status": "completed", "completed": True}


def test_capture_status_reports_missing_then_present_file(all_features: None, use_bridge: Callable, tmp_path: Path) -> None:
    bridge = use_bridge(RecordingBridge())
    target = tmp_path / "shot.png"

    pending = ue_execute("viewport_capture_status", {"file_path": str(target)})
    assert pending["ok"] is True
    assert pending["data"]["exists"] is False

    target.write_bytes(b"\x89PNG fake body")
    done = ue_execute("viewport_capture_status", {"file_path": str(target)})
    assert done["data"]["exists"] is True
    assert done["data"]["size_bytes"] == target.stat().st_size

    # Status is MCP-local: the bridge must never be touched.
    assert bridge.calls == []


@pytest.mark.parametrize("payload", [{}, {"file_path": ""}, {"file_path": 7}])
def test_capture_status_rejects_bad_file_path(all_features: None, use_bridge: Callable, payload: dict) -> None:
    use_bridge(RecordingBridge())
    result = ue_execute("viewport_capture_status", payload)
    assert result["ok"] is False
    assert result["error"]["code"] == "invalid_operation"
