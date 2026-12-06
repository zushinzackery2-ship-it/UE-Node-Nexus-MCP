"""Export an independently openable view of one saved map."""

import logging
from pathlib import Path
from typing import Literal
from uuid import uuid4

from ...instances.errors import InstanceError, require
from ...runtime import call_bridge
from ...transcode.storage.io import atomic_write, canonical, digest
from ..isolation.reclamation import checked_path
from ..isolation.snapshot import quiet_worker_copy
from .collect import collect, identities
from .copy import changed_files, copy_inputs, snapshot_layout

LOG = logging.getLogger(__name__)


def level_snapshot_manifest(map_path: str) -> dict:
    return call_bridge("level_snapshot_manifest", dict(map_path=map_path))


def level_snapshot_export(map_path: str, target_dir: str, copy_mode: Literal["overlay", "full"] = "overlay") -> dict:
    try:
        result = export(call_bridge, map_path, target_dir, copy_mode)
    except InstanceError as exc:
        LOG.warning("scene snapshot rejected map=%s target=%s error=%s", map_path, target_dir, exc.code)
        return exc.envelope()
    return dict(ok=True, operation="level_snapshot_export", data=result)


def export(call, map_path, target_dir, copy_mode):
    require(copy_mode in ("overlay", "full"), "invalid_request", "copy_mode must be overlay or full")
    require(isinstance(map_path, str) and map_path.startswith("/"), "invalid_request", "map_path must be a project package path")
    require(isinstance(target_dir, str) and Path(target_dir).is_absolute(), "invalid_request", "target_dir must be absolute")
    project, map_path, dependencies, dirty = collect(call, map_path)
    source = project.parent
    target = Path(target_dir).absolute()
    checked_path(target)
    target = target.resolve()
    require(not target.exists(), "snapshot_target_exists", "snapshot target must be a new directory")
    require(not target.is_relative_to(source) and not source.is_relative_to(target), "snapshot_target_invalid",
            "source project and snapshot directories must be disjoint")
    layout, copied_files = snapshot_layout(project, target, dependencies, copy_mode)
    before = identities(source, copied_files)
    identifier = uuid4().hex
    staging = target.parent / (".snapshot-" + identifier)
    staging.mkdir(parents=True)
    published = False
    try:
        copied = copy_inputs(project, staging, layout)
        try:
            latest_project, latest_map, latest_dependencies, latest_dirty = collect(call, map_path)
        except InstanceError as exc:
            if exc.code not in ("snapshot_map_missing", "snapshot_dependency_missing"):
                raise
            raise InstanceError("snapshot_source_changed", str(exc), dict(changed_files=[exc.details])) from exc
        if (latest_project, latest_map) != (project, map_path):
            raise InstanceError("snapshot_source_changed", "editor switched the source project or map",
                                dict(project_path=str(latest_project), map_path=latest_map))
        changes = changed_files(dependencies, latest_dependencies)
        changes.extend(changed_files(before, identities(source, copied_files)))
        require(not changes, "snapshot_source_changed", "saved packages or dependency membership changed during copy",
                changed_files=changes)
        quiet_worker_copy(staging / project.name)
        entries = [dict(row, package=dependencies[row["path"]]) for row in copied["files"] if row["path"] in dependencies]
        entries.sort(key=lambda row: row["path"])
        primary = next(row for row in entries if row["package"] == map_path and row["path"].endswith(".umap"))
        manifest = dict(snapshot_id=identifier, map_path=map_path, project_path=str(target / project.name),
                        source_project=str(project), copy_mode=copy_mode, dependencies=entries,
                        saved_version=dict(sha256=primary["sha256"], modified_ns=primary["modified_ns"], path=primary["path"]),
                        unsaved_in_editor=sorted(set(dirty) | set(latest_dirty)), linked_files=copied["linked_files"])
        manifest["snapshot_digest"] = digest(entries)
        relative_manifest = Path("Saved/Nexus/snapshot_manifest.json")
        manifest["manifest_path"] = str(target / relative_manifest)
        atomic_write(staging / relative_manifest, canonical(manifest))
        staging.rename(target)
        published = True
        atomic_write(source / "Saved/Nexus/SceneSnapshots" / (identifier + ".json"), canonical(manifest))
        LOG.info("scene snapshot completed id=%s map=%s files=%s target=%s", identifier, map_path, len(entries), target)
        return manifest
    except (OSError, InstanceError) as exc:
        archive = target.parent / ".del" / identifier
        incomplete = target if published else staging
        retained_at = retain_incomplete(incomplete, archive)
        if isinstance(exc, InstanceError) and exc.code == "isolation_source_changed":
            raise InstanceError("snapshot_source_changed", str(exc), dict(changed_files=[exc.details])) from exc
        if isinstance(exc, OSError):
            raise InstanceError("snapshot_io_failed", str(exc), dict(staging_archive=str(retained_at))) from exc
        raise


def retain_incomplete(incomplete, archive):
    try:
        checked_path(archive)
        archive.parent.mkdir(exist_ok=True)
        incomplete.rename(archive)
        return archive
    except (OSError, InstanceError):
        LOG.exception("could not archive incomplete scene snapshot path=%s", incomplete)
        return incomplete
