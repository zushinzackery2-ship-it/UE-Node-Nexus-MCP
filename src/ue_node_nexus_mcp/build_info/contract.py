"""Check the loaded DLL contract before dispatching editor mutations."""

from __future__ import annotations

import re
import threading
from collections import OrderedDict
from typing import Any, Callable

from ..registry.contracts import OPERATION_FEATURES, WRITE_OPERATIONS
from .requirements import VERSION, CONTRACT_VERSION, CORE_MODULE, GUARD_MODULE, VFX_MODULE


def compatibility(data: dict[str, Any], operation: str) -> dict[str, Any] | None:
    modules = data.get("build")
    required = [CORE_MODULE, GUARD_MODULE, VFX_MODULE] if OPERATION_FEATURES.get(operation) == "vfx" else [CORE_MODULE, GUARD_MODULE]
    if not isinstance(modules, dict):
        return dict(code="bridge_build_identity_missing", message="The loaded plugin does not expose build identity; install the matching plugins and restart the editor.")
    for name in required:
        module = modules.get(name) or dict()
        valid = (module.get("version") == VERSION and module.get("contract_version") == CONTRACT_VERSION
                 and module.get("loaded") is True and bool(module.get("build_id")) and bool(module.get("module_path"))
                 and re.fullmatch(r"[a-fA-F0-9]{64}", str(module.get("source_fingerprint", ""))))
        if not valid:
            return dict(code="bridge_contract_mismatch", message=f"Python {VERSION} requires {name} {VERSION} with contract {CONTRACT_VERSION}.",
                        details=dict(module=name, expected_version=VERSION, expected_contract=CONTRACT_VERSION, loaded=module))
    if len(set(modules[name]["build_id"] for name in required)) != 1:
        return dict(code="bridge_build_id_mismatch", message="Required module manifests have different engine BuildIds.")
    if modules[CORE_MODULE]["source_fingerprint"] != modules[GUARD_MODULE]["source_fingerprint"]:
        return dict(code="bridge_contract_mismatch", message="Guard and bridge were built from different plugin sources.")
    return None


class ContractCache:
    def __init__(self) -> None:
        self._entries: OrderedDict[str, dict[str, Any]] = OrderedDict()
        self._lock = threading.RLock()

    def observe(self, target: str, response: dict[str, Any]) -> None:
        with self._lock:
            if response.get("ok") and isinstance(response.get("data"), dict):
                self._entries[target] = response["data"]
                self._entries.move_to_end(target)
                if len(self._entries) > 32:
                    self._entries.popitem(last=False)
            else:
                self._entries.pop(target, None)

    def invalidate(self, target: str) -> None:
        with self._lock:
            self._entries.pop(target, None)

    def capabilities(self, target: str) -> dict[str, Any] | None:
        with self._lock:
            return self._entries.get(target)

    def check(self, target: str, operation: str, payload: dict[str, Any],
              fetch: Callable[[], dict[str, Any]]) -> dict[str, Any] | None:
        needs_identity = (operation in WRITE_OPERATIONS and payload.get("dry_run") is not True)
        needs_identity = needs_identity or operation in ("scene_export", "scene_status", "component_instances_get")
        if not needs_identity:
            return None
        with self._lock:
            data = self._entries.get(target)
            if data is None:
                response = fetch()
                if not response.get("ok"):
                    return response.get("error") or dict(code="bridge_contract_unavailable", message="Could not read the loaded plugin identity.")
                data = response.get("data") or dict()
                self.observe(target, response)
            else:
                self._entries.move_to_end(target)
            return compatibility(data, operation)
