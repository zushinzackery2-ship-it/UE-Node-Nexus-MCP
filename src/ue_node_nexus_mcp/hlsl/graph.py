"""Typed values and deterministic material-expression graph construction."""

from dataclasses import dataclass
from hashlib import sha256
import re
import math
import struct

from ..transcode.text.model import Decl, Document, Header, Link, Section
from .syntax import CompileError


@dataclass(frozen=True)
class Value:
    kind: str
    width: int = 1
    node: str = ""
    pin: str | None = None
    constant: tuple | None = None
    implicit_sample: bool = False
    resource: str = ""


def type_of(name):
    return ("float", int(name[-1]) if name[-1].isdigit() else 1) if name.startswith("float") else (name, 1)


class Graph:
    def __init__(self, asset, schema):
        self.document = Document(Header(asset=asset, cls="MaterialFunction", schema=schema), [Section("asset"), Section("graph")])
        self.section = self.document.section("graph")
        self.nodes, self.depths, self.source_map = {}, {}, {}

    def emit(self, key, cls, inputs=(), props=None, width=1, kind="float", token=None, pin=None):
        identifier = re.sub(r"[^A-Za-z0-9_]", "_", key)[:70] + "_" + sha256(key.encode()).hexdigest()[:8]
        if identifier in self.nodes:
            raise CompileError("node_identity_collision", "expression identity is duplicated", token)
        depth = max((self.depths.get(value.node, 0) + 1 for _, value in inputs), default=0)
        decl = Decl(identifier, cls, list((props or {}).items()), pos=(depth * 240, len(self.nodes) * 100))
        if token:
            decl.args.append(("Desc", f"HLSL {key}"))
            self.source_map[identifier] = dict(line=token.line, column=token.column, expression=key)
        self.nodes[identifier], self.depths[identifier] = decl, depth
        self.section.entries.append(decl)
        for name, value in inputs:
            self.section.entries.append(Link(value.node, value.pin, identifier, name))
        return Value(kind, width, identifier, pin, implicit_sample=any(v.implicit_sample for _, v in inputs))

    def literal(self, key, data, kind="float", token=None):
        data = tuple(int(item) if isinstance(item, bool) else item for item in data)
        if kind in ("int", "bool"):
            return Value(kind, len(data), constant=data)
        try:
            data = tuple(struct.unpack("f", struct.pack("f", item))[0] for item in data)
        except OverflowError as error:
            raise CompileError("float_overflow", "literal exceeds finite float32 range", token) from error
        if not all(math.isfinite(item) for item in data):
            raise CompileError("float_overflow", "literal exceeds finite float32 range", token)
        props = {"R": str(data[0])} if len(data) == 1 else (
            dict(R=str(data[0]), G=str(data[1])) if len(data) == 2 else
            {"Constant": "(" + ",".join(f"{k}={v}" for k, v in zip("RGBA", (*data, 1) if len(data) == 3 else data)) + ")"})
        value = self.emit(key, "Constant" if len(data) == 1 else f"Constant{len(data)}Vector", props=props,
                          width=len(data), token=token)
        return Value("float", len(data), value.node, constant=data)

    def numeric(self, value, key, token):
        if value.kind == "float":
            return value
        if value.kind in ("bool", "int") and value.constant is not None:
            return self.literal(key, value.constant, token=token)
        if value.kind == "bool" and value.node:
            return Value("float", value.width, value.node, value.pin, implicit_sample=value.implicit_sample)
        raise CompileError("unsupported_runtime_type", "material graph arithmetic requires float values; integer controls must be compile-time constants", token)

    def component(self, value, index, key, token):
        value = self.numeric(value, key + "/number", token)
        if value.width == 1:
            return value
        props = dict((channel, str(i == index).lower()) for i, channel in enumerate("RGBA"))
        return self.emit(key, "ComponentMask", [("Input", value)], props, token=token)

    def vector(self, values, key, token):
        if len(values) == 1:
            return values[0]
        result = values[0]
        for index, item in enumerate(values[1:], 1):
            result = self.emit(key + f"/append{index}", "AppendVector", [("A", result), ("B", item)],
                               width=result.width + item.width, token=token)
        return result

    def finish(self):
        live = {node.id for node in self.section.decls() if node.type_name in ("FunctionInput", "FunctionOutput")}
        incoming = {}
        for link in self.section.links():
            incoming.setdefault(link.dst, []).append(link.src)
        queue = list(live)
        while queue:
            for dependency in incoming.get(queue.pop(), []):
                if dependency not in live:
                    live.add(dependency)
                    queue.append(dependency)
        self.section.entries = [entry for entry in self.section.entries
                                if (entry.id in live if isinstance(entry, Decl) else entry.src in live and entry.dst in live)]
        rows = {}
        for node in self.section.decls():
            depth = self.depths[node.id]
            row = rows.get(depth, 0)
            node.pos = (depth * 260, row * 200)
            rows[depth] = row + 1
        self.source_map = {key: item for key, item in self.source_map.items() if key in live}
        return self.document
