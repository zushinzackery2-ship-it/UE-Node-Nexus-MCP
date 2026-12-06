"""Read earlier batch results inside payload values."""

from __future__ import annotations

import re
from typing import Any

_REFERENCE = r"\$steps\[(?P<index>[0-9]+)\](?P<path>\.data(?:\.[A-Za-z0-9_]+)*)"
_TOKEN = re.compile(r"\$\{" + _REFERENCE.replace("?P<", "?P<braced_") + r"\}|" + _REFERENCE)
_OPEN = re.compile(r"\$(?:\{\$)?steps\[")


class BatchReferenceError(ValueError):
    def __init__(self, message: str, reference: str, step: int | None = None):
        super().__init__(message)
        self.details = dict(reference=reference, step=step)


def substitute(value: Any, index: int, results: dict[int, Any] | None = None) -> Any:
    """With no results, validate reference syntax and ordering without resolving."""
    if isinstance(value, dict):
        return {key: substitute(item, index, results) for key, item in value.items()}
    if isinstance(value, list):
        return [substitute(item, index, results) for item in value]
    if not isinstance(value, str) or "$steps[" not in value:
        return value

    matches = list(_TOKEN.finditer(value))
    if len(matches) != len(_OPEN.findall(value)):
        raise BatchReferenceError("invalid batch step reference", value)

    offset, fragments = 0, []
    for match in matches:
        braced = match["braced_index"] is not None
        step = int(match["braced_index"] if braced else match["index"])
        path = match["braced_path"] if braced else match["path"]
        if not 0 <= step < index:
            raise BatchReferenceError("batch references must point to an earlier step", match[0], step)
        if results is None:
            continue
        if step not in results:
            raise BatchReferenceError("referenced step did not succeed", match[0], step)
        resolved = resolve(results[step], path.split(".")[2:], match[0], step, braced)
        if match.span() == (0, len(value)):
            return resolved
        if not isinstance(resolved, (str, int, float)):
            raise BatchReferenceError("interpolation requires a string or number", match[0], step)
        fragments.extend((value[offset:match.start()], str(resolved)))
        offset = match.end()
    return "".join([*fragments, value[offset:]]) if results is not None else value


def resolve(value: Any, keys: list[str], reference: str, step: int, braced: bool) -> Any:
    for index, key in enumerate(keys):
        if isinstance(value, dict) and key in value:
            value = value[key]
            continue
        if isinstance(value, list) and key.isdigit() and int(key) < len(value):
            value = value[int(key)]
            continue
        if isinstance(value, str) and not braced:
            # A scalar string ends the path in the short actor_path.Component form.
            return value + "." + ".".join(keys[index:])
        raise BatchReferenceError("referenced field is missing", reference, step)
    return value
