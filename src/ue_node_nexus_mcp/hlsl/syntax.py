"""Source positions and lexical tokens; unsupported syntax never disappears."""

from dataclasses import dataclass, field
import re


@dataclass(frozen=True)
class Token:
    text: str
    line: int
    column: int


class CompileError(ValueError):
    def __init__(self, code, message, token):
        super().__init__(message)
        self.code, self.line, self.column = code, token.line, token.column

    def diagnostic(self):
        return dict(severity="error", code=self.code, message=str(self), line=self.line, column=self.column)


@dataclass
class Expr:
    op: str
    token: Token
    args: list = field(default_factory=list)


@dataclass
class Statement:
    kind: str
    token: Token
    data: tuple = ()


@dataclass
class Function:
    name: str
    result: str
    parameters: list
    body: list
    token: Token


TOKEN = re.compile(r"(?P<space>\s+)|(?P<comment>//[^\n]*|/\*[\s\S]*?\*/)|"
                   r"(?P<number>(?:\d+\.\d*|\.\d+|\d+)(?:[eE][+-]?\d+)?[fFuU]?)|"
                   r"(?P<name>[A-Za-z_]\w*)|(?P<op>\+\+|--|\+=|-=|\*=|/=|==|!=|<=|>=|&&|\|\||[{}()\[\];,.?:+*/%!=<>-])")
TYPES = frozenset(("void", "float", "float1", "float2", "float3", "float4", "int", "bool", "Texture2D", "SamplerState"))


def tokenize(source):
    result, position, line, column = [], 0, 1, 1
    if len(source) > 262144:
        raise CompileError("source_too_large", "HLSL source exceeds 256 KiB", Token("", 1, 1))
    while position < len(source):
        match = TOKEN.match(source, position)
        if not match:
            raise CompileError("unsupported_token", f"unsupported token {source[position]!r}", Token(source[position], line, column))
        text = match.group()
        if match.lastgroup not in ("space", "comment"):
            result.append(Token(text, line, column))
        lines = text.count("\n")
        column = len(text.rsplit("\n", 1)[-1]) + 1 if lines else column + len(text)
        line += lines
        position = match.end()
    result.append(Token("<eof>", line, column))
    return result
