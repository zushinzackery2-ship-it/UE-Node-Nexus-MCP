# HLSL to editable material function nodes

Use `ue_sync(action="hlsl")` inside a checked-out workspace. The compiler emits
real MaterialExpression nodes in a MaterialFunction. It never inserts a Custom
HLSL node to cover an unsupported construct. The resulting function is the node
block: connect it to other materials through MaterialFunctionCall.

## Generate, inspect and publish

```python
ue_sync(
    action="hlsl",
    paths=["/Game/Materials/MF_Rim"],
    options={
        "workspace_id": workspace_id,
        "entry": "Rim",
        "source_text": """
float Rim(float3 N, float3 V, out float Facing)
{
    Facing = saturate(dot(normalize(N), normalize(V)));
    return pow(1.0 - Facing, 5.0);
}
""",
        "dry_run": True,
    },
)
```

The response includes canonical `.nexus` text, typed public inputs/outputs,
source locations, the schema key and semantic hash. Conversion passes through
the same Nexus capture, normalization and validation used by commit/push.
Use this returned text and interface when making subsequent connections.

Run the same request with `dry_run=False` to project the generated file into the
workspace. Then `commit` and `push` through the normal workflow. Push performs
native compile, save and semantic readback. A preview validates source and the
cached engine schema; successful publication establishes the UE result.

The return value becomes output `Result`; `out` and `inout` parameters produce
named outputs. All ordinary input parameters remain required on a consumer.
The function owns preview values for standalone compilation.

## Supported source

- One selected entry and input-only helper functions in the same source.
- Float scalars and float2/3/4, vector construction, xyzw/rgba swizzles including
  reorder/repeat, local assignment, compound assignment and unique swizzle writes.
- Arithmetic, comparisons, boolean composition, conditional expressions,
  two-sided runtime if, blocks and compile-time integer for loops.
- Entry `out`/`inout`, multiple outputs and source-positioned errors.
- abs, floor, ceil, frac, sqrt, rsqrt, saturate, sign, trunc, round,
  sin/cos/tan, asin/acos/atan/atan2, exp/exp2, log/log2/log10,
  min/max, fmod, dot/cross, length/distance/normalize, lerp/clamp/smoothstep,
  step, mad and pow.
- Texture2D<float4> parameters with Sample, SampleLevel and SampleGrad.

Helper calls expand inside the function block. Names distinguish stable
expression identities; public names also obey Unreal's case-insensitive rules.
Loops expand up to 256 iterations; a graph contains at most 4096 expressions.

Runtime integer and unsigned arithmetic, arrays, matrices, structs, includes,
macros, recursion, UAV/atomic/wave operations and arbitrary engine HLSL helpers
are outside this backend. They produce a source diagnostic before any file is
changed. Runtime branches must return in both arms or neither. Implicit-LOD
sampling inside a runtime selection is rejected because eager graph evaluation
cannot promise the same derivatives; use explicit LOD or gradients.

## Numerical and texture contract

Calculations use float32 material semantics on finite, normal inputs with
finite normal intermediate results. Undefined HLSL domains, zero divisors,
NaN/Inf, overflow and denormal behavior are not cross-backend equivalence claims.
Float constants round to binary32 before casts. Constant integers stay int32.
Running integer arithmetic is rejected rather than silently becoming float math.

Trigonometric inputs use radians. Round uses nearest-even at ties. Small-divisor
divide/fmod use a common power-of-two scale to avoid Unreal's uniform-expression
epsilon clamp while keeping mantissas. Positive-base pow uses log2/exp2;
small nonnegative constant integer exponents use multiplication. Differences
within normal GPU floating-point precision remain possible; bit-identical shader
assembly or every intrinsic's last bit is not promised.

A Texture2D named `T` pairs with a SamplerState named `TSampler`. The sampler
uses the bound texture asset's filter/address settings. Bind color or linear
data textures; normal-map compression, virtual textures and external sampler
states are outside this sampling contract. UE texture color-space decoding still
applies. Sampling preserves RGBA and disables automatic view mip bias. The white
preview texture is used only for standalone function preview.

## Updating and manual edits

Regenerate the same asset with edited source. Existing node and interface IDs
are retained where their expression roles remain the same. User layout is
preserved for retained nodes. The HLSL record and current graph must agree before
regeneration; hand-edited values, wiring, node kinds or interfaces are reported
as `hlsl_manual_edit_conflict`. Pull remote changes first to inspect them.

Publication also compares the live UE graph to the generation base. Conflicting
remote logic returns `hlsl_remote_edit_conflict`, including changes a generic
three-way merge could otherwise combine. Reconcile intentionally; regeneration
does not silently absorb a different computation.

Immutable recipes remain in project history so another workspace or a restored
revision can recognize the generated graph. File projection uses the existing
journal and `recover` command. The generated file remains freely editable as a
normal Nexus graph; later source regeneration requires restoring a matching
recipe or incorporating those edits into source.

This backend creates MaterialFunction assets. Niagara system/module-stack
editing remains available through its own guide; HLSL graph generation does not
advertise Niagara graph support.
