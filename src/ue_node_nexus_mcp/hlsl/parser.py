"""Recursive descent statements and precedence expressions for graph HLSL."""

from .syntax import CompileError, Expr, Function, Statement, TYPES, tokenize

PRECEDENCE = {"||": 1, "&&": 2, "==": 3, "!=": 3, "<": 4, ">": 4, "<=": 4, ">=": 4,
              "+": 5, "-": 5, "*": 6, "/": 6, "%": 6}


class Parser:
    def __init__(self, source):
        self.tokens, self.index = tokenize(source), 0

    @property
    def current(self):
        return self.tokens[self.index]

    def take(self, expected=None):
        token = self.current
        if expected is not None and token.text != expected:
            raise CompileError("expected_token", f"expected {expected!r}, found {token.text!r}", token)
        self.index += 1
        return token

    def accept(self, text):
        if self.current.text == text:
            self.take()
            return True
        return False

    def name(self):
        token = self.take()
        if not token.text.isidentifier() or token.text in TYPES:
            raise CompileError("expected_name", "expected a variable or function name", token)
        return token.text

    def type(self):
        token = self.take()
        if token.text not in TYPES:
            raise CompileError("unsupported_type", f"unsupported type {token.text!r}", token)
        if token.text == "Texture2D" and self.accept("<"):
            self.take("float4")
            self.take(">")
        return "float" if token.text == "float1" else token.text

    def parse(self):
        functions = {}
        while self.current.text != "<eof>":
            token = self.current
            result, name = self.type(), self.name()
            if name in functions:
                raise CompileError("duplicate_function", "function overloads and duplicate names are not supported", token)
            self.take("(")
            parameters = []
            while self.current.text != ")":
                mode = self.take().text if self.current.text in ("in", "out", "inout") else "in"
                typ, parameter = self.type(), self.name()
                if typ == "void" or any(p[1] == parameter for p in parameters):
                    raise CompileError("invalid_parameter", "parameters require unique names and a value type", token)
                parameters.append((typ, parameter, mode))
                if not self.accept(","):
                    break
            self.take(")")
            functions[name] = Function(name, result, parameters, self.block(), token)
        return functions

    def block(self):
        self.take("{")
        statements = []
        while self.current.text != "}":
            if self.current.text == "<eof>":
                raise CompileError("unterminated_block", "expected closing brace", self.current)
            statements.append(self.statement())
        self.take("}")
        return statements

    def statement(self):
        token = self.current
        if self.accept("return"):
            value = None if self.current.text == ";" else self.expression()
            self.take(";")
            return Statement("return", token, (value,))
        if self.accept("if"):
            self.take("(")
            condition = self.expression()
            self.take(")")
            yes = self.block() if self.current.text == "{" else [self.statement()]
            no = (self.block() if self.current.text == "{" else [self.statement()]) if self.accept("else") else []
            return Statement("if", token, (condition, yes, no))
        if self.accept("for"):
            self.take("(")
            initial = self.simple()
            self.take(";")
            condition = self.expression()
            self.take(";")
            step = self.simple()
            self.take(")")
            return Statement("for", token, (initial, condition, step, self.block()))
        if self.current.text == "{":
            return Statement("block", token, (self.block(),))
        statement = self.simple()
        self.take(";")
        return statement

    def simple(self):
        token = self.current
        constant = self.accept("const")
        if self.current.text in TYPES:
            typ, name = self.type(), self.name()
            value = self.expression() if self.accept("=") else None
            return Statement("declare", token, (typ, name, value, constant))
        if constant:
            raise CompileError("expected_type", "const requires a supported type", token)
        target = self.expression()
        operator = self.take()
        if operator.text in ("++", "--"):
            return Statement("assign", token, (target, "+=" if operator.text == "++" else "-=", Expr("literal", operator, ["1"])))
        if operator.text not in ("=", "+=", "-=", "*=", "/="):
            raise CompileError("unsupported_statement", "expected an assignment", operator)
        return Statement("assign", token, (target, operator.text, self.expression()))

    def expression(self, minimum=0):
        token = self.take()
        if token.text in ("+", "-", "!"):
            left = Expr("unary", token, [self.expression(7)])
        elif token.text == "(":
            if self.current.text in TYPES and self.tokens[self.index + 1].text == ")":
                typ = self.type()
                self.take(")")
                left = Expr("call", token, [typ, self.expression(7)])
            else:
                left = self.expression()
                self.take(")")
        elif token.text[0].isdigit() or token.text[0] == "." or token.text in ("true", "false"):
            left = Expr("literal", token, [token.text])
        elif token.text.isidentifier():
            left = Expr("name", token, [token.text])
        else:
            raise CompileError("expected_expression", f"expected an expression, found {token.text!r}", token)
        while True:
            if self.accept("."):
                member = self.take()
                left = Expr("member", member, [left, member.text])
            elif self.accept("("):
                args = []
                while self.current.text != ")":
                    args.append(self.expression())
                    if not self.accept(","):
                        break
                self.take(")")
                left = Expr("invoke", token, [left, *args])
            elif self.current.text in PRECEDENCE and PRECEDENCE[self.current.text] >= minimum:
                operator = self.take()
                left = Expr("binary", operator, [left, self.expression(PRECEDENCE[operator.text] + 1)])
            elif minimum == 0 and self.accept("?"):
                yes = self.expression()
                self.take(":")
                left = Expr("select", token, [left, yes, self.expression()])
            else:
                return left
