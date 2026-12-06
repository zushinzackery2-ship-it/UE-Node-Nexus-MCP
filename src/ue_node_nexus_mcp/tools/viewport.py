"""Admit editor screenshot jobs and inspect their verified completion receipts."""

from __future__ import annotations

from typing import Any, Literal

from ..registry.contracts import require_non_empty_string
from ..runtime import call_bridge as _call, default_tool
from ..safety.capture.request import DEFAULT_WAIT_SECONDS, validate as validate_capture
from ..safety.capture.request import validate_wait


def execute_viewport_capture(payload: dict[str, Any]) -> dict[str, Any]:
    native = dict(payload)
    wait_seconds = native.pop("wait_seconds", DEFAULT_WAIT_SECONDS)
    dry_run = native.get("dry_run") is True
    validate_wait(wait_seconds, dry_run)
    submitted = _call("viewport_capture", native)
    if dry_run:
        return submitted
    from ..safety.capture.status import wait_for_capture

    return wait_for_capture(submitted, wait_seconds)


@default_tool()
def viewport_capture(
    filename: str | None = None,
    target: Literal["level", "active", "pie"] = "level",
    show_ui: bool = False,
    dry_run: bool = False,
    timeout_seconds: float = 30,
    wait_seconds: float = DEFAULT_WAIT_SECONDS,
) -> dict[str, Any]:
    """Screenshot an explicitly selected native viewport; returns the absolute PNG path and capture id.

    ``filename`` is a name without directory or extension (letters, digits, ``_``
    and ``-``, at most 100); the editor appends ``_<capture_id>.png``.
    ``target="level"`` is the viewport the user looks through and is what you want
    for "show me the scene"; ``"active"`` is whatever panel Slate last focused,
    which after an editor restart is often a reopened asset editor's preview.
    ``"pie"`` selects the running game viewport and fails when PIE is absent.
    Set ``wait_seconds=0`` to return the queued receipt immediately.
    """
    validate_capture(filename, target, timeout_seconds, show_ui, dry_run, wait_seconds)
    return execute_viewport_capture(
        {
            "filename": filename,
            "target": target,
            "show_ui": show_ui,
            "dry_run": dry_run,
            "timeout_seconds": timeout_seconds,
            "wait_seconds": wait_seconds,
        },
    )


@default_tool()
def viewport_camera_get() -> dict[str, Any]:
    """Read the perspective level editor viewport camera (location, rotation, fov, realtime)."""
    return _call("viewport_camera_get", {})


@default_tool()
def viewport_camera_set(
    location: dict[str, Any] | None = None,
    rotation: dict[str, Any] | None = None,
    look_at: dict[str, Any] | None = None,
    fov: float | None = None,
    dry_run: bool = False,
) -> dict[str, Any]:
    """Move the perspective level editor viewport camera; provide at least one field.

    ``look_at`` aims the camera at a world point from its (new) location and
    conflicts with ``rotation``. Pair with ``viewport_capture`` to shoot the same
    scene from several angles without touching the editor.
    """
    if location is None and rotation is None and look_at is None and fov is None:
        raise ValueError("provide at least one of location / rotation / look_at / fov")
    if rotation is not None and look_at is not None:
        raise ValueError("rotation and look_at both set the view direction; pass one")
    payload: dict[str, Any] = {"dry_run": dry_run}
    for key, value in (("location", location), ("rotation", rotation), ("look_at", look_at), ("fov", fov)):
        if value is not None:
            payload[key] = value
    return _call("viewport_camera_set", payload)


@default_tool()
def viewport_capture_status(file_path: str, capture_id: str | None = None) -> dict[str, Any]:
    """Read a durable screenshot receipt and verify this request's PNG and dimensions."""
    require_non_empty_string(file_path, "file_path")
    from ..safety.capture.status import status
    return status(file_path, capture_id)
