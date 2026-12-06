"""Group consecutive native operations that can share a frame."""

from collections import deque

from ..bridge.client import UeBridgeClient
from ..errors import BridgeError
from .. import runtime

_SHORT_OPERATIONS = frozenset((
    "level_current_get", "level_actor_get", "level_actor_transform_get", "viewport_camera_get",
    "component_materials_get", "object_properties_get", "asset_get",
    "viewport_camera_set", "level_actor_transform_set", "component_materials_set",
))


def bridge_batch_execute(operations: list[dict], continue_on_error: bool = False) -> dict:
    return runtime.call_bridge("bridge_batch_execute", dict(operations=operations, continue_on_error=continue_on_error))


def buffer_next(operations, start, continue_on_error, buffered: deque):
    if not isinstance(runtime.bridge, UeBridgeClient):
        return
    group = []
    for item in operations[start:]:
        payload = item.get("payload", {})
        if item["operation"] not in _SHORT_OPERATIONS or "$steps[" in str(payload):
            break
        group.append(dict(operation=item["operation"], payload=payload))
    if len(group) < 2 or not runtime.bridge.supports("bridge_batch_execute"):
        return
    response = bridge_batch_execute(group, continue_on_error)
    rows = (response.get("data") or {}).get("items")
    if not response.get("ok") or not isinstance(rows, list) or not 0 < len(rows) <= len(group):
        raise BridgeError("bridge batch failed or its execution outcome is unknown: " + str(response.get("error") or {}))
    buffered.extend(rows)
