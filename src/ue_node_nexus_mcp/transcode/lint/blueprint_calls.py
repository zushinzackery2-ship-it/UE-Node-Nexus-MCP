"""Blueprint function lookup, call roles and authored argument contracts."""

from __future__ import annotations

from ..blueprint.call_host import host_name, required_host
from ..errors import DiagnosticSink
from ..schema.functions import callable_record, covers_calls, covers_events, event_record
from ..schema.lock import SchemaLock
from ..storage.paths import asset_relative
from ..text.model import Decl
from .lookup import AMBIGUOUS, lookup

# The reflected role needed by each authored call or event node.
FUNCTION_REFERENCES = {"CallFunction": "call", "Message": "call", "CallParentFunction": "event", "Event": "event"}


def lint_reference_defaults(decl: Decl, spelled: str, record, sink: DiagnosticSink) -> None:
    """Refuse a literal default on a by-reference input pin.

    ``Array_Set``'s ``Item`` is ``int32&``: the editor discards the default at
    execution and exports it empty, so the authored value only comes back as a
    readback mismatch. A value node feeding the pin is the writable form.
    """
    if spelled not in FUNCTION_REFERENCES or record in (None, AMBIGUOUS) or "params" not in record:
        return
    reference = [str(item.get("name", "")) for item in record.get("params") or []
                 if (item.get("type") or dict()).get("is_ref")]
    if not reference:
        return
    for key, _ in decl.args:
        if key is None or key == "pins" or key.startswith("prop:"):
            continue
        name = key[4:] if key.startswith("pin:") else key
        match = next((item for item in reference if item.casefold() == name.casefold()), None)
        if match:
            sink.error("reference_pin_default",
                       f"{decl.id}: {match!r} is a reference input; the editor discards a literal default. "
                       "Connect a value node (for example MakeLiteralInt) instead",
                       line=decl.line)


def function_record(decl: Decl, spelled: str, schema: SchemaLock | None, sink: DiagnosticSink):
    """The native function a call or event names, looked up once for every check of the node."""
    positional = decl.positional()
    if schema is None or spelled not in FUNCTION_REFERENCES or not positional:
        return None
    owner, separator, name = positional[0].rpartition(".")
    if not separator or owner == "self":
        return None
    return lookup(sink, decl.line, "ambiguous_function", f"{owner}.{name}", schema.function, owner, name)


def lint_uncataloged_owner(decl: Decl, spelled: str, sink: DiagnosticSink) -> None:
    """Name a call into a project Blueprint that neither catalog describes.

    Its pins cannot be checked offline. Staying silent reads as a pass, and the
    author learns of a wrong owner or function only when the editor refuses it.
    """
    positional = decl.positional()
    if spelled not in FUNCTION_REFERENCES or not positional:
        return
    owner, separator, function = positional[0].rpartition(".")
    if not separator or owner == "self" or asset_relative(owner) is None:
        return
    sink.warning("uncataloged_function",
                 f"{decl.id}: no candidate or schema catalog describes {owner}.{function}; its pins are not checked. "
                 "Pull the owner Blueprint into this workspace's history or refresh the schema",
                 line=decl.line)


def lint_self_call(decl: Decl, name: str, function_names: set[str], schema: SchemaLock | None, sink: DiagnosticSink, parent: str) -> None:
    if name in function_names:
        return
    inherited = lookup(sink, decl.line, "ambiguous_function", f"{parent}.{name}", schema.function, parent, name) if schema and parent else None
    if inherited is None:
        sink.warning("unknown_self_function", f"self.{name} is not declared in this file; it must exist on the parent class", line=decl.line)


def lint_function_reference(decl: Decl, spelled: str, reference: str, record, schema: SchemaLock, sink: DiagnosticSink) -> None:
    """A native function a node names must exist in the role the node gives it.

    Calls need a Blueprint-callable function. An Event implements, and a parent
    call invokes, a BlueprintEvent, which the callable index does not list; those
    are checked only against a catalog that states it indexed events as well.
    """
    owner, separator, function = reference.rpartition(".")
    if not separator or owner == "self" or asset_relative(owner) is not None or record is AMBIGUOUS:
        return
    calls = FUNCTION_REFERENCES[spelled] == "call"
    if not (covers_calls(schema) if calls else covers_events(schema)):
        return
    if calls and not callable_record(record):
        sink.error("unknown_function", f"{owner}.{function} is not a reflected Blueprint callable function", line=decl.line)
    elif not calls and not event_record(record):
        sink.error("unknown_event", f"{owner}.{function} is not a reflected BlueprintEvent function", line=decl.line)


def lint_call_host(decl: Decl, record, sink: DiagnosticSink) -> None:
    """A specialised call spelling must be the host the function's metadata picks.

    ``CallFunction`` always is: the bridge chooses. A spelling that disagrees
    names a class that cannot call the function, and the bridge refuses it.
    """
    positional = decl.positional()
    if not positional:
        return
    owner, _, name = positional[0].rpartition(".")
    spelled = host_name(decl.type_name)
    if owner == "self":
        sink.error("node_class_mismatch", f"{decl.id}: a Blueprint function is called by CallFunction, not {spelled}", line=decl.line)
        return
    required = required_host(record) if record is not AMBIGUOUS else None
    if required is not None and required != spelled:
        sink.error("node_class_mismatch", f"{decl.id}: {owner}.{name} is called by {required}, not {spelled}; write CallFunction and the bridge picks it", line=decl.line)
