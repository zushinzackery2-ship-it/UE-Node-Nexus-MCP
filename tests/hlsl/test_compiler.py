"""Language semantics, stable identities and diagnostics for HLSL node blocks."""

import pytest

from ue_node_nexus_mcp.hlsl.compiler import compile_source
from ue_node_nexus_mcp.hlsl.syntax import CompileError


def compile(text):
    return compile_source(text, "Main", "/Game/MF_Hlsl")[0].section("graph")


def test_rim_math_is_native_nodes_with_stable_interface_and_expression_ids():
    source = "float Main(float3 N,float3 V){float f=saturate(dot(normalize(N),normalize(V)));return pow(1.0-f,5.0);}"
    first, second = compile(source), compile(source.replace("5.0", "4.0"))
    assert all(node.type_name != "Custom" for node in first.decls())
    assert [n.id for n in first.decls() if n.type_name == "FunctionInput"] == [n.id for n in second.decls() if n.type_name == "FunctionInput"]
    assert set(n.id for n in first.decls() if n.type_name == "Saturate") == set(n.id for n in second.decls() if n.type_name == "Saturate")


def test_helper_loops_swizzles_and_multiple_outputs():
    graph = compile("""
float2 Twist(float2 uv){return uv.yx * float2(2,3);}
float Main(float2 uv,out float2 shifted) {
    float2 v=Twist(uv);
    for(int i=0;i<3;i++){v+=float2(i,1);}
    v.x=abs(v.y);
    shifted=v;
    return dot(v,v);
}
""")
    assert len([n for n in graph.decls() if n.type_name == "FunctionOutput"]) == 2
    assert any(n.type_name == "Abs" for n in graph.decls())


def test_runtime_if_merges_assigned_locals_and_preserves_exact_comparison():
    graph = compile("float Main(float x){float y; if(x>0.25){y=sin(x);}else{y=cos(x);}return y;}")
    assert len([n for n in graph.decls() if n.type_name == "If"]) == 2
    assert all(n.keyed()["EqualsThreshold"] == "0" for n in graph.decls() if n.type_name == "If")
    assert all(float(n.keyed()["Period"]) > 6.28 for n in graph.decls() if n.type_name in ("Sine", "Cosine"))


def test_texture_sampling_preserves_alpha_and_explicit_lod():
    graph = compile("float4 Main(Texture2D T,SamplerState TSampler,float2 uv){return T.SampleLevel(TSampler,uv,2);}")
    sample = next(n for n in graph.decls() if n.type_name == "TextureSample")
    assert sample.keyed()["MipValueMode"] == "TMVM_MipLevel"
    assert sample.keyed()["AutomaticViewMipBias"] == "false"
    assert any(link.src == sample.id and link.src_pin == "RGBA" for link in graph.links())


def test_signed_remainder_and_integer_literal_selection():
    graph = compile("float Main(){return float(-5 % 2);}")
    assert float(next(n for n in graph.decls() if n.type_name == "Constant").keyed()["R"]) == -1
    assert any(n.type_name == "If" for n in compile("float Main(float x){return x>0?1:0;}").decls())


def test_unused_texture_keeps_required_preview_and_boolean_branches_have_sources():
    graph = compile("float Main(Texture2D T){return 1;}")
    assert any(node.type_name == "TextureObject" for node in graph.decls())
    graph = compile("float Main(float x){bool b;if(x>0){b=true;}else{b=false;}return float(b);}")
    assert all(link.src for link in graph.links())


def test_zero_power_preserves_vector_width():
    compile("float Main(float2 x){return dot(pow(x,0),float2(1,2));}")


@pytest.mark.parametrize("literal", ["2147483648.0f", "2147483647.0f", "1e30f"])
def test_integer_cast_checks_range_after_float32_rounding(literal):
    with pytest.raises(CompileError) as raised:
        compile(f"float Main(){{const int n=int({literal});return float(n);}}")
    assert raised.value.code == "integer_overflow"


def test_valid_integer_cast_boundaries_and_float32_rounding():
    for literal, expected in [("2147483520.0f", 2147483520), ("0.999999999f", 1)]:
        graph = compile(f"float Main(){{return float(int({literal}));}}")
        output = next(node for node in graph.decls() if node.type_name == "FunctionOutput")
        source = next(link.src for link in graph.links() if link.dst == output.id)
        assert float(graph.decl_map()[source].keyed()["R"]) == expected


@pytest.mark.parametrize("source,code", [
    ("float Main(float x){return mystery(x);}", "unsupported_intrinsic"),
    ("float Main(float x){for(int i=0;i<x;i++){x+=1;}return x;}", "dynamic_loop"),
    ("float Main(float x){return Main(x);}", "recursive_function"),
    ("float Main(float x){float2 y=float2(1,2);return y.z;}", "invalid_swizzle"),
    ("float Main(float x){if(x>0){return 1;}return 0;}", "partial_return"),
    ("float Main(float x){const float y=1;y=2;return y;}", "const_assignment"),
    ("float Main(float x){int k=2;if(x>0){k=3;}else{k=4;}return float(k/2);}", "unsupported_runtime_type"),
    ("float Main(float x){return float((x>0?3:4)/2);}", "unsupported_runtime_type"),
    ("void Main(float x,out float y){y=2.0;if(x>0){return 123.0;}else{return;}}", "return_type"),
    ("float Main(float x){return x;} #include <x>", "unsupported_token"),
    ("float4 Main(Texture2D T,SamplerState TSampler,float2 uv){return uv.x>0?T.Sample(TSampler,uv):float4(0,0,0,0);}", "derivative_branch"),
    ("float4 Main(Texture2D T,SamplerState TSampler,float2 uv){return uv.x>0?T.SampleLevel(TSampler,T.Sample(TSampler,uv).xy,0):float4(0,0,0,0);}", "derivative_branch"),
])
def test_unsupported_or_invalid_programs_report_source_location(source, code):
    with pytest.raises(CompileError) as raised:
        compile(source)
    assert raised.value.code == code
    assert raised.value.line >= 1 and raised.value.column >= 1
