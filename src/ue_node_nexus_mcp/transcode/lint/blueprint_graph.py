"""Blueprint graph lint: node classes, positional forms, parameters and pins."""

from __future__ import annotations

from ..blueprint.call_host import call_spelling
from ..blueprint.classes import node_name
from ..blueprint.callables import event_signature
from ..blueprint.delegates import DELEGATE_NODES, lint as lint_delegate
from ..blueprint.pins import candidate_function, canonical_pin, class_pin_aliases, macro_pins, node_pins
from ..blueprint.types import join_type_text, parse_type_text
from .lookup import AMBIGUOUS, lookup
from ..errors import DiagnosticSink
from ..text.lexer import LexError
from ..text.model import Decl, Section
from ..schema.lock import ClassInfo, SchemaLock
from .blueprint_calls import (FUNCTION_REFERENCES, function_record, lint_call_host, lint_function_reference,
                              lint_reference_defaults, lint_self_call, lint_uncataloged_owner)

POSITIONAL_REQUIRED = {
    "CallFunction": "Owner.Function (or self.Function)",
    "CallParentFunction": "Owner.Function",
    "Message": "Interface.Function",
    "Event": "Owner.Function",
    "CustomEvent": "EventName[, Param: Type...]",
    "VariableGet": "VariableName",
    "VariableSet": "VariableName",
    "MacroInstance": "MacroOwner.MacroName",
    "DynamicCast": "/Script/Module.Class",
    "ClassDynamicCast": "/Script/Module.Class",
    "MakeStruct": "/Script/Module.Struct",
    "BreakStruct": "/Script/Module.Struct",
    "InputKey": "KeyName",
    "InputAction": "ActionName",
    "InputAxisEvent": "AxisName",
    "EnhancedInputAction": "/Game/Input/IA_X",
    "GetInputActionValue": "/Game/Input/IA_X",
}
POSITIONAL_REQUIRED.update(dict((name, "Owner.Dispatcher (or self.Dispatcher)") for name in DELEGATE_NODES))
EXEC_PINS = {"execute", "then"}
IMPLICIT_PINS = {"self", "ReturnValue"}


def lint_graph(section: Section, member_names: set[str], function_names: set[str], schema: SchemaLock | None,
               sink: DiagnosticSink, parent: str = "", document=None) -> None:
    infos: dict[str, ClassInfo | None] = {}
    records: dict[str, object] = {}
    decls = section.decl_map()
    if section.name == "function":
        member_names = member_names | set(decl.id for decl in section.decls() if decl.modifier == "local")
    for decl in section.decls():
        if decl.modifier == "local":
            try:
                parse_type_text(join_type_text(decl.type_name, decl.args))
            except LexError as exc:
                sink.error("invalid_type", f"local {decl.id}: {exc}", line=decl.line)
            continue
        infos[decl.id], records[decl.id] = _lint_node(decl, member_names, function_names, schema, sink, parent, document)
    declared = dict((decl.id, pins) for decl in decls.values()
                    if (pins := _declared_pins(decl, schema, document, section)))
    for link in section.links():
        for endpoint, pin, direction in ((link.src, link.src_pin, "out"), (link.dst, link.dst_pin, "in")):
            decl = decls.get(endpoint)
            if decl is None or decl.opaque:
                continue
            _lint_pin(decl, infos.get(endpoint), records.get(endpoint), pin, direction, link.line, sink,
                      declared.get(endpoint), schema)


def lint_linked_defaults(section: Section, document, schema: SchemaLock | None, sink: DiagnosticSink) -> None:
    """Flag literal defaults on input pins the same graph already links.

    The canonical state omits a connected pin's default, so an authored value
    for it would never be written or kept; the author wants the pin freed or
    the value removed.
    """
    decls = section.decl_map()
    for link in section.links():
        decl = decls.get(link.dst)
        if decl is None or decl.opaque or decl.modifier == "local":
            continue
        target = canonical_pin(link.dst_pin, "in", node_pins(decl, document, section, schema))
        if not target:
            continue
        for key, _ in decl.args:
            if key is None or key == "pins" or key.startswith("prop:"):
                continue
            name = key[4:] if key.startswith("pin:") else key
            if name.casefold() == target.casefold():
                sink.warning("linked_pin_default_ignored",
                             f"{decl.id}: parameter {name!r} targets the linked pin {decl.id}.{target}; "
                             "the default is never written. Disconnect the pin or drop the parameter",
                             line=decl.line)


