"""Count MCP calls for three matched UE workflows in an already seeded host."""

import argparse
from collections import Counter
import json
import os
from pathlib import Path
import re
import time

from tests.live.editor.session import EditorSession
from tests.live.issues30 import FULL, MAP, ROOT, prepare, use_session
from tests.performance.issues30_bridge import stats
from tests.performance.issues30_publication import ASSETS, PublicationRun
from ue_node_nexus_mcp.facade.entry import ue_execute, ue_read
from ue_node_nexus_mcp.facade.sync import ue_sync


class Calls:
    def __init__(self):
        self.names = []

    def execute(self, name, **payload):
        self.names.append(name)
        result = ue_execute(name, payload, FULL)
        assert result.get("ok"), result
        return result["data"]

    def sync(self, name, paths=None, **options):
        self.names.append(name)
        result = ue_sync(name, paths, options)
        assert result.get("ok"), result
        return result["data"]

    def read(self, target, **options):
        self.names.append("read_" + target)
        result = ue_read(target, **options)
        assert result.get("ok"), result
        return result["data"]


def setup(calls, root):
    stored = root / "Mirror/NexusIssues30/.nexus/collaboration"
    workspaces = [stored / "workspaces" / row["id"] for row in calls.sync("workspaces")["workspaces"]
                  if row.get("agent_id") == "nexus-perf" and not row.get("closed")]
    assert len(workspaces) == 1, workspaces
    material = workspaces[0] / "files/NexusPerf/M_00.mat.nexus"
    assert material.is_file(), material
    calls.execute("level_open", map_path=MAP, dry_run=False)
    return workspaces[0].name, material


def publish_capture(calls, workspace, file, after, index):
    text = file.read_text(encoding="utf-8")
    value = 0.6875 + index / 64
    if f"R={value}" in text:
        value -= 0.375
    updated, replacements = re.subn(r"R=[0-9.]+", f"R={value}", text, count=1)
    assert replacements and updated != text, (file, text)
    file.write_text(updated, encoding="utf-8", newline="\n")
    if after:
        report = calls.sync("apply", [ASSETS[0]], agent_id="nexus-perf")
    else:
        calls.sync("lint", [ASSETS[0]], workspace_id=workspace)
        calls.sync("stage", [ASSETS[0]], workspace_id=workspace, dry_run=False)
        calls.sync("commit", [ASSETS[0]], workspace_id=workspace, dry_run=False, message="workflow edit")
        report = calls.sync("push", [ASSETS[0]], workspace_id=workspace, dry_run=False)
    assert report["status"] == "published" and report["applied"] == 1, report
    capture = calls.execute("viewport_capture", filename=f"workflow_{index}", target="level", timeout_seconds=12)
    deadline = time.monotonic() + 15
    while not capture.get("done") and capture.get("state") not in ("succeeded", "complete", "completed"):
        if time.monotonic() >= deadline:
            break
        time.sleep(1)
        calls.names.append("viewport_capture_status")
        response = ue_execute("viewport_capture_status", dict(file_path=capture["file_path"], capture_id=capture.get("capture_id")), FULL)
        capture = response.get("data", capture)
    success = Path(capture["file_path"]).is_file() and capture.get("done") is True
    if after:
        assert success, capture
    return dict(ok=success, state=capture.get("state"), file_path=capture["file_path"])


def actor_inputs(index):
    return [dict(class_path="/Script/Engine.StaticMeshActor", label=f"NexusWorkflow_{index}_{item}",
                 location=dict(x=100 + 150 * item, y=200 + 150 * index, z=100)) for item in range(5)]


def batch_actors(calls, after, index):
    spawns = actor_inputs(index)
    material = ASSETS[0]
    if after:
        operations = [dict(operation="level_actors_spawn_batch", payload=dict(items=spawns))]
        items = [dict(actor_path=f"$steps[0].data.created_ids.{item}", component="StaticMeshComponent0",
                      properties=dict(StaticMesh="/Engine/BasicShapes/Cube.Cube")) for item in range(5)]
        operations.append(dict(operation="level_actors_properties_set", payload=dict(items=items)))
        operations.extend(dict(operation="component_materials_set", payload=dict(
            component_path=f"$steps[0].data.created_ids.{item}.StaticMeshComponent0", slot_index=0, material_path=material))
            for item in range(5))
        hidden = [dict(actor_path=f"$steps[0].data.created_ids.{item}", properties=dict(bHidden=False)) for item in range(5)]
        operations.append(dict(operation="level_actors_properties_set", payload=dict(items=hidden)))
        operations.append(dict(operation="editor_save_all", payload={}))
        result = calls.execute("batch_execute", operations=operations)
        assert result["failed"] == 0 and len(result["items"][0]["created_ids"]) == 5, result
        return result["items"][0]["created_ids"][0]
    actors = []
    for spawn in spawns:
        actor = calls.execute("level_actor_spawn", dry_run=False, **spawn)["actor_path"]
        actors.append(actor)
        calls.execute("level_actor_properties_set", actor_path=actor, component="StaticMeshComponent0", dry_run=False,
                      properties=dict(StaticMesh="/Engine/BasicShapes/Cube.Cube"))
        calls.execute("component_materials_set", component_path=actor + ".StaticMeshComponent0", slot_index=0,
                      material_path=material, dry_run=False)
        calls.execute("level_actor_properties_set", actor_path=actor, properties=dict(bHidden=False), dry_run=False)
    calls.execute("editor_save_all")
    return actors[0]


def read_scene(calls, actor_path):
    level_data = calls.read("level")
    if "artifact" in level_data:
        level_data = calls.read("artifact", query=dict(artifact_id=level_data["artifact"]["id"], path="data.text"))
    assert "NexusWorkflow" in json.dumps(level_data), level_data
    object_data = calls.execute("object_properties_get", object_path=actor_path, property_names=["bHidden"])
    assert object_data["items"], object_data


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    parser.add_argument("--engine", type=Path, required=True)
    parser.add_argument("--after", action="store_true")
    parser.add_argument("--build", type=Path, help="start a new seeded host using these built plugins")
    args = parser.parse_args()
    root, engine = args.directory.resolve(), args.engine.resolve()
    root.relative_to(ROOT / "build")
    project = prepare(root, args.build.resolve()) if args.build else root / "NexusIssues30.uproject"
    with EditorSession(project, engine, "workflow-perf", allow_low_memory=True) as editor, use_session(editor):
        if args.build:
            editor.verify_builds()
            PublicationRun(editor).seed()
        os.environ["UE_NEXUS_TRANSCODE_DIR"] = str(root / "Mirror")
        calls = Calls()
        workspace, material = setup(calls, root)
        samples = dict(material=[], actors=[], read=[])
        traces = dict(material=[], actors=[], read=[])
        captures = []
        for index in range(6):
            calls.names.clear()
            captures.append(publish_capture(calls, workspace, material, args.after, index))
            traces["material"].append(list(calls.names))
            calls.names.clear()
            actor = batch_actors(calls, args.after, index)
            traces["actors"].append(list(calls.names))
            calls.names.clear()
            read_scene(calls, actor)
            traces["read"].append(list(calls.names))
        for name, trace in traces.items():
            samples[name] = dict(call_count=stats([len(row) for row in trace[1:]]), calls=[dict(Counter(row)) for row in trace[1:]])
        samples["material"]["captures"] = captures[1:]
        report = dict(warmup=1, repeats=5, after=args.after, samples=samples)
        (root / "workflow-performance.json").write_text(json.dumps(report, indent=2), encoding="utf-8")
        print(json.dumps(report))


if __name__ == "__main__":
    main()
