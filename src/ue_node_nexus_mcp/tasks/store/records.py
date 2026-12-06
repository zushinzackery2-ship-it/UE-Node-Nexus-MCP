"""Persist confirmation of each operation before dispatching the next."""

from copy import deepcopy
from dataclasses import dataclass, field
from datetime import datetime, timezone
import json
import os
from pathlib import Path
from uuid import uuid4

from ...instances.identity.processes import inspect_process
from . import database

TERMINAL = frozenset(("succeeded", "failed", "cancelled", "interrupted"))


def new_id() -> str:
    return f"task-{datetime.now(timezone.utc):%Y%m%d%H%M%S}-{uuid4().hex}"


def status_fields(task_id, status):
    completed = status in TERMINAL
    action = "task_result" if completed else "task_status"
    return dict(state=status, completed=completed, done=completed, next=dict(
        tool="ue_execute", args=dict(operation=action, payload=dict(task_id=task_id))))


@dataclass
class Receipt:
    path: Path
    data: dict
    snapshot: dict = field(default_factory=dict, init=False)

    @classmethod
    def admit(cls, record, binding):
        project_path = binding["project_path"]
        path = database.project_database(project_path)
        owner = inspect_process(os.getpid())
        if not owner:
            raise RuntimeError("could not identify the owning MCP process")
        summary = dict(fields=sorted(record.payload))
        if record.operation == "batch_execute":
            summary["step_count"] = len(record.payload["operations"])
        data = dict(task_id=record.task_id, operation=record.operation, payload_summary=summary,
                    project_path=project_path, instance_id=binding.get("instance_id"), owner_process=owner,
                    initial_map_path=None, current_map_path=None, status="queued", submitted_at=record.submitted_at,
                    started_at=None, finished_at=None, steps=[], saved_maps=[], saved_packages=[],
                    in_progress_step=None, failed_step_index=None, error=None, result_path=None)
        receipt = cls(path, data)
        receipt.save()
        database.index_receipt(record.task_id, project_path, path)
        return receipt

    def save(self):
        data = self.data
        data.update(status_fields(data["task_id"], data["status"]))
        database.save(self.path, data)
        self.snapshot = deepcopy(data)

    def start(self, started_at):
        self.data.update(status="running", started_at=started_at)
        self.save()

    def map_started(self, path):
        if path:
            self.data.update(initial_map_path=path, current_map_path=path)
            self.save()

    def step(self, index, operation, response=None):
        data = self.data
        if response is None:
            data["in_progress_step"] = index
            self.save()
            return
        result = response.get("data")
        result = result if isinstance(result, dict) else {}
        current_map = result.get("map_path") or data["current_map_path"]
        if operation == "level_current_get":
            current_map = result.get("package_name") or result.get("world_path") or current_map
        packages = saved_package_names(result.get("saved_packages"))
        maps = string_values(result.get("saved_maps"))
        if current_map in packages or result.get("saved") is True and result.get("map_path") == current_map and current_map:
            maps.append(current_map)
        ok = response.get("ok") is True
        error = response.get("error")
        affected = string_values(result.get("affected_assets"))
        if isinstance(result.get("asset_path"), str):
            affected.append(result["asset_path"])
        data["steps"].append(dict(index=index, operation=operation, ok=ok, map_path=current_map,
                                  saved_packages=packages, saved_maps=maps,
                                  affected_assets=sorted(set(affected)), error=error))
        unknown = (error or {}).get("code") in ("operation_outcome_unknown", "bridge_error")
        data.update(current_map_path=current_map, in_progress_step=index if unknown else None)
        data["saved_packages"] = sorted(set(data["saved_packages"]) | set(packages))
        data["saved_maps"] = sorted(set(data["saved_maps"]) | set(maps))
        if not ok and data["failed_step_index"] is None:
            data["failed_step_index"] = index
        self.save()

    def finish(self, record):
        from ...transcode.storage.io import atomic_write

        data = self.data
        data.update(status=record.status, finished_at=record.finished_at, error=record.error)
        if data["in_progress_step"] is not None:
            data["resume_hint"] = resume_hint(data)
        if record.result is not None:
            path = self.path.parent / "results" / (record.task_id + ".json")
            atomic_write(path, json.dumps(record.result, ensure_ascii=False, separators=(",", ":")).encode("utf-8"))
            data["result_path"] = str(path)
        data.update(record.diagnostic_snapshot)
        self.save()


def string_values(items):
    return [item for item in items if isinstance(item, str) and item] if isinstance(items, list) else []


def saved_package_names(items):
    names = string_values(items)
    if isinstance(items, list):
        names.extend(item["package"] for item in items if isinstance(item, dict) and item.get("saved") is True
                     and not item.get("deleted") and isinstance(item.get("package"), str) and item["package"])
    return names


def resume_hint(data):
    pending = data["in_progress_step"]
    return dict(confirmed_steps=sum(step["index"] != pending for step in data["steps"]),
                saved_maps=data["saved_maps"], saved_packages=data["saved_packages"],
                last_confirmed_map=data["current_map_path"],
                first_unconfirmed_step=pending if pending is not None else len(data["steps"]),
                outcome_unknown_step=pending)
