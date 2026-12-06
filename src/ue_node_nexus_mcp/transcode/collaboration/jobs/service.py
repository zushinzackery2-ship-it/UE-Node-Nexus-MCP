"""Persistent sync jobs executed by the existing bounded MCP task queue."""

from __future__ import annotations

from copy import deepcopy
import os
import time
from uuid import uuid4

from ....instances.identity.processes import inspect_process, is_alive
from ....instances.errors import InstanceError
from ...errors import SyncError
from ...storage.io import digest
from ..history import History
from .state import TERMINAL, active, timed, update
from ....diagnostics.contracts.observation import capture
from ....diagnostics.contracts.notice import normalize
from ....diagnostics.contracts.workflows import attach_report, stored_fields, successful
from ....diagnostics.contracts.response import DIAGNOSTIC_FIELDS
from .queue_contract import submission_callable
from .reconciliation import reconcile
from .results import reconcile_result


def submit(store, action, paths, options, runner, scope=None, on_submit=None):
    key = options.pop("idempotency_key", None)
    request = dict(action=action, paths=paths, options=deepcopy(options))
    request_id = digest(dict(workspace_id=options.get("workspace_id"), key=key)) if key else None
    with store.lock("sync-submit", timeout=5.0):
        previous = store.record("sync_job_request", request_id) if request_id else None
        if previous:
            if previous["digest"] != digest(request):
                raise SyncError("idempotency_conflict", "sync job key parameters changed")
            return observe(store, "job_status", dict(job_id=previous["job_id"]))
        submit_callable = submission_callable()
        record = create(store, action, paths, options)
        if request_id:
            store.put_record("sync_job_request", request_id, dict(job_id=record["id"], digest=digest(request)))
        accepted = False

        def queued(identifier):
            nonlocal accepted
            update(store, record["id"], task_id=identifier)
            if on_submit:
                on_submit(identifier)
            accepted = True

        try:
            submit_callable("ue_sync_" + action, lambda: execute(store, record["id"], runner), scope,
                            lambda: cancel_queued(store, record["id"]),
                            lambda task: finish_failed_task(store, record["id"], task), on_submit=queued)
        except Exception as exc:
            if not accepted:
                update(store, record["id"], status="failed",
                       error=dict(code=getattr(exc, "code", "sync_job_submit_failed"), message=str(exc)), finished_at=time.time())
            raise
    return observe(store, "job_status", dict(job_id=record["id"]))


def create(store, action, paths, options):
    identifier = uuid4().hex
    owner = inspect_process(os.getpid())
    if not owner:
        raise SyncError("instance_unverified", "cannot verify the sync worker process")
    source = None
    workspace_id = options.get("workspace_id")
    if action == "push" and workspace_id:
        workspace = store.record("workspace", workspace_id)
        if workspace is None or workspace.get("closed"):
            raise SyncError("workspace_not_found", workspace_id)
        source = History(store).resolve(options.get("source") or options.get("revision", "HEAD"), workspace["head"])
        options["source"] = source
    seconds = options.pop("deadline_seconds", None)
    record = dict(id=identifier, workspace_id=workspace_id, operation=action, paths=paths, options=deepcopy(options),
                  status="queued", submitted_at=time.time(), owner=owner, source_commit=source,
                  deadline_at=time.time() + seconds if seconds else None, completed_assets=[])
    store.put_record("sync_job", identifier, record, [source] if source else [])
    store.event("sync_job_submitted", job_id=identifier, workspace_id=workspace_id, operation=action, source_commit=source)
    return record


def execute(store, identifier, runner):
    record = update(store, identifier, status="running", started_at=time.time())
    with capture() as observed:
        try:
            with active(store, identifier):
                result = runner(record["operation"], record["paths"], record["options"])
        except (SyncError, InstanceError) as exc:
            status = "cancelled" if exc.code in ("sync_job_cancelled", "sync_job_deadline") else "failed"
            result = dict(status=status, error_count=1, error=dict(code=exc.code, message=str(exc), details=exc.details))
            if status == "cancelled":
                result["interruption"] = result["error"]
        except Exception as exc:
            status = "failed"
            result = dict(status=status, error_count=1, error=dict(code="sync_job_failed", message=str(exc)))
        with timed("receipt_reconcile", store, identifier):
            result = reconcile_result(store, identifier, result)
        status = "cancelled" if result.get("interruption") else ("succeeded" if successful(result) else "failed")
        attach_report(result, record["operation"], observed.last, recorded=True)
    with timed("history_serialization", store, identifier):
        result_id = store.objects.put("sync_result", result)
    update(store, identifier, status="completing", result_status=status, result_id=result_id,
           result_error=result.get("error"), completed_assets=result.get("completed_assets", []), **stored_fields(result))
    return dict(ok=status == "succeeded", data=result, error=result.get("error"))


