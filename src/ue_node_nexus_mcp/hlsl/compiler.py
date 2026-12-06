"""Typed expression evaluation and public material-function interfaces."""

from dataclasses import replace
import math

from .graph import Graph, Value, type_of
from .intrinsics import call, sample
from .operators import binary, select
from .parser import Parser
from .syntax import CompileError


class Compiler:
    def __init__(self, functions, graph):
        self.functions, self.graph = functions, graph
        self.stack, self.versions = [], {}

    def coerce(self, value, typ, key, token):
        kind, width = type_of(typ)
        if value.kind == kind and value.width == width:
            return value
        if kind == "float" and (value.width == 1 or value.width == width):
            return call(self.graph, typ, [value], key, token)
        raise CompileError("assignment_type", f"cannot assign {value.kind}{value.width} to {typ}", token)

    def expression(self, expr, env, key):
        graph, token = self.graph, expr.token
        if len(graph.nodes) > 4096:
            raise CompileError("graph_too_large", "expanded function exceeds 4096 material expressions", token)
        if expr.op == "literal":
            text = expr.args[0]
            if text.endswith(("u", "U")):
                raise CompileError("unsigned_literal_unsupported", "unsigned integer arithmetic is not part of the material-function subset", token)
            if text in ("true", "false"):
                return Value("bool", constant=(text == "true",))
            value = float(text.rstrip("fFuU"))
            if not math.isfinite(value):
                raise CompileError("nonfinite_literal", "numeric literal must be finite", token)
            kind = "float" if any(c in text.lower() for c in ".ef") else "int"
            if kind == "int" and value > 2147483647:
                raise CompileError("integer_overflow", "integer literal exceeds signed int32 range", token)
            return graph.literal(key, (value if kind == "float" else int(value),), kind, token)
        if expr.op == "name":
            name = expr.args[0]
            if name not in env or env[name][0] is None:
                raise CompileError("uninitialized_name", f"{name!r} is not declared or assigned", token)
            return env[name][0]
        if expr.op == "member":
            base = self.expression(expr.args[0], env, key + "/base")
            name = expr.args[1]
            alphabet = "xyzw" if all(c in "xyzw" for c in name) else "rgba"
            if not 1 <= len(name) <= 4 or any(c not in alphabet or alphabet.index(c) >= base.width for c in name):
                raise CompileError("invalid_swizzle", f"invalid {base.width}-component swizzle {name!r}", token)
            values = [graph.component(base, alphabet.index(c), key + f"/component{i}", token) for i, c in enumerate(name)]
            return graph.vector(values, key, token)
        if expr.op == "unary":
            value = self.expression(expr.args[0], env, key + "/operand")
            if token.text == "+":
                return value
            if token.text == "!":
                if value.kind != "bool":
                    raise CompileError("boolean_required", "logical negation requires bool", token)
                if value.constant is not None:
                    return Value("bool", constant=(not value.constant[0],))
                return replace(binary(graph, "-", Value("int", constant=(1,)), value, key, token), kind="bool")
            return binary(graph, "-", Value("int", constant=(0,)), value, key, token)
        if expr.op == "binary":
            a = self.expression(expr.args[0], env, key + "/left")
            b = self.expression(expr.args[1], env, key + "/right")
            return binary(graph, token.text, a, b, key, token)
        if expr.op == "select":
            condition = self.expression(expr.args[0], env, key + "/condition")
            if condition.constant is not None:
                return self.expression(expr.args[1 if condition.constant[0] else 2], env, key + "/selected")
            yes = self.expression(expr.args[1], env, key + "/yes")
            no = self.expression(expr.args[2], env, key + "/no")
            return select(graph, condition, yes, no, key, token)
        if expr.op == "call":
            return call(graph, expr.args[0], [self.expression(expr.args[1], env, key + "/value")], key, token)
        callee, *arguments = expr.args
        values = [self.expression(arg, env, key + f"/arg{i}") for i, arg in enumerate(arguments)]
        if callee.op == "member":
            texture = self.expression(callee.args[0], env, key + "/texture")
            return sample(graph, texture, callee.args[1], values, key, token)
        if callee.op != "name":
            raise CompileError("unsupported_call", "call target must be a function or texture method", token)
        name = callee.args[0]
        if name in self.functions:
            function = self.functions[name]
            if any(mode != "in" for _, _, mode in function.parameters) or function.result == "void":
                raise CompileError("helper_signature", "helper expressions require input-only parameters and a return value", token)
            result, _ = self.function(function, values, key + "/" + name)
            return result
        return call(graph, name, values, key, token)

    def function(self, function, values, key):
        if function.name in self.stack:
            raise CompileError("recursive_function", "recursive functions cannot be expanded into a material graph", function.token)
        if len(values) != len(function.parameters):
            raise CompileError("argument_count", f"{function.name} requires {len(function.parameters)} arguments", function.token)
        env = {}
        for (typ, name, mode), value in zip(function.parameters, values):
            env[name] = (None if mode == "out" else self.coerce(value, typ, key + "/param/" + name, function.token), typ, False)
        self.stack.append(function.name)
        from .statements import execute

        returned, result = execute(self, function.body, env, key)
        self.stack.pop()
        if function.result != "void" and (not returned or result is None):
            raise CompileError("missing_return", f"{function.name} must return a value on every path", function.token)
        if function.result == "void" and result is not None:
            raise CompileError("return_type", "void function cannot return a value", function.token)
        if result is not None:
            result = self.coerce(result, function.result, key + "/return_cast", function.token)
        outputs = {}
        for typ, name, mode in function.parameters:
            if mode != "in":
                if env[name][0] is None:
                    raise CompileError("unassigned_output", f"output {name} was not assigned", function.token)
                outputs[name] = env[name][0]
        return result, outputs


