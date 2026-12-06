"""Every emitted node and pin is validated against a supplied engine catalog."""

import os
from pathlib import Path
import pytest

from ue_node_nexus_mcp.hlsl.compiler import compile_source
from ue_node_nexus_mcp.transcode.schema.lock import SchemaLock
from ue_node_nexus_mcp.transcode.text.emitter import emit
from ue_node_nexus_mcp.transcode.collaboration.semantic.snapshot import capture
from ue_node_nexus_mcp.transcode.collaboration.semantic.validation import validate

SOURCES = [
    "float Main(float x){return abs(x)+floor(x)+ceil(x)+frac(x)+sqrt(abs(x))+saturate(x)+sign(x)+round(x)+trunc(x);}",
    "float Main(float x){return sin(x)+cos(x)+tan(x)+asin(x)+acos(x)+atan(x)+exp(x)+exp2(x)+log(x)+log2(x)+log10(x);}",
    "float Main(float x){return min(x,1)+max(x,0)+clamp(x,0,1)+lerp(x,1,0.5)+smoothstep(0,1,x)+step(0,x)+fmod(x,0.3)+atan2(x,1)+pow(abs(x),x);}",
    "float3 Main(float3 x,float3 y){return cross(x,y)+normalize(x)+length(x)+distance(x,y)+dot(x,y);}",
    "float4 Main(Texture2D T,SamplerState TSampler,float2 uv){return T.Sample(TSampler,uv)+T.SampleLevel(TSampler,uv,1)+T.SampleGrad(TSampler,uv,float2(1,0),float2(0,1));}",
]


@pytest.mark.parametrize("source", SOURCES)
def test_generated_contract_matches_actual_engine_schema(source):
    location = os.environ.get("NEXUS_HLSL_TEST_SCHEMA")
    if not location:
        pytest.skip("set NEXUS_HLSL_TEST_SCHEMA to an exported UE schema directory")
    directory = Path(location)
    schema = SchemaLock(directory, directory.name)
    assert schema.available
    document, _ = compile_source(source, "Main", "/Game/MF_Schema", schema.key)
    findings = validate(capture(emit(document), None, "hlsl", "material_function", schema), schema)
    assert not findings, findings
