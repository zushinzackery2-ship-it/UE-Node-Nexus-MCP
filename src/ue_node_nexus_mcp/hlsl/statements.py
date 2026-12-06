"""SSA-style local assignments, constant loops and explicit branch merging."""

from .operators import binary, select
from .syntax import CompileError


def assign(compiler, statement, env, key):
    target, operator, expr = statement.data
    token = statement.token
    if target.op not in ("name", "member") or target.op == "member" and target.args[0].op != "name":
        raise CompileError("assignment_target", "assign to a local variable or its swizzle", token)
    name = target.args[0] if target.op == "name" else target.args[0].args[0]
    if name not in env:
        raise CompileError("unknown_variable", f"{name!r} was not declared", token)
    old, typ, constant = env[name]
    if constant:
        raise CompileError("const_assignment", f"{name!r} is const", token)
    value = compiler.expression(expr, env, key)
    if operator != "=":
        previous = compiler.expression(target, env, key + "/previous")
        value = binary(compiler.graph, operator[0], previous, value, key + "/compound", token)
    if target.op == "member":
        swizzle = target.args[1]
        alphabet = "xyzw" if all(c in "xyzw" for c in swizzle) else "rgba"
        if old is None or len(set(swizzle)) != len(swizzle) or any(c not in alphabet or alphabet.index(c) >= old.width for c in swizzle):
            raise CompileError("assignment_swizzle", "swizzle assignment requires unique valid components of an initialized vector", token)
        value = compiler.coerce(value, "float" + (str(len(swizzle)) if len(swizzle) > 1 else ""), key + "/cast", token)
        parts = []
        for i in range(old.width):
            source, index = (value, swizzle.index(alphabet[i])) if alphabet[i] in swizzle else (old, i)
            parts.append(compiler.graph.component(source, index, key + f"/write{i}", token))
        value = compiler.graph.vector(parts, key + "/vector", token)
    env[name] = (compiler.coerce(value, typ, key + "/assign", token), typ, constant)


def execute(compiler, statements, env, prefix):
    for index, statement in enumerate(statements):
        token, kind = statement.token, statement.kind
        key = prefix + "/"
        if kind in ("declare", "assign"):
            name = statement.data[1] if kind == "declare" else statement.data[0].token.text
            version_key = prefix + "/" + name
            version = compiler.versions.get(version_key, 0)
            compiler.versions[version_key] = version + 1
            key += name + (f"_{version}" if version else "")
        else:
            key += kind + str(index)
        if kind == "declare":
            typ, name, expr, constant = statement.data
            if name in env:
                raise CompileError("duplicate_variable", f"{name!r} is already declared; shadowing is not supported", token)
            value = compiler.expression(expr, env, key) if expr else None
            if constant and value is None:
                raise CompileError("const_initializer", "const requires an initializer", token)
            env[name] = (compiler.coerce(value, typ, key + "/init", token) if value else None, typ, constant)
        elif kind == "assign":
            assign(compiler, statement, env, key)
        elif kind == "return":
            function = compiler.functions[compiler.stack[-1]]
            if (function.result == "void") != (statement.data[0] is None):
                raise CompileError("return_type", "return value must match the function's declared return type", token)
            return True, compiler.expression(statement.data[0], env, prefix + "/return") if statement.data[0] else None
        elif kind == "block":
            child = dict(env)
            returned, value = execute(compiler, statement.data[0], child, key)
            env.update((name, child[name]) for name in env)
            if returned:
                return True, value
        elif kind == "if":
            condition, yes, no = statement.data
            condition = compiler.expression(condition, env, key + "/condition")
            if condition.kind != "bool" or condition.width != 1:
                raise CompileError("scalar_boolean_required", "if requires scalar bool", token)
            if condition.constant is not None:
                child = dict(env)
                returned, value = execute(compiler, yes if condition.constant[0] else no, child, key + "/constant")
                env.update((name, child[name]) for name in env)
                if returned:
                    return True, value
                continue
            left, right = dict(env), dict(env)
            lr, lv = execute(compiler, yes, left, key + "/yes")
            rr, rv = execute(compiler, no, right, key + "/no")
            if lr != rr:
                raise CompileError("partial_return", "runtime if must return in both branches or neither", token)
            for name, (old, typ, constant) in list(env.items()):
                a, b = left[name][0], right[name][0]
                if a == b:
                    env[name] = left[name]
                    continue
                if a is None or b is None:
                    raise CompileError("uninitialized_branch", f"{name} must be assigned on both branches", token)
                merged = select(compiler.graph, condition, a, b, key + "/merge/" + name, token)
                env[name] = (compiler.coerce(merged, typ, key + "/merge_cast/" + name, token), typ, constant)
            if lr:
                if lv is None or rv is None:
                    return True, None
                return True, select(compiler.graph, condition, lv, rv, key + "/result", token)
        elif kind == "for":
            initial, condition, step, body = statement.data
            child = dict(env)
            execute(compiler, [initial], child, key + "/initial")
            for iteration in range(257):
                test = compiler.expression(condition, child, key + f"/test{iteration}")
                if test.kind != "bool" or test.constant is None:
                    raise CompileError("dynamic_loop", "for loop bounds must be compile-time integer expressions", token)
                if not test.constant[0]:
                    break
                if iteration == 256:
                    raise CompileError("loop_limit", "a loop may expand at most 256 iterations", token)
                loop = dict(child)
                returned, value = execute(compiler, body, loop, key + f"/iteration{iteration}")
                child.update((name, loop[name]) for name in child)
                if returned:
                    env.update((name, child[name]) for name in env)
                    return True, value
                execute(compiler, [step], child, key + f"/step{iteration}")
            env.update((name, child[name]) for name in env)
    return False, None
