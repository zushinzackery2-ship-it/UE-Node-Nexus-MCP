"""Apply dynamic input trees through publication and verify cold readback."""

import json
import sys
import time

from tests.live.editor.session import EditorSession
from tests.live.niagara_stages import ROOT, ENGINE, ASSET
from tests.live.niagara_stage_modules import refresh_plugins, document_file
from tests.stress.workflow import Campaign
from ue_node_nexus_mcp.transcode.text.emitter import emit
from ue_node_nexus_mcp.transcode.text.model import Decl, Section
from ue_node_nexus_mcp.transcode.text.parser import parse

SCRIPT = "/Niagara/DynamicInputs/UniformRange/V2/RandomRangeFloat.RandomRangeFloat"


def main():
    directory = ROOT / "build/coverage" / sys.argv[1]
    project = directory / "Project/NexusStages.uproject"
    refresh_plugins(project)
    state = json.loads((directory / "Workflow/state.json").read_text(encoding="utf-8"))
    state["root"] = ASSET
    report = dict(ok=False, edits=[])
    try:
        with EditorSession(project, ENGINE, "Dynamic", allow_low_memory=True) as session:
            session.verify_builds(project.parent / "Plugins")
            campaign = Campaign(session, directory / "Dynamic", [], 2701, state)
            campaign.call("pull", paths=[ASSET])
            file = document_file(state, "NS_Stages")
            document, sink = parse(file.read_text(encoding="utf-8"))
            assert not sink.has_errors
            stack = document.section("stack", "Rain/EmitterUpdate")
            if "rate" not in stack.decl_map():
                stack.entries.append(Decl("rate", "/Niagara/Modules/Emitter/SpawnRate.SpawnRate", [("SpawnRate", "2")]))
            if document.section("user") is None:
                document.sections.append(Section("user", "", [Decl("Max", "float", default="30")]))
            file.write_text(emit(document), encoding="utf-8")
            campaign.call("commit", all=True, message="Add spawn rate and a user parameter")
            campaign.call("push", isolation="off")
            values = [f"@dynamic({SCRIPT},Minimum=1,Maximum=10)",
                      f"@dynamic({SCRIPT},Minimum=@dynamic({SCRIPT},Minimum=2,Maximum=4),Maximum=@link(User.Max))",
                      f"@dynamic({SCRIPT},Maximum=12)", "5", f"@dynamic({SCRIPT},Minimum=2,Maximum=@link(User.Max))"]
            for value in values:
                campaign.call("pull", paths=[ASSET])
                document, sink = parse(file.read_text(encoding="utf-8"))
                assert not sink.has_errors
                rate = document.section("stack", "Rain/EmitterUpdate").decl_map()["rate"]
                rate.args = [(name, item) for name, item in rate.args if name != "SpawnRate"] + [("SpawnRate", value)]
                file.write_text(emit(document), encoding="utf-8")
                campaign.call("lint")
                campaign.call("commit", all=True, message="Edit dynamic input " + value)
                report["edits"].append(campaign.call("push", isolation="off"))
                campaign.call("pull", paths=[ASSET])
                report.setdefault("texts", []).append(file.read_text(encoding="utf-8"))
            report["warm"] = session.require("asset_compile", asset_path=ASSET)
            session.require("asset_save", asset_path=ASSET, only_if_dirty=False)
            time.sleep(3)
        with EditorSession(project, ENGINE, "DynamicCold", allow_low_memory=True) as session:
            campaign = Campaign(session, directory / "DynamicCold", [], 2701, state)
            report["cold"] = campaign.reopened()
            report["compile"] = session.require("asset_compile", asset_path=ASSET)
            session.require("asset_save", asset_path=ASSET, only_if_dirty=False)
            time.sleep(3)
        report["ok"] = True
    finally:
        (directory / "dynamic-report.json").write_text(json.dumps(report, ensure_ascii=False, indent=2), encoding="utf-8")
    print(json.dumps(dict(ok=report["ok"], report=str(directory / "dynamic-report.json"))))


if __name__ == "__main__":
    main()
