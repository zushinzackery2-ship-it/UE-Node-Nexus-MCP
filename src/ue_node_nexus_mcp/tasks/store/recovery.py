"""Resolve a task after the MCP process that accepted it has exited."""

import json
from pathlib import Path
import time

from ...instances.identity.processes import is_alive
from . import database
from .records import Receipt, resume_hint


def recover(task_id, *, include_result=False):
    path = database.lookup(task_id)
    if path is None or (data := database.load(path, task_id)) is None:
        return None
    if data["status"] in ("queued", "running") and not is_alive(data["owner_process"]):
        data.update(status="interrupted", finished_at=time.time(), error=dict(
            code="task_interrupted", message="the MCP process that accepted this task exited"))
        data["resume_hint"] = resume_hint(data)
        Receipt(path, data).save()
    if include_result and data.get("result_path"):
        result_path = Path(data["result_path"])
        if result_path.parent != path.parent / "results" or result_path.stem != task_id:
            raise ValueError("task result path does not match the indexed task")
        data["result"] = json.loads(result_path.read_bytes())
    return data
