"""Dynamic expressions retain nested input contracts and local overrides."""

import pytest

from ue_node_nexus_mcp.transcode.niagara_dynamic import parse_dynamic, canonical_dynamic, raw_dynamic
from ue_node_nexus_mcp.transcode.raw.niagara import input_value_text
from ue_node_nexus_mcp.transcode.diff.niagara import diff_niagara
from ue_node_nexus_mcp.transcode.diff.plan import AssetPlan
from ue_node_nexus_mcp.transcode.text.parser import parse

SCRIPT = "/Niagara/DynamicInputs/UniformRange/V2/RandomRangeFloat.RandomRangeFloat"


def test_nested_expression_and_link_keep_typed_intent():
    text = f"@dynamic({SCRIPT},Maximum=@dynamic({SCRIPT},Minimum=4),Minimum=@link(User.Min))"
    tree = parse_dynamic(text)
    assert tree["inputs"]["Minimum"] == dict(mode="link", value="User.Min")
    assert tree["inputs"]["Maximum"]["dynamic"]["inputs"]["Minimum"]["value"] == "4"
    assert canonical_dynamic(text) == text


@pytest.mark.parametrize("text", ["@dynamic()", "@dynamic(Random)", f"@dynamic({SCRIPT},Min=1,Min=2)",
                                 f"@dynamic({SCRIPT},Min=@dynamic)"])
def test_incomplete_dynamic_expression_is_rejected(text):
    with pytest.raises(ValueError):
        parse_dynamic(text)


def test_native_defaults_and_parameter_order_have_one_representation():
    native = dict(script=SCRIPT, inputs=[dict(name="Minimum", type="float", default="0", value="0.000000", has_override=True),
                                        dict(name="Maximum", type="float", default="1", value="20.000000", has_override=True)])
    expected = f"@dynamic({SCRIPT},Maximum=20)"
    assert raw_dynamic(native, input_value_text) == expected
    assert canonical_dynamic(f"@dynamic({SCRIPT},Minimum=0,Maximum=20.0)", native) == expected


def test_dynamic_diff_produces_structured_recursive_operation():
    document, sink = parse(f"""nexus: 1
asset: /Game/NS_Dynamic
class: NiagaraSystem
schema: test
[emitter Rain]
[stack Rain/EmitterUpdate]
spawn : /Niagara/Modules/Emitter/SpawnRate.SpawnRate(SpawnRate=@dynamic({SCRIPT},Minimum=1,Maximum=10))
""")
    assert not sink.has_errors
    plan = AssetPlan("/Game/NS_Dynamic", "niagara_system")
    diff_niagara(document, None, plan, "niagara_system")
    assert not plan.has_errors
    dynamic = next(verb for verb in plan.verbs if verb.op == "ns_module_input_dynamic")
    assert dynamic.args["dynamic"]["inputs"]["Maximum"] == dict(mode="set", value="10")


def test_existing_custom_hlsl_child_keeps_the_tree_opaque():
    native = dict(script=SCRIPT, inputs=[dict(name="Minimum", type="float", has_override=True, dynamic=True)])
    assert raw_dynamic(native, input_value_text) == "@dynamic"


def test_dynamic_vectors_share_native_binary32_value_contracts():
    native = dict(script=SCRIPT, inputs=[dict(name="Minimum", type="Vector2", value="(X=1,Y=2)", has_override=True)])
    assert canonical_dynamic(f"@dynamic({SCRIPT},Minimum=(1,2))", native) == raw_dynamic(native, input_value_text)