def _lint_node(decl: Decl, member_names: set[str], function_names: set[str], schema: SchemaLock | None,
               sink: DiagnosticSink, parent: str = "", document=None) -> tuple[ClassInfo | None, object]:
    """Check one node; returns its class and the function it names, for its pins."""
    if decl.props:
        sink.error("unsupported_node_properties",
                   "graph node parameters belong inside parentheses, for example CallFunction(Owner.Function, B=10)",
                   line=decl.line)
    if decl.opaque:
        if any(key is not None for key, _ in decl.args):
            sink.error("opaque_param", "@opaque nodes cannot carry parameters", line=decl.line)
        return None, None
    positional = decl.positional()
    spelled = node_name(decl.type_name)
    if spelled in ("FunctionEntry", "FunctionResult"):
        sink.error("implicit_function_node", "function entry and result are declared by the function signature; use entry/result links", line=decl.line)
    if spelled == "CustomEvent" and positional:
        try:
            event_signature(decl)
        except LexError as exc:
            sink.error("invalid_signature", str(exc), line=decl.line)
    record = candidate_function(decl, document, schema)
    if record is None:
        record = function_record(decl, spelled, schema, sink)
    elif record.get("missing"):
        sink.error("unknown_function", f"{decl.id}: candidate Blueprint has no function {record['path']}", line=decl.line)
    if record is None:
        lint_uncataloged_owner(decl, spelled, sink)
    lint_reference_defaults(decl, spelled, record, sink)
    if spelled in DELEGATE_NODES:
        record = lint_delegate(decl, document, schema, sink)
    if call_spelling(decl.type_name) != decl.type_name:
        lint_call_host(decl, record, sink)
    required = POSITIONAL_REQUIRED.get(spelled)
    if required and not positional:
        sink.error("missing_positional", f"{decl.type_name} needs a positional argument: {required}", line=decl.line)
    if spelled in ("VariableGet", "VariableSet") and positional:
        target = positional[0]
        if "." not in target and target not in member_names:
            sink.error("unknown_variable", f"{target!r} is not a declared variable or component", line=decl.line)
    if spelled == "CallFunction" and positional and positional[0].startswith("self."):
        lint_self_call(decl, positional[0][5:], function_names, schema, sink, parent)
    pins = decl.keyed().get("pins")
    if pins is not None and not pins.isdigit():
        sink.error("invalid_pins", "pins=N must be a positive integer", line=decl.line)
    if schema is None:
        return None, record
    if spelled in FUNCTION_REFERENCES and positional:
        lint_function_reference(decl, spelled, positional[0], record, schema, sink)
    info = lookup(sink, decl.line, "ambiguous_class", f"Blueprint node class {decl.type_name!r}", schema.resolve_class, "k2node", spelled)
    if info is AMBIGUOUS:
        return None, record
    if not isinstance(info, ClassInfo):
        sink.error("unknown_class", f"unknown Blueprint node class {decl.type_name!r}", line=decl.line)
        return None, record
    for key, _ in decl.args:
        if key is None or key == "pins":
            continue
        if key.startswith("prop:"):
            if key[5:] not in info.props:
                sink.error("unknown_param", f"{decl.type_name} has no editable property {key[5:]!r}", line=decl.line)
    return info, record


def _declared_pins(decl: Decl, schema: SchemaLock | None, document=None, section=None) -> list | None:
    """The pins the mirror or the schema states for a node, when either can.

    An exported node carries the pins the editor actually allocated; a macro
    instance names a macro graph whose tunnel pins the catalog records. Both are
    the names the apply phase resolves against, so a link has to use one.
    """
    if decl.opaque or decl.modifier == "local":
        return None
    if candidate_function(decl, document, schema) is not None:
        return node_pins(decl, document, section, schema)
    if decl.meta.get("pins"):
        return decl.meta["pins"]
    if node_name(decl.type_name) == "MacroInstance":
        return macro_pins(decl, schema)
    if node_name(decl.type_name) == "IfThenElse":
        return node_pins(decl, None, None, schema)
    return None


def _lint_pin(decl: Decl, info: ClassInfo | None, record, pin: str | None, direction: str, line: int,
              sink: DiagnosticSink, declared: list | None = None, schema: SchemaLock | None = None) -> None:
    if pin is None:
        # the bridge resolves an omitted pin to the node's single visible data pin and
        # reports pin_not_found otherwise; nothing to check offline
        return
    if declared:
        names = [str(item.get("name", "")) for item in declared if item.get("dir") == direction]
        target = canonical_pin(pin, direction, declared, class_pin_aliases(schema, decl.type_name))
        if not any(name.casefold() == str(target).casefold() for name in names):
            owner = decl.positional()[0] if node_name(decl.type_name) == "MacroInstance" and decl.positional() else decl.type_name
            sink.error("unknown_pin", f"{decl.id} ({owner}) has no {direction} pin {pin!r}; pins: {', '.join(sorted(names))}", line=line)
        return
    if info is None or pin in EXEC_PINS or pin in IMPLICIT_PINS or pin.startswith("then_"):
        return
    if info.pins and not info.dynamic_pins:
        names = {str(item.get("name", "")) for item in info.pins}
        if pin not in names:
            sink.error("unknown_pin", f"{decl.id} ({decl.type_name}) has no pin {pin!r}; pins: {', '.join(sorted(names))}", line=line)
        return
    if record in (None, AMBIGUOUS) or "params" not in record or node_name(decl.type_name) not in ("CallFunction", "CallParentFunction", "CallDelegate"):
        return
    params = {str(item.get("name", "")) for item in record.get("params") or []}
    if pin not in params:
        sink.error("unknown_pin", f"{decl.positional()[0]} has no parameter {pin!r}; parameters: {', '.join(sorted(params))}", line=line)
