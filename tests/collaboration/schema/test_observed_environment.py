"""Online observations and offline conflict resolution use one published catalog."""

from pathlib import Path

import pytest

from ue_node_nexus_mcp.transcode.sync.project import resolve_context
from tests.collaboration.support.publication import ASSET, call, edit, project as project


@pytest.mark.parametrize("operation", ["fetch", "pull"])
def test_online_observation_publishes_schema_for_offline_actions(project, operation):
    ue, env, first, _ = project
    ue.schema_key = "5.5.4-observed"
    report = call(project, operation, first)
    assert report["schema_key"] == ue.schema_key
    offline = resolve_context(ue, env=env, offline=True)
    assert offline.schema_key == ue.schema_key
    assert offline.schema.available


def test_pull_conflict_can_be_resolved_offline_without_explicit_schema_refresh(project):
    ue, env, first, second = project
    edit(first, "Constant(R=0.000001)", "Constant(R=0.2)")
    call(project, "commit", first, all=True, message="local")
    node = next(item for item in ue.assets[ASSET]["graph"]["nodes"] if item["class_short"] == "Constant")
    next(prop for prop in node["props"] if prop["name"] == "R")["value"] = "0.3"
    ue.schema_key = "5.5.4-conflicting"
    report = call(project, "pull", first)
    assert report["status"] == "conflict"
    assert all(row["conflict_type"] != "history_schema_conflict" for row in report["conflicts"])
    resolved = call(project, "resolve", first, merge_id=report["merge_id"], all=True, choice="theirs")
    assert resolved["status"] == "ready"
    finished = call(project, "continue", first, merge_id=report["merge_id"])
    assert finished["status"] == "completed"
    assert "Constant(R=0.3)" in Path(first["file_paths"][ASSET]).read_text(encoding="utf-8")
