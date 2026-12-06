"""Movie Render Queue authoring and asynchronous local rendering."""

from __future__ import annotations

from typing import Any

from ..runtime import call_bridge as _call
from ..runtime import default_tool


@default_tool()
def movie_render_queue_get(include_settings: bool = False) -> dict[str, Any]:
    """Read the editor's MRQ jobs, shot selection and active render."""
    return _call("movie_render_queue_get", {"include_settings": include_settings})


@default_tool()
def movie_render_queue_load(asset_path: str, dry_run: bool = False) -> dict[str, Any]:
    """Replace the editor queue with a saved MoviePipelineQueue asset."""
    return _call("movie_render_queue_load", {"asset_path": asset_path, "dry_run": dry_run})


@default_tool()
def movie_render_queue_save(asset_path: str, overwrite: bool = False, dry_run: bool = False) -> dict[str, Any]:
    """Save the editor queue as a MoviePipelineQueue asset, including job settings."""
    return _call("movie_render_queue_save", {"asset_path": asset_path, "overwrite": overwrite, "dry_run": dry_run})


@default_tool()
def movie_render_job_set(
    job_id: str | None = None,
    sequence_path: str | None = None,
    map_path: str | None = None,
    job_name: str | None = None,
    preset_path: str | None = None,
    graph_preset_path: str | None = None,
    enabled: bool | None = None,
    shots: list[dict[str, Any]] | None = None,
    dry_run: bool = False,
) -> dict[str, Any]:
    """Create a job (omit job_id, supply sequence/map) or edit a returned job_id.

    preset_path selects a traditional MRQ primary config; graph_preset_path
    selects an existing Movie Render Graph. shots uses index and enabled.
    Job IDs belong to the currently loaded editor queue; read again after load.
    """
    return _call("movie_render_job_set", {
        name: value for name, value in locals().items() if value is not None
    })


@default_tool()
def movie_render_job_delete(job_id: str, dry_run: bool = False) -> dict[str, Any]:
    """Remove one job from the editor queue."""
    return _call("movie_render_job_delete", {"job_id": job_id, "dry_run": dry_run})


@default_tool()
def movie_render_settings_get(job_id: str | None = None, setting_class: str | None = None) -> dict[str, Any]:
    """Discover loaded MRQ setting classes or read a job/class's native values and property schema.

    Pass setting_class for its default properties; job_id reads configured
    settings. Values use Unreal property text, with exact native field names.
    """
    return _call("movie_render_settings_get", {
        name: value for name, value in locals().items() if value is not None
    })


@default_tool()
def movie_render_settings_set(job_id: str, settings: list[dict[str, Any]], dry_run: bool = False) -> dict[str, Any]:
    """Apply a group of traditional MRQ settings atomically to one job.

    Each item has class_path and optional properties, enabled, remove.
    Properties use native names and Unreal text values returned by settings_get.
    Covers output, EXR/PNG, AA samples, warm-up, console vars, render passes,
    high-resolution tiles and other loaded MoviePipelineSetting classes.
    """
    return _call("movie_render_settings_set", {"job_id": job_id, "settings": settings, "dry_run": dry_run})


@default_tool()
def movie_render_start(dry_run: bool = False) -> dict[str, Any]:
    """Render enabled editor queue jobs with UE's local PIE executor; return render_id immediately.

    Follow movie_render_status until done. Completion includes native output
    files and errors; accepted/starting is not a completed render.
    """
    return _call("movie_render_start", {"dry_run": dry_run})


@default_tool()
def movie_render_status(render_id: str) -> dict[str, Any]:
    """Read live progress or a saved receipt for this project's render_id."""
    return _call("movie_render_status", {"render_id": render_id})


@default_tool()
def movie_render_cancel(render_id: str) -> dict[str, Any]:
    """Request cancellation of a Nexus render; poll status until it reaches a terminal state."""
    return _call("movie_render_cancel", {"render_id": render_id})
