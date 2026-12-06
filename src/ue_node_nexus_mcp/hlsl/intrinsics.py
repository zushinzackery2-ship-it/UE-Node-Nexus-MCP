"""Explicit mappings for pure HLSL math and texture sampling."""

from dataclasses import replace
import math

from .graph import Value
from .operators import binary
from .syntax import CompileError

UNARY = {"abs": "Abs", "floor": "Floor", "ceil": "Ceil", "frac": "Frac", "sqrt": "SquareRoot",
         "saturate": "Saturate", "sign": "Sign", "trunc": "Truncate",
         "sin": "Sine", "cos": "Cosine", "tan": "Tangent", "asin": "Arcsine", "acos": "Arccosine",
         "atan": "Arctangent", "exp2": "Exponential2", "log2": "Logarithm2"}


def arity(name, values, count, token):
    if len(values) != count:
        raise CompileError("argument_count", f"{name} requires {count} arguments", token)


def call(graph, name, values, key, token):
    if name.startswith("float") and name in ("float", "float1", "float2", "float3", "float4"):
        width = int(name[-1]) if name[-1].isdigit() else 1
        if not values:
            raise CompileError("argument_count", "constructor requires components", token)
        values = [replace(v, kind="float") if v.kind == "int" and v.node else graph.numeric(v, key + f"/cast{i}", token)
                  for i, v in enumerate(values)]
        if len(values) == 1 and values[0].width == width:
            return values[0]
        components = []
        for index, value in enumerate(values):
            components.extend(graph.component(value, c, key + f"/part{index}_{c}", token) for c in range(value.width))
        if len(components) == 1:
            components *= width
        if len(components) != width:
            raise CompileError("constructor_width", f"{name} requires {width} components", token)
        return graph.vector(components, key, token)
    if name in ("int", "bool"):
        arity(name, values, 1, token)
        if values[0].constant is None or values[0].width != 1:
            raise CompileError("runtime_cast_unsupported", "integer/bool casts require scalar constants", token)
        converted = (int if name == "int" else bool)(values[0].constant[0])
        if name == "int" and not -2147483648 <= converted <= 2147483647:
            raise CompileError("integer_overflow", "integer cast exceeds signed int32 range", token)
        return Value(name, constant=(converted,))
    values = [graph.numeric(v, key + f"/arg{i}", token) for i, v in enumerate(values)]
    if name in UNARY:
        arity(name, values, 1, token)
        props = {"Period": str(2 * math.pi)} if name in ("sin", "cos", "tan") else {}
        pin = "X" if name == "log2" else "Input"
        return graph.emit(key, UNARY[name], [(pin, values[0])], props, width=values[0].width, token=token)
    if name in ("min", "max", "fmod"):
        arity(name, values, 2, token)
        a, b = values
        if name == "fmod":
            return binary(graph, "%", a, b, key, token)
        if a.width != b.width and min(a.width, b.width) != 1:
            raise CompileError("vector_width_mismatch", "intrinsic operands must have compatible widths", token)
        return graph.emit(key, {"min": "Min", "max": "Max", "fmod": "Fmod"}[name], [("A", a), ("B", b)],
                          width=max(a.width, b.width), token=token)
    if name == "round":
        arity(name, values, 1, token)
        from .operators import select

        results = []
        for index in range(values[0].width):
            part = key + f"/component{index}"
            x = graph.component(values[0], index, part + "/x", token)
            lower = call(graph, "floor", [x], part + "/floor", token)
            fraction = binary(graph, "-", x, lower, part + "/fraction", token)
            half, two = graph.literal(part + "/half", (0.5,), token=token), graph.literal(part + "/two", (2,), token=token)
            odd = binary(graph, "!=", binary(graph, "%", lower, two, part + "/odd", token),
                         graph.literal(part + "/zero", (0,), token=token), part + "/is_odd", token)
            greater = binary(graph, ">", fraction, half, part + "/greater", token)
            tie = binary(graph, "==", fraction, half, part + "/tie", token)
            up = binary(graph, "||", greater, binary(graph, "&&", tie, odd, part + "/tie_odd", token), part + "/up", token)
            one, zero = graph.literal(part + "/one", (1,), token=token), graph.literal(part + "/down", (0,), token=token)
            delta = select(graph, up, one, zero, part + "/delta", token)
            results.append(binary(graph, "+", lower, delta, part + "/result", token))
        return graph.vector(results, key, token)
    if name in ("dot", "cross", "distance"):
        arity(name, values, 2, token)
        a, b = values
        if a.width != b.width or name == "cross" and a.width != 3:
            raise CompileError("vector_width_mismatch", f"{name} requires equal vector widths" + (" of 3" if name == "cross" else ""), token)
        if name == "distance":
            difference = binary(graph, "-", a, b, key + "/difference", token)
            return call(graph, "length", [difference], key, token)
        return graph.emit(key, "DotProduct" if name == "dot" else "CrossProduct", [("A", a), ("B", b)],
                          width=1 if name == "dot" else 3, token=token)
    if name in ("length", "normalize", "rsqrt"):
        arity(name, values, 1, token)
        x = values[0]
        if name == "rsqrt":
            one = graph.literal(key + "/one", (1,), token=token)
            return binary(graph, "/", one, call(graph, "sqrt", [x], key + "/sqrt", token), key, token)
        squared = call(graph, "dot", [x, x], key + "/squared", token)
        length = call(graph, "sqrt", [squared], key + "/length", token)
        return length if name == "length" else binary(graph, "/", x, length, key, token)
    if name in ("lerp", "clamp", "smoothstep", "mad"):
        arity(name, values, 3, token)
        a, b, c = values
        width = max(v.width for v in values)
        if any(v.width not in (1, width) for v in values):
            raise CompileError("vector_width_mismatch", "intrinsic operands must have compatible widths", token)
        if name == "mad":
            return binary(graph, "+", binary(graph, "*", a, b, key + "/multiply", token), c, key, token)
        if name == "clamp":
            return call(graph, "min", [call(graph, "max", [a, b], key + "/max", token), c], key, token)
        if name == "lerp":
            return graph.emit(key, "LinearInterpolate", [("A", a), ("B", b), ("Alpha", c)], width=width, token=token)
        t = call(graph, "saturate", [binary(graph, "/", binary(graph, "-", c, a, key + "/offset", token),
                 binary(graph, "-", b, a, key + "/range", token), key + "/divide", token)], key + "/t", token)
        two, three = graph.literal(key + "/two", (2,), token=token), graph.literal(key + "/three", (3,), token=token)
        return binary(graph, "*", binary(graph, "*", t, t, key + "/square", token),
                      binary(graph, "-", three, binary(graph, "*", two, t, key + "/twice", token), key + "/tail", token), key, token)
    if name in ("exp", "log", "log10"):
        arity(name, values, 1, token)
        factor = math.log2(math.e) if name == "exp" else math.log(2) if name == "log" else math.log10(2)
        constant = graph.literal(key + "/factor", (factor,), token=token)
        if name == "exp":
            return call(graph, "exp2", [binary(graph, "*", values[0], constant, key + "/scaled", token)], key, token)
        return binary(graph, "*", call(graph, "log2", values, key + "/log2", token), constant, key, token)
    if name == "pow":
        arity(name, values, 2, token)
        a, b = values
        if b.constant and b.width == 1 and float(b.constant[0]).is_integer() and 0 <= b.constant[0] <= 32:
            result = graph.literal(key + "/one", (1,) * a.width, token=token)
            for i in range(int(b.constant[0])):
                result = binary(graph, "*", result, a, key + f"/power{i}", token)
            return result
        # HLSL pow's defined real domain is a positive base. Avoid UE's Power
        # node, which clamps the base and coerces exponents to scalar.
        return call(graph, "exp2", [binary(graph, "*", call(graph, "log2", [a], key + "/log", token), b, key + "/exponent", token)], key, token)
    if name == "step":
        arity(name, values, 2, token)
        result = binary(graph, ">=", values[1], values[0], key, token)
        return replace(result, kind="float")
    if name == "atan2":
        arity(name, values, 2, token)
        return graph.emit(key, "Arctangent2", [("Y", values[0]), ("X", values[1])], width=max(v.width for v in values), token=token)
    raise CompileError("unsupported_intrinsic", f"unsupported intrinsic {name!r}", token)