def compile_source(source, entry, asset, schema=""):
    functions = Parser(source).parse()
    if entry not in functions:
        raise CompileError("entry_not_found", f"entry function {entry!r} was not found", Parser(source).current)
    function, graph = functions[entry], Graph(asset, schema)
    if function.result not in ("void", "float", "float2", "float3", "float4"):
        raise CompileError("interface_type", "material function outputs support float through float4", function.token)
    inputs, parameters = [], []
    names = [name.casefold() for typ, name, mode in function.parameters if mode != "out" and typ != "SamplerState"]
    if len(names) != len(set(names)):
        raise CompileError("interface_name_collision", "Unreal function input names are case-insensitive", function.token)
    for index, (typ, name, mode) in enumerate(function.parameters):
        kind, width = type_of(typ)
        if kind not in ("float", "Texture2D", "SamplerState") or mode != "in" and kind != "float":
            raise CompileError("interface_type", "function inputs support float vectors and Texture2D; outputs require float vectors", function.token)
        if mode == "out":
            parameters.append(None)
            continue
        if kind == "SamplerState":
            if not any(t == "Texture2D" and name == n + "Sampler" for t, n, _ in function.parameters):
                raise CompileError("sampler_contract", "samplers must pair with a Texture2D parameter named without the Sampler suffix", function.token)
            parameters.append(Value(kind, resource=name))
            continue
        input_type = "FunctionInput_Texture2D" if kind == "Texture2D" else {1: "FunctionInput_Scalar", 2: "FunctionInput_Vector2", 3: "FunctionInput_Vector3", 4: "FunctionInput_Vector4"}[width]
        props = dict(InputName=name, InputType=input_type, SortPriority=str(index), bUsePreviewValueAsDefault="false")
        value = graph.emit("input/" + name, "FunctionInput", props=props, width=width, kind=kind, token=function.token)
        if kind == "Texture2D":
            preview = graph.emit("preview/" + name, "TextureObject",
                props={"Texture": "/Engine/EngineResources/WhiteSquareTexture.WhiteSquareTexture"}, kind=kind, token=function.token)
            from ..transcode.text.model import Link

            graph.section.entries.append(Link(preview.node, None, value.node, "Preview"))
        parameters.append(replace(value, resource=name))
        inputs.append(dict(name=name, type=typ, mode=mode))
    compiler = Compiler(functions, graph)
    result, outputs = compiler.function(function, parameters, entry)
    if result is not None:
        if any(name.casefold() == "result" for name in outputs):
            raise CompileError("duplicate_output", "out parameter Result conflicts with the return-value output", function.token)
        outputs = dict(Result=result, **outputs)
    if len({name.casefold() for name in outputs}) != len(outputs):
        raise CompileError("interface_name_collision", "Unreal function output names are case-insensitive", function.token)
    if not outputs:
        raise CompileError("missing_output", "entry must return a value or assign an out parameter", function.token)
    for index, (name, value) in enumerate(outputs.items()):
        graph.emit("output/" + name, "FunctionOutput", [("A", value)], {"OutputName": name, "SortPriority": str(index)}, token=function.token)
    return graph.finish(), dict(entry=entry, inputs=inputs, outputs=[dict(name=name, type="float" + (str(v.width) if v.width > 1 else "")) for name, v in outputs.items()],
                                nodes=len(graph.section.decls()), source_map=graph.source_map)
