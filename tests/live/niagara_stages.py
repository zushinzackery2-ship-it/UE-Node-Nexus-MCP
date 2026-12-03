"""Author simulation stages through the text workspace, then reopen the editor."""

import json
import os
from pathlib import Path
import shutil
import sys

from tests.live.editor.prepare import stage_plugins
from tests.live.editor.session import EditorSession
from tests.stress.workflow import Campaign
from ue_node_nexus_mcp.transcode.text.parser import parse
from ue_node_nexus_mcp.transcode.text.emitter import emit

ROOT = Path(__file__).resolve().parents[2]
ENGINE = Path(os.environ.get("UE_NEXUS_ENGINE_DIR", "D:/Program Files/Epic Games/UE_5.8"))
ASSET = "/Game/StageAuthoring/NS_Stages.NS_Stages"


def main():
    directory = ROOT / "build/coverage" / (sys.argv[1] if len(sys.argv) > 1 else "stages-live")
    project = directory / "Project/NexusStages.uproject"
    report = dict(ok=False, steps=[])
    project.parent.mkdir(parents=True, exist_ok=True)
    stage_plugins(ROOT / "build/validation", project.parent)
    shutil.copy2(ROOT / "tests/compile_check/fixtures/NexusValidation.uproject", project)
    state = {}
    try:
        with EditorSession(project, ENGINE, "Stages", allow_low_memory=True) as session:
            session.verify_builds(project.parent / "Plugins")
            session.require("niagara_system_create", asset_path=ASSET, dry_run=False)
            session.require("niagara_emitter_create", asset_path=ASSET, name="Rain", mode="from_asset",
                            source_emitter_path="/Niagara/DefaultAssets/Templates/Emitters/Minimal.Minimal", dry_run=False)
            session.require("asset_save", asset_path=ASSET, only_if_dirty=False)
            campaign = Campaign(session, directory / "Workflow", [], 2701)
            campaign.initialize()
            state = campaign.state
            state["root"] = ASSET
            campaign.call("pull", paths=[ASSET])
            files = list(Path(state["files_root"]).rglob("NS_Stages*.nexus"))
            assert len(files) == 1, files
            file = files[0]
            document, sink = parse(file.read_text(encoding="utf-8"))
            assert not sink.has_errors
            emitter = document.section("emitter", "Rain")
            from ue_node_nexus_mcp.transcode.text.model import Prop

            emitter.entries = [item for item in emitter.entries if not isinstance(item, Prop) or item.key != "SimTarget"]
            emitter.entries.append(Prop("SimTarget", "GPUComputeSim"))
            file.write_text(emit(document) + """
[stages Rain]
first : /Script/Niagara.NiagaraSimulationStageGeneric { SimulationStageName=First, NumIterations=2 }
second : /Script/Niagara.NiagaraSimulationStageGeneric { SimulationStageName=Second, Enabled=False }
[stack Rain/Stage:first]
[stack Rain/Stage:second]
""", encoding="utf-8")
            campaign.call("lint")
            campaign.call("commit", all=True, message="Create simulation stages")
            report["steps"].append(campaign.call("push", isolation="off"))
            session.require("asset_save", asset_path=ASSET, only_if_dirty=False)
            session.saved_packages.add(ASSET.split(".")[0])
            campaign.call("pull", paths=[ASSET])
            text = file.read_text(encoding="utf-8")
            assert "Stage:first" in text and "Stage:second" in text, text
            document, sink = parse(text)
            stages = document.section("stages", "Rain")
            stages.entries.reverse()
            file.write_text(emit(document), encoding="utf-8")
            campaign.call("commit", all=True, message="Reorder simulation stages")
            report["steps"].append(campaign.call("push", isolation="off"))
            report["warm"] = session.require("asset_compile", asset_path=ASSET)
            session.require("asset_save", asset_path=ASSET, only_if_dirty=False)
        with EditorSession(project, ENGINE, "StagesCold", allow_low_memory=True) as session:
            session.verify_builds(project.parent / "Plugins")
            campaign = Campaign(session, directory / "Cold", [], 2701, state)
            report["cold"] = campaign.reopened()
            report["compile"] = session.require("asset_compile", asset_path=ASSET)
            session.require("asset_save", asset_path=ASSET, only_if_dirty=False)
        report["ok"] = True
    finally:
        (directory / "report.json").write_text(json.dumps(report, ensure_ascii=False, indent=2), encoding="utf-8")
    print(json.dumps(dict(ok=report["ok"], report=str(directory / "report.json"))))


if __name__ == "__main__":
    main()
