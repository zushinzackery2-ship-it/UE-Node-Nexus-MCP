"""Niagara dynamic input expressions and their native input contracts."""

from .text.lexer import parse_kv_list
from .text.scalar import normalize
from .text.values import format_value, is_marker, unquote
from .errors import SyncError
from .niagara_values import value_type


def parse_dynamic(text):
    if not text.startswith("@dynamic(") or not is_marker(text):
        raise ValueError("dynamic input requires @dynamic(/Script/Asset.Asset, Input=Value)")
    parts = parse_kv_list(text[9:-1])
    if not parts or parts[0][0] is not None or not unquote(parts[0][1]).startswith("/"):
        raise ValueError("dynamic input requires a full Niagara script asset path")
    inputs = {}
    for name, value in parts[1:]:
        if not name or name in inputs or not value:
            raise ValueError("dynamic input names must be unique and have values")
        if value.startswith("@dynamic("):
            inputs[name] = dict(dynamic=parse_dynamic(value))
        elif value.startswith(("@link(", "@convert(")) and is_marker(value):
            mode, _, parameter = value[1:-1].partition("(")
            inputs[name] = dict(mode=mode, value=parameter)
        elif value.startswith("@"):
            raise ValueError("nested inputs require a local value, @link, @convert or a complete @dynamic expression")
        else:
            inputs[name] = dict(mode="set", value=unquote(value))
    return dict(script=unquote(parts[0][1]), inputs=inputs)


def canonical_dynamic(text, native=None):
    tree = parse_dynamic(text)
    native = native if native and native.get("script") == tree["script"] else {}
    metadata = {item["name"]: item for item in native.get("inputs", [])}
    parts = [tree["script"]]
    for name, item in sorted(tree["inputs"].items()):
        contract = metadata.get(name, {})
        if "dynamic" in item:
            value = canonical_dynamic(format_dynamic(item["dynamic"]), contract.get("dynamic_input"))
        elif item["mode"] != "set":
            value = f"@{item['mode']}({item['value']})"
        else:
            kind = value_type(contract.get("type", "double"))
            value = normalize(item["value"], kind)
            if "default" in contract and value == normalize(str(contract["default"]), kind):
                continue
            value = format_value(value, kind)
        parts.append(format_value(name) + "=" + value)
    return "@dynamic(" + ",".join(parts) + ")"


def format_dynamic(tree):
    parts = [tree["script"]]
    for name, item in sorted(tree["inputs"].items()):
        value = (format_dynamic(item["dynamic"]) if "dynamic" in item else
                 f"@{item['mode']}({item['value']})" if item["mode"] != "set" else format_value(item["value"]))
        parts.append(format_value(name) + "=" + value)
    return "@dynamic(" + ",".join(parts) + ")"


def raw_dynamic(native, input_text):
    parts = [native["script"]]
    for item in native.get("inputs", []):
        if item.get("has_override"):
            value = input_text(item)
            if value == "@dynamic":
                # A tree containing custom HLSL or a scratch script retains the
                # existing opaque contract until that node kind is editable.
                return "@dynamic"
            parts.append(format_value(item["name"]) + "=" + format_value(value, item.get("type")))
    return canonical_dynamic("@dynamic(" + ",".join(parts) + ")", native)


def normalize_inputs(values, metadata):
    inputs = {item["name"]: item for item in metadata.get("inputs", [])}
    try:
        return {name: canonical_dynamic(text, inputs.get(name, {}).get("dynamic_input"))
                if text.startswith("@dynamic(") else text for name, text in values.items()}
    except ValueError as error:
        raise SyncError("invalid_dynamic_input", str(error)) from error
