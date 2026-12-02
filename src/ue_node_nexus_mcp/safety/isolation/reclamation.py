"""Reclaim completed payloads using Nexus receipts, never caller-supplied paths."""

import logging
from pathlib import Path
import shutil
import time

from ...coordination.file_lock import FileLock, LockBusy
from ...instances.errors import InstanceError, require
from ...transcode.errors import SyncError
from ...transcode.storage.io import atomic_write, canonical, read_json
from .retention import IDENTIFIER, exited
from .snapshot import real_path

LOG = logging.getLogger(__name__)


def checked_path(path: Path) -> None:
    for ancestor in (path, *path.parents):
        if ancestor.exists() or ancestor.is_symlink():
            real_path(ancestor)


def validation_candidate(directory: Path, identifier: str, project: Path | None = None) -> dict:
    root = directory / identifier
    holding = directory / ".del" / identifier
    receipt = root / "receipt.json"
    checked_path(receipt)
    checked_path(holding)
    report = read_json(receipt)
    source = Path(report.get("source_project", "")).resolve()
    require(report.get("validation_id") == identifier and report.get("validation_root") == str(root),
            "cleanup_identity", "validation receipt must identify its original root")
    require(project is None or source == project, "cleanup_identity", "validation belongs to another project")
    retained = report.get("retention", {})
    require(retained.get("retained") and retained.get("holding") == str(holding),
            "cleanup_identity", "validation payload must have its completed retention receipt")
    reason = None
    if report.get("state") != "validated" or not report.get("finished_at"):
        reason = "failure_or_active_evidence"
    elif not exited(root, report):
        reason = "worker_exit_unverified"
    return dict(kind="validation", id=identifier, receipt=receipt, report=report,
                payload=holding / "Project", reason=reason)


def baseline_candidate(project: Path, identifier: str) -> dict:
    root = project.parent / "Saved/Nexus/SafetyBaseline" / identifier
    receipt = root.parent / ".leases" / (identifier + ".json")
    holding = project.parent / ".del/SafetyBaseline" / identifier
    checked_path(receipt)
    checked_path(holding)
    record = read_json(receipt)
    require(record.get("id") == identifier and record.get("project") == str(project)
            and record.get("root") == str(root) and record.get("holding") == str(holding),
            "cleanup_identity", "baseline lease must identify its original project and holding directory")
    reason = None
    if record.get("state") != "archived" or not record.get("finished_at"):
        reason = "baseline_in_use"
    elif record.get("error") or record.get("interrupted") or record.get("validation_state") not in (None, "validated"):
        reason = "failure_or_active_evidence"
    return dict(kind="baseline", id=identifier, receipt=receipt, report=record, payload=holding, reason=reason)


def reclaim(candidate: dict, dry_run: bool) -> dict:
    payload, receipt, report = candidate["payload"], candidate["receipt"], candidate["report"]
    row = dict(kind=candidate["kind"], id=candidate["id"], path=str(payload), receipt=str(receipt))
    if candidate["reason"]:
        return dict(row, action="retained", reason=candidate["reason"])
    checked_path(payload)
    if not payload.exists():
        if not dry_run and report.get("reclamation", {}).get("state") == "removing":
            report["reclamation"].update(state="removed", finished_at=time.time())
            atomic_write(receipt, canonical(report))
        return dict(row, action="absent")
    if dry_run:
        return dict(row, action="eligible")
    # The manifest is durable before deletion so interrupted reclamation is resumable.
    report["reclamation"] = dict(state="removing", payload=str(payload), started_at=time.time())
    atomic_write(receipt, canonical(report))
    try:
        if candidate["kind"] == "validation":
            logs = payload / "Saved/Logs"
            if logs.is_dir():
                checked_path(logs)
                shutil.copytree(logs, receipt.parent / "ReclaimedLogs", dirs_exist_ok=True, symlinks=True)
        # Python on Windows removes junction entries without traversing their targets.
        shutil.rmtree(payload)
    except OSError as error:
        report["reclamation"].update(state="failed", error=str(error))
        atomic_write(receipt, canonical(report))
        LOG.exception("cleanup kind=%s id=%s failed", candidate["kind"], candidate["id"])
        raise
    report["reclamation"].update(state="removed", finished_at=time.time())
    atomic_write(receipt, canonical(report))
    if candidate["kind"] == "validation" and not any(payload.parent.iterdir()):
        payload.parent.rmdir()
    LOG.info("cleanup kind=%s id=%s payload=%s receipt=%s", candidate["kind"], candidate["id"], payload, receipt)
    return dict(row, action="removed")


def identifiers(values: list[str] | None, found) -> list[str]:
    result = list(found) if values is None else values
    require(isinstance(result, list) and all(isinstance(value, str) and IDENTIFIER.fullmatch(value) for value in result),
            "invalid_request", "cleanup identifiers must be original 32-character lowercase UUIDs")
    return sorted(set(result))


def cleanup(project_path: str, validation_ids: list[str] | None, baseline_ids: list[str] | None, dry_run: bool) -> dict:
    from .service import validation_root

    project = Path(project_path).absolute()
    checked_path(project)
    project = project.resolve()
    require(project.is_file() and project.suffix.lower() == ".uproject", "invalid_request", "project_path must name a uproject")
    require(isinstance(dry_run, bool), "invalid_request", "dry_run must be a boolean")
    directory = validation_root(str(project))
    checked_path(directory)
    leases = project.parent / "Saved/Nexus/SafetyBaseline/.leases"
    checked_path(leases)
    validations = identifiers(validation_ids, (p.parent.name for p in directory.glob("*/receipt.json") if IDENTIFIER.fullmatch(p.parent.name)))
    baselines = identifiers(baseline_ids, (p.stem for p in leases.glob("*.json") if IDENTIFIER.fullmatch(p.stem)))
    rows, errors = [], []
    for kind, selected in (("validation", validations), ("baseline", baselines)):
        for identifier in selected:
            lock = directory / identifier / "reclamation.lock" if kind == "validation" else leases / (identifier + ".lock")
            try:
                checked_path(lock)
                with FileLock(lock, holder=dict(action="safety_cleanup")):
                    candidate = (validation_candidate(directory, identifier, project) if kind == "validation"
                                 else baseline_candidate(project, identifier))
                    rows.append(reclaim(candidate, dry_run))
            except (InstanceError, SyncError, LockBusy, OSError, ValueError) as error:
                detail = error.envelope()["error"] if isinstance(error, InstanceError) else dict(code="cleanup_failed", message=str(error))
                errors.append(dict(kind=kind, id=identifier, **detail))
                LOG.warning("cleanup kind=%s id=%s rejected: %s", kind, identifier, detail)
    return dict(ok=not errors, operation="safety_cleanup", data=dict(project=str(project), dry_run=dry_run, rows=rows, errors=errors))
