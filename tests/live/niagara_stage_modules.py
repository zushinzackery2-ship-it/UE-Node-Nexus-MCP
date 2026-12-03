"""Exercise real GPU-stage modules and CPU event generation through ue_sync."""

import json
from pathlib import Path
import sys
import time
import shutil

from tests.live.editor.session import EditorSession
from tests.live.niagara_stages import ROOT, ENGINE, ASSET
from tests.stress.workflow import Campaign
from tests.compile_check.prepare_host import sync_directory
from ue_node_nexus_mcp.transcode.text.emitter import emit
from ue_node_nexus_mcp.transcode.text.model import Decl, Prop
from ue_node_nexus_mcp.transcode.text.parser import parse

EVENT = "/Game/StageAuthoring/NS_Events.NS_Events"


def document_file(state, name):
    files = list(Path(state["files_root"]).rglob(name + "*.nexus"))
    assert len(files) == 1, files
    return files[0]


def refresh_plugins(project):
    for plugin in ("UeNodeNexusBridge", "UeNodeNexusVfxBridge"):
        source = ROOT / "build/validation/Plugins" / plugin
        target = project.parent / "Plugins" / plugin
        for folder in ("Source", "Config", "Resources"):
            sync_directory(source / folder, target / folder, project.parent)
        for item in (source / "Binaries/Win64").iterdir():
            if item.suffix in (".dll", ".modules"):
                shutil.copy2(item, target / "Binaries/Win64" / item.name)
        shutil.copy2(source / "BuildIdentity.json", target / "BuildIdentity.json")


def main():
    directory = ROOT / "build/coverage" / sys.argv[1]
    project = directory / "Project/NexusStages.uproject"
    refresh_plugins(project)
    state = json.loads((directory / "Workflow/state.json").read_text(encoding="utf-8"))
    state["root"] = "/Game/StageAuthoring"
    report = dict(ok=False)
    try:
        with EditorSession(project, ENGINE, "StageModules", allow_low_memory=True) as session:
            session.verify_builds(project.parent / "Plugins")
            campaign = Campaign(session, directory / "Modules", [], 2701, state)
            campaign.call("pull", paths=[ASSET])
            file = document_file(state, "NS_Stages")
            document, sink = parse(file.read_text(encoding="utf-8"))
            assert not sink.has_errors
            stack = document.section("stack", "Rain/Stage:first")
            if "color" not in stack.decl_map():
                stack.entries.append(Decl(id="color", type_name="/Niagara/Modules/Update/Color/Color.Color"))
            file.write_text(emit(document), encoding="utf-8")
            campaign.call("commit", all=True, message="Author a GPU stage color module")
            report["gpu_push"] = campaign.call("push", isolation="off")
            report["gpu_compile"] = session.require("asset_compile", asset_path=ASSET)
            session.require("asset_save", asset_path=ASSET, only_if_dirty=False)
            if not (project.parent / "Content/StageAuthoring/NS_Events.uasset").exists():
                session.require("niagara_system_create", asset_path=EVENT, dry_run=False)
                session.require("niagara_emitter_create", asset_path=EVENT, name="Events", mode="from_asset",
                                source_emitter_path="/Niagara/DefaultAssets/Templates/Emitters/Minimal.Minimal", dry_run=False)
            session.require("asset_save", asset_path=EVENT, only_if_dirty=False)
            campaign.call("pull", discover=True)
            file = document_file(state, "NS_Events")
            document, sink = parse(file.read_text(encoding="utf-8"))
            assert not sink.has_errors
            document.section("emitter", "Events").entries.append(Prop("bRequiresPersistentIDs", "True"))
            document.section("stack", "Events/ParticleUpdate").entries.append(
                Decl(id="generate", type_name="/Niagara/Modules/Events/GenerateLocationEvent.GenerateLocationEvent"))
            file.write_text(emit(document) + """
[stages Events]
receive : EventHandler { SourceEventName=LocationEvent, ExecutionMode=EveryParticle, MaxEventsPerFrame=1 }
[stack Events/Event:receive]
receive_location : /Niagara/Modules/Events/ReceiveLocationEvent.ReceiveLocationEvent()
""", encoding="utf-8")
            campaign.call("lint")
            campaign.call("commit", all=True, message="Author CPU location event generation and reception")
            report["event_push"] = campaign.call("push", isolation="off")
            report["event_compile"] = session.require("asset_compile", asset_path=EVENT)
            session.require("asset_save", asset_path=EVENT, only_if_dirty=False)
            report["event_modules"] = session.require("niagara_modules_list", asset_path=EVENT,
                                                       usage="ParticleEventScript", format="full")
            time.sleep(3)
        with EditorSession(project, ENGINE, "StageModulesCold", allow_low_memory=True) as session:
            campaign = Campaign(session, directory / "ModulesCold", [], 2701, state)
            report["cold"] = campaign.reopened()
            for asset in (ASSET, EVENT):
                report[asset] = session.require("asset_compile", asset_path=asset)
                session.require("asset_save", asset_path=asset, only_if_dirty=False)
            time.sleep(3)
        report["ok"] = True
    finally:
        (directory / "modules-report.json").write_text(json.dumps(report, ensure_ascii=False, indent=2), encoding="utf-8")
    print(json.dumps(dict(ok=report["ok"], report=str(directory / "modules-report.json"))))


if __name__ == "__main__":
    main()
