"""Stage identity survives authoring, native GUID assignment and reload."""

from copy import deepcopy

from ue_node_nexus_mcp.transcode.diff.niagara import diff_niagara
from ue_node_nexus_mcp.transcode.diff.plan import AssetPlan
from ue_node_nexus_mcp.transcode.errors import DiagnosticSink
from ue_node_nexus_mcp.transcode.lint.niagara import lint_niagara
from ue_node_nexus_mcp.transcode.raw.codec import document_from_raw
from ue_node_nexus_mcp.transcode.raw.identity import result_ids
from ue_node_nexus_mcp.transcode.text.parser import parse
from ue_node_nexus_mcp.transcode.collaboration.semantic.snapshot import capture, from_raw, text_of
from ue_node_nexus_mcp.transcode.collaboration.semantic.normalization import normalize_snapshot

ASSET = "/Game/Tests/NS_Stages"
CLASS = "/Script/Niagara.NiagaraSimulationStageGeneric"


def authored():
    doc, errors = parse(f"""nexus: 1
asset: {ASSET}
class: NiagaraSystem
schema: test
[emitter Rain]
Enabled = True
[stages Rain]
solve : {CLASS} {{ SimulationStageName=Solve, Enabled=False }}
hit : EventHandler {{ SourceEventName=Collision }}
[stack Rain/Stage:solve]
velocity : /Niagara/Modules/Update/Velocity.Velocity(Speed=2)
[stack Rain/Event:hit]
""")
    assert not errors.has_errors
    return doc


def native():
    return dict(raw_version=1, asset_path=ASSET, kind="niagara_system", **{
        "class": "/Script/Niagara.NiagaraSystem", "schema_key": "test", "props": [],
        "niagara": dict(user_params=[], emitters=[dict(name="Rain", guid="emitter", enabled=True, props=[],
            stages=[
                dict(kind="Stage", guid="stage-native", name="Solve", **{"class": CLASS}, props=[
                    dict(name="SimulationStageName", type="FName", value="Solve", default="None"),
                    dict(name="Enabled", type="bool", value="False", default="True")]),
                dict(kind="Event", guid="event-native", name="Collision", **{"class": "EventHandler"}, props=[
                    dict(name="SourceEventName", type="FName", value="Collision", default="None")])],
            stacks=[dict(group="Stage:stage-native", modules=[dict(guid="module-native",
                script="/Niagara/Modules/Update/Velocity.Velocity", script_short="Velocity", inputs=[
                    dict(name="Speed", type="float", value="2", default="0", has_override=True)])]),
                dict(group="Event:event-native", modules=[])], renderers=[])])})


def test_stage_creation_precedes_stack_module_writes():
    doc = authored()
    plan = AssetPlan(ASSET, "niagara_system")
    diff_niagara(doc, None, plan, "niagara_system")
    operations = [verb.op for verb in plan.verbs]
    assert operations.index("ns_stage_add") < operations.index("ns_module_add")
    assert operations.count("ns_stage_add") == 2
    assert next(v for v in plan.verbs if v.op == "ns_module_add").args["group"] == "Stage:solve"
    sink = DiagnosticSink()
    lint_niagara(doc, "niagara_system", None, sink)
    assert not sink.has_errors


def test_raw_readback_keeps_new_stage_and_module_aliases():
    raw, doc = native(), authored()
    ids = result_ids(raw, doc, {"solve": "stage-native", "hit": "event-native", "velocity": "module-native"})
    actual, _, _ = document_from_raw(raw, previous_ids=ids)
    assert [decl.id for decl in actual.section("stages", "Rain").decls()] == ["solve", "hit"]
    assert actual.section("stack", "Rain/Stage:solve").decls()[0].id == "velocity"
    assert actual.section("stack", "Rain/Event:hit") is not None
    plan = AssetPlan(ASSET, "niagara_system")
    diff_niagara(deepcopy(actual), actual, plan, "niagara_system")
    assert plan.empty


def test_removed_stage_is_one_native_deletion():
    base = authored()
    local = deepcopy(base)
    local.section("stages", "Rain").entries.pop(0)
    local.sections.remove(local.section("stack", "Rain/Stage:solve"))
    plan = AssetPlan(ASSET, "niagara_system")
    diff_niagara(local, base, plan, "niagara_system")
    assert [(v.op, v.args.get("id")) for v in plan.verbs] == [("ns_stage_remove", "solve")]


def test_stack_requires_declared_identity():
    doc = authored()
    doc.section("stack", "Rain/Stage:solve").args = "Rain/Stage:missing"
    sink = DiagnosticSink()
    lint_niagara(doc, "niagara_system", None, sink)
    assert any(item.code == "unknown_stage" for item in sink.items)


def test_stage_snapshots_keep_scope_and_inherited_ownership():
    raw = native()
    other = deepcopy(raw["niagara"]["emitters"][0])
    other.update(name="Other", guid="emitter-other")
    raw["niagara"]["emitters"].append(other)
    state = from_raw(raw)
    for _ in range(3):
        edited = capture(text_of(state), state, "author", "niagara_system")
        normalized = normalize_snapshot(edited, state)
        assert normalized["semantic"] == state["semantic"]
        actual = from_raw(raw, normalized)
        assert actual["semantic"] == state["semantic"]
        state = actual
    stage_bindings = [binding for binding in state["bindings"].values() if binding["scope"].startswith("stages:")]
    assert len(stage_bindings) == 4
    assert len({binding["alias"] for binding in stage_bindings}) == 4


def test_legacy_opaque_stack_mutations_require_pull():
    from ue_node_nexus_mcp.transcode.text.model import Decl, Section

    base = authored()
    legacy = Section("stack", "Rain/Stage:legacy", [Decl("opaque", "@opaque", [(None, "Stage:legacy")])])
    base.sections.append(legacy)
    mixed = deepcopy(base)
    mixed.section("stack", "Rain/Stage:legacy").entries.append(Decl("new", "Module"))
    sink = DiagnosticSink()
    lint_niagara(mixed, "niagara_system", None, sink)
    assert sink.has_errors
    removed = deepcopy(base)
    removed.sections.remove(removed.section("stack", "Rain/Stage:legacy"))
    plan = AssetPlan(ASSET, "niagara_system")
    diff_niagara(removed, base, plan, "niagara_system")
    assert plan.has_errors


def test_stage_and_event_interleaving_has_one_canonical_order():
    state = from_raw(native())
    document, errors = parse(text_of(state))
    assert not errors.has_errors
    document.section("stages", "Rain").entries.reverse()
    from ue_node_nexus_mcp.transcode.text.emitter import emit

    reordered = capture(emit(document), state, "author", "niagara_system")
    assert normalize_snapshot(reordered, state)["semantic"] == state["semantic"]


def test_removal_precedes_remaining_stage_indices():
    from ue_node_nexus_mcp.transcode.text.model import Decl

    base = authored()
    base.section("stages", "Rain").entries.append(Decl("inherited", CLASS))
    local = deepcopy(base)
    local.section("stages", "Rain").entries.pop(0)
    local.sections.remove(local.section("stack", "Rain/Stage:solve"))
    plan = AssetPlan(ASSET, "niagara_system")
    diff_niagara(local, base, plan, "niagara_system")
    operations = [(verb.op, verb.args["id"]) for verb in plan.verbs]
    assert operations.index(("ns_stage_remove", "solve")) < operations.index(("ns_stage_move", "inherited"))