def finish_failed_task(store, identifier, task):
    try:
        record = store.record("sync_job", identifier)
        completion_failed = (task.error or {}).get("code") in ("task_completion_failed", "task_worker_failed")
        status = "failed" if completion_failed else record.get("result_status", task.status)
        store.event("sync_job_finished", job_id=identifier, status=status, result_id=record.get("result_id"))
        error = task.error if completion_failed else (record.get("result_error") or task.error)
        update(store, identifier, status=status, error=error, finished_at=time.time(),
               **task.diagnostic_snapshot)
    finally:
        store.db.discard()


def cancel_queued(store, identifier):
    record = store.record("sync_job", identifier)
    if record["status"] not in TERMINAL:
        update(store, identifier, status="cancelled", finished_at=time.time())


def observe(store, action, options):
    identifier = options["job_id"]
    record = store.record("sync_job", identifier)
    if record is None:
        raise SyncError("job_not_found", identifier)
    if action == "job_status" and options.get("wait_seconds", 0) and "after_revision" in options:
        deadline = time.monotonic() + options["wait_seconds"]
        while record["status"] not in TERMINAL and record["generation"] <= options["after_revision"] and time.monotonic() < deadline:
            time.sleep(min(0.1, max(0, deadline - time.monotonic())))
            record = store.record("sync_job", identifier)
    record = reconcile(store, record)
    if record["status"] not in TERMINAL and not is_alive(record["owner"]):
        record = update(store, identifier, status="interrupted", stage="owner_exited", finished_at=time.time())
    if action == "job_cancel" and record["status"] not in TERMINAL:
        record = update(store, identifier, cancel_requested=True)
        if record.get("task_id") and record["owner"]["pid"] == os.getpid():
            from ....tasks.queue import task_cancel

            task_cancel(record["task_id"])
        record = reconcile(store, store.record("sync_job", identifier))
    if action == "job_result":
        if record["status"] not in TERMINAL:
            raise SyncError("job_not_done", "job has no completed result", report(record))
        if not record.get("result_id"):
            result = reconcile_result(store, identifier, dict(report(record), job_status=record["status"], error_count=1))
            return attach_report(dict(result, stage_timings=record.get("stage_timings", {})), record["operation"], recorded=True)
        result = dict(store.objects.data(record["result_id"], "sync_result"), job_id=identifier, job_status=record["status"],
                      stage_timings=record.get("stage_timings", {}))
        if (record.get("error") or {}).get("code") in ("task_completion_failed", "task_worker_failed", "task_evidence_missing"):
            result.update(status="failed", error_count=max(1, result.get("error_count", 0)), error=record["error"],
                          **stored_fields(record))
        return attach_report(result, record["operation"], recorded=True)
    return report(record)


def report(record):
    keys = ("workspace_id", "operation", "status", "submitted_at", "started_at", "finished_at", "source_commit",
            "stage", "stage_timings", "phase_started_at", "schema_progress", "validation_progress", "updated_at", "current_asset", "planned_assets", "completed_assets", "deadline_at", "cancel_requested", "cancel_pending", "error", *DIAGNOSTIC_FIELDS)
    result = dict((key, record[key]) for key in keys if key in record)
    done = record["status"] in TERMINAL
    result.update(action="job_status", job_id=record["id"], durable=True, revision=record["generation"],
                  state=record["status"], completed=done, done=done,
                  pending_refresh_assets=sorted(record.get("pending_refresh", {})),
                  next=dict(action="job_result" if done else "job_status", options=dict(job_id=record["id"])))
    if isinstance(result.get("runtime_diagnostics"), dict):
        result["runtime_diagnostics"] = normalize(result["runtime_diagnostics"], recorded=True)
    if record["status"] == "interrupted":
        result["recover"] = dict(action="recover", options=dict(workspace_id=record.get("workspace_id"), dry_run=False))
        result["error_count"] = 1
    return result
