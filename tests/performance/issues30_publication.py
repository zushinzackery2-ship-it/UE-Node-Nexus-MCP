"""Measure lint, commits and batches of five independent saved UE materials."""

import argparse
import json
from pathlib import Path
import time

from tests.live.editor.session import EditorSession
from tests.live.issues30 import ROOT, prepare
from tests.performance.issues30_bridge import stats
from tests.performance.measurement import locks
from ue_node_nexus_mcp.transcode.storage.paths import text_path
from ue_node_nexus_mcp.transcode.sync.service import run_sync


ASSETS = [f"/Game/NexusPerf/M_{index:02}.M_{index:02}" for index in range(5)]


class PublicationRun:
    def __init__(self, editor):
        self.editor = editor
        self.mirror = editor.project.parent / "Mirror"
        self.environment = dict(UE_NEXUS_TRANSCODE_DIR=str(self.mirror))
        self.workspace = None
        self.export_lengths = []

    def bridge(self, operation, payload):
        response = self.editor.call(operation, payload)
        if operation in ("transcode_export", "vfx_transcode_export"):
            self.export_lengths.append(len(payload.get("asset_paths", ())))
        return response

    def run(self, action, paths=None, **options):
        options["dry_run"] = False
        if self.workspace:
            options["workspace_id"] = self.workspace["id"]
        result = run_sync(self.bridge, action, paths, options, env=self.environment)
        assert not result.get("error_count"), result
        return result

    def seed(self):
        schema = self.run("init", pull_all=False)["schema_key"]
        project = self.mirror / self.editor.project.stem
        for asset in ASSETS:
            path = text_path(project, asset, "material")
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(f"nexus: 1\nasset: {asset}\nclass: Material\nschema: {schema}\n\n"
                            "[asset]\nTwoSided = true\n\n[graph]\nc : Constant(R=0.25) @ 0,0\nc -> out.BaseColor\n", encoding="utf-8")
        self.run("push", ASSETS)
        self.workspace = self.run("checkout", ASSETS, agent_id="nexus-perf")

    def edit(self, asset, old, new):
        file = Path(self.workspace["file_paths"][asset])
        text = file.read_text(encoding="utf-8")
        assert old in text, text
        file.write_text(text.replace(old, new), encoding="utf-8", newline="\n")

    def sample(self, repeat):
        value = "R=0.25" if repeat == 0 else f"R={0.5 + (repeat - 1) / 32}"
        next_value = f"R={0.5 + repeat / 32}"
        self.edit(ASSETS[0], value, next_value)
        with locks() as recorded:
            started = time.perf_counter()
            self.run("lint", [ASSETS[0]])
            lint_seconds = time.perf_counter() - started
        lint_held = sum(row[2] for row in recorded)
        with locks() as recorded:
            started = time.perf_counter()
            self.run("commit", [ASSETS[0]], all=True, message=f"single file {repeat}")
            commit_seconds = time.perf_counter() - started
        commit_held = sum(row[2] for row in recorded)
        for asset in ASSETS[1:]:
            self.edit(asset, value, next_value)
        self.run("commit", ASSETS, all=True, message=f"remaining changes {repeat}")
        self.export_lengths.clear()
        started = time.perf_counter()
        report = self.run("push", ASSETS)
        push_seconds = time.perf_counter() - started
        assert report["status"] == "published" and report["applied"] == len(ASSETS), report
        return dict(lint_seconds=lint_seconds, lint_held_seconds=lint_held, commit_seconds=commit_seconds,
                    commit_held_seconds=commit_held, push_seconds=push_seconds, export_calls=len(self.export_lengths),
                    requested_exports=sum(self.export_lengths))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    parser.add_argument("--engine", type=Path, required=True)
    parser.add_argument("--build", type=Path)
    args = parser.parse_args()
    root, engine = args.directory.resolve(), args.engine.resolve()
    root.relative_to(ROOT / "build")
    project = prepare(root, args.build.resolve() if args.build else None)
    plugin_root = None if args.build else engine / "Engine/Plugins/Marketplace"
    with EditorSession(project, engine, "publication-perf", allow_low_memory=True) as editor:
        build = editor.verify_builds(plugin_root)["build"]["UeNodeNexusBridge"]
        run = PublicationRun(editor)
        run.seed()
        rows = [run.sample(repeat) for repeat in range(6)][1:]
        report = dict(warmup=1, repeats=5, assets=ASSETS, fingerprint=build["source_fingerprint"], samples=rows,
                      stats={name: stats([row[name] for row in rows]) for name in rows[0]})
        (root / "publication-performance.json").write_text(json.dumps(report, indent=2), encoding="utf-8")
        print(json.dumps(report))


if __name__ == "__main__":
    main()