def sample(graph, texture, method, values, key, token):
    count = {"Sample": 2, "SampleLevel": 3, "SampleGrad": 4}.get(method)
    if texture.kind != "Texture2D" or count is None:
        raise CompileError("unsupported_resource_method", "Texture2D supports Sample, SampleLevel and SampleGrad", token)
    arity(method, values, count, token)
    if values[0].kind != "SamplerState" or values[0].resource != texture.resource + "Sampler":
        raise CompileError("sampler_contract", "sampler must be named <texture parameter>Sampler and uses the texture asset's sampler settings", token)
    if values[1].width != 2 or values[1].kind != "float":
        raise CompileError("texture_coordinates", "Texture2D coordinates must be float2", token)
    inputs = [("TextureObject", texture), ("Coordinates", values[1])]
    props = dict(AutomaticViewMipBias="false", SamplerType="SAMPLERTYPE_Color")
    if method == "SampleLevel":
        if values[2].width != 1:
            raise CompileError("texture_lod", "LOD must be scalar", token)
        props["MipValueMode"] = "TMVM_MipLevel"
        inputs.append(("MipLevel", graph.numeric(values[2], key + "/lod", token)))
    if method == "SampleGrad":
        if any(v.width != 2 for v in values[2:]):
            raise CompileError("texture_gradients", "texture gradients must be float2", token)
        props["MipValueMode"] = "TMVM_Derivative"
        inputs.extend(zip(("DDX(UVs)", "DDY(UVs)"), values[2:]))
    value = graph.emit(key, "TextureSample", inputs, props, width=4, pin="RGBA", token=token)
    return replace(value, implicit_sample=value.implicit_sample or method == "Sample")
