"""Public MRQ payloads must reach the native domain with complete typed inputs."""

import pytest

from ue_node_nexus_mcp.registry.payloads.schema import payload_schema_for
from ue_node_nexus_mcp.registry.specs import get_operation_spec
from ue_node_nexus_mcp.tools import movie_render


def test_job_schema_carries_existing_sequence_map_and_preset():
    schema = payload_schema_for("movie_render_job_set")
    assert {"sequence_path", "map_path", "preset_path", "graph_preset_path", "shots"} <= schema["properties"].keys()
    assert schema["properties"]["dry_run"]["default"] is False
    assert get_operation_spec("movie_render_start").group == "movie_render"


def test_settings_preserve_native_property_text(monkeypatch):
    requests = []
    monkeypatch.setattr(movie_render, "_call", lambda operation, payload: requests.append((operation, payload)) or {})
    settings = [{"class_path": "/Script/MovieRenderPipelineCore.MoviePipelineOutputSetting", "properties": {
        "OutputResolution": "(X=1920,Y=1080)", "OutputFrameRate": "(Numerator=24000,Denominator=1001)",
    }}]
    movie_render.movie_render_settings_set("Job_1", settings)
    assert requests == [("movie_render_settings_set", {"job_id": "Job_1", "settings": settings, "dry_run": False})]


@pytest.mark.parametrize("operation", ["movie_render_status", "movie_render_cancel"])
def test_render_identity_is_required(operation):
    assert "render_id" in payload_schema_for(operation)["required"]


def test_optional_job_fields_are_not_sent_as_null(monkeypatch):
    monkeypatch.setattr(movie_render, "_call", lambda operation, payload: payload)
    assert movie_render.movie_render_job_set(job_id="Job_1", enabled=False) == {
        "job_id": "Job_1", "enabled": False, "dry_run": False,
    }
