"""HLSL scalar/vector operators mapped without implicit Unreal coercions."""

import operator
import math
from dataclasses import replace

from .graph import Value
from .syntax import CompileError

OPS = {"+": ("Add", operator.add), "-": ("Subtract", operator.sub), "*": ("Multiply", operator.mul),
       "/": ("Divide", operator.truediv), "%": ("Fmod", lambda a, b: a - int(a / b) * b),
       "<": (None, operator.lt), ">": (None, operator.gt), "<=": (None, operator.le), ">=": (None, operator.ge),
       "==": (None, operator.eq), "!=": (None, operator.ne), "&&": ("Multiply", lambda a, b: bool(a and b)),
       "||": ("Max", lambda a, b: bool(a or b))}


def binary(graph, op, a, b, key, token):
    if a.width != b.width and a.width != 1 and b.width != 1:
        raise CompileError("vector_width_mismatch", "operands require equal widths or a scalar", token)
    width = max(a.width, b.width)
    if a.kind == b.kind == "int" and (a.constant is None or b.constant is None):
        raise CompileError("unsupported_runtime_type", "runtime integer operators cannot be represented exactly by material float nodes; cast to float explicitly", token)
    if a.constant is not None and b.constant is not None and a.kind != "float" and b.kind != "float":
        try:
            result = OPS[op][1](a.constant[0], b.constant[0])
            if op == "/" and a.kind == b.kind == "int":
                result = int(result)
            if type(result) is int and not -2147483648 <= result <= 2147483647:
                raise CompileError("integer_overflow", "constant integer operation exceeds signed int32 range", token)
            return Value("bool" if op in ("<", ">", "<=", ">=", "==", "!=", "&&", "||") else "int", constant=(result,))
        except (ZeroDivisionError, OverflowError) as error:
            raise CompileError("invalid_constant", str(error), token) from error
    if op in ("&&", "||") and (a.kind != "bool" or b.kind != "bool"):
        raise CompileError("boolean_required", "logical operators require bool operands", token)
    a, b = graph.numeric(a, key + "/left", token), graph.numeric(b, key + "/right", token)
    if op in ("/", "%"):
        if b.constant is not None and any(v == 0 for v in b.constant):
            raise CompileError("zero_divisor", "constant zero divisor has no finite result", token)
        # UE's uniform evaluator clamps small divisors, while its shader path
        # does not. Multiplying both arguments by the same power of two moves
        # their exponents without losing mantissa bits, then restores fmod's scale.
        small = b.constant is None or any(abs(v) < 1e-5 for v in b.constant)
        if not small:
            return graph.emit(key, OPS[op][0], [("A", a), ("B", b)], width=width, token=token)
        if b.constant is not None:
            scales = tuple(math.ldexp(1.0, max(0, -math.floor(math.log2(abs(v))) - 2)) for v in b.constant)
            scale = graph.literal(key + "/scale", scales, token=token)
        else:
            absolute = graph.emit(key + "/abs", "Abs", [("Input", b)], width=b.width, token=token)
            logarithm = graph.emit(key + "/log", "Logarithm2", [("X", absolute)], width=b.width, token=token)
            floor = graph.emit(key + "/floor", "Floor", [("Input", logarithm)], width=b.width, token=token)
            minus_two = graph.literal(key + "/minus_two", (-2,), token=token)
            exponent = graph.emit(key + "/exponent", "Subtract", [("A", minus_two), ("B", floor)], width=b.width, token=token)
            zero = graph.literal(key + "/zero", (0,), token=token)
            bounded = graph.emit(key + "/nonnegative", "Max", [("A", exponent), ("B", zero)], width=b.width, token=token)
            scale = graph.emit(key + "/scale", "Exponential2", [("Input", bounded)], width=b.width, token=token)
        numerator = graph.emit(key + "/numerator", "Multiply", [("A", a), ("B", scale)], width=width, token=token)
        divisor = graph.emit(key + "/divisor", "Multiply", [("A", b), ("B", scale)], width=b.width, token=token)
        value = graph.emit(key if op == "/" else key + "/scaled", OPS[op][0], [("A", numerator), ("B", divisor)], width=width, token=token)
        return value if op == "/" else graph.emit(key, "Divide", [("A", value), ("B", scale)], width=width, token=token)
    if op in ("<", ">", "<=", ">=", "==", "!="):
        results = []
        one, zero = graph.literal(key + "/true", (1,), token=token), graph.literal(key + "/false", (0,), token=token)
        states = {"<": (0, 0, 1), ">": (1, 0, 0), "<=": (0, 1, 1), ">=": (1, 1, 0), "==": (0, 1, 0), "!=": (1, 0, 1)}[op]
        for index in range(width):
            av = graph.component(a, index, key + f"/a{index}", token)
            bv = graph.component(b, index, key + f"/b{index}", token)
            inputs = [("A", av), ("B", bv)] + [(name, one if enabled else zero) for name, enabled in
                        zip(("AGreaterThanB", "AEqualsB", "ALessThanB"), states)]
            results.append(graph.emit(key + f"/compare{index}", "If", inputs, {"EqualsThreshold": "0"}, token=token))
        return replace(graph.vector(results, key, token), kind="bool")
    return graph.emit(key, OPS[op][0], [("A", a), ("B", b)], width=width,
                      kind="bool" if op in ("&&", "||") else "float", token=token)


def select(graph, condition, yes, no, key, token):
    if condition.kind != "bool" or condition.width != 1:
        raise CompileError("scalar_boolean_required", "branch condition must be a scalar bool", token)
    if condition.constant is not None:
        return yes if condition.constant[0] else no
    result_kind = yes.kind if yes.kind == no.kind else "float"
    if yes.kind in ("int", "float") and no.kind in ("int", "float"):
        yes = graph.numeric(yes, key + "/yes", token)
        no = graph.numeric(no, key + "/no", token)
        width = max(yes.width, no.width)
        if min(yes.width, no.width) == 1 and width > 1:
            if yes.width == 1:
                yes = graph.vector([yes] * width, key + "/yes_splat", token)
            if no.width == 1:
                no = graph.vector([no] * width, key + "/no_splat", token)
    if yes.implicit_sample or no.implicit_sample:
        raise CompileError("derivative_branch", "implicit-LOD texture sampling in a runtime branch cannot preserve derivative semantics; use SampleLevel", token)
    if yes.kind != no.kind or yes.width != no.width:
        raise CompileError("branch_type_mismatch", "both branch results must have the same type", token)
    kind = result_kind
    yes, no = graph.numeric(yes, key + "/yes_value", token), graph.numeric(no, key + "/no_value", token)
    zero = graph.literal(key + "/zero", (0,), token=token)
    condition = graph.numeric(condition, key + "/condition", token)
    return graph.emit(key, "If", [("A", condition), ("B", zero), ("AGreaterThanB", yes), ("AEqualsB", no), ("ALessThanB", no)],
                      {"EqualsThreshold": "0"}, width=yes.width, kind=kind, token=token)
