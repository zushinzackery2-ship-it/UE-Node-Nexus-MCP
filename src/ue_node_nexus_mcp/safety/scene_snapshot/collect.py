"""Collect disk-backed package members and sample their filesystem identities."""

from pathlib import Path

from ...instances.errors import InstanceError, require
from ...transcode.storage.io import confined
from ..isolation.snapshot import real_path


def collect(call, map_path):
    response = call("level_snapshot_manifest", dict(map_path=map_path))
    if not response.get("ok"):
        error = response.get("error") or {}
        raise InstanceError(error.get("code", "snapshot_manifest_failed"),
                            error.get("message", "editor could not collect the saved map"), error.get("details", {}))
    data = response["data"]
    project = Path(data["project_file_path"]).resolve(strict=True)
    package_files = {}
    dirty = list(data.get("dirty_external_packages", []))
    for row in data["packages"]:
        if row.get("unsaved_in_editor"):
            dirty.append(row["package"])
        for relative in row["files"]:
            source = confined(project.parent, relative)
            path = source.relative_to(project.parent).as_posix()
            require(path not in package_files, "snapshot_manifest_invalid", "duplicate package file", path=path)
            package_files[path] = row["package"]
    return project, data["map_path"], package_files, sorted(set(dirty))


def identities(root, paths):
    result = {}
    for relative in paths:
        path = root / relative
        try:
            real_path(path)
            stat = path.stat()
        except FileNotFoundError:
            result[relative] = None
            continue
        result[relative] = (stat.st_size, stat.st_mtime_ns, stat.st_ino)
    return result
