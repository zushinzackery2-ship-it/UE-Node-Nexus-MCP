"""Copy the verified inputs and report any concurrent source changes."""

from ..isolation.capacity import estimate
from ..isolation.copying import apply_layout
from ..isolation.layout import copy_layout
from ..isolation.snapshot import ALLOCATION_FACTOR, WORKING_BYTES, inventory
from ...instances.errors import require


def snapshot_layout(project, target, dependencies, copy_mode):
    plan = inventory(project)
    layout = copy_layout(plan, dependencies if copy_mode == "overlay" else None)
    files = {row["path"] for row in layout["rows"] if row["mode"] == "copy"}
    require(dependencies.keys() <= files, "snapshot_dependency_missing", "the copy layout omits saved dependencies",
            missing=sorted(dependencies.keys() - files))
    budget = estimate(plan, target, ALLOCATION_FACTOR, WORKING_BYTES, layout=layout)
    require(budget["free_bytes"] >= budget["required_bytes"],
            "isolation_disk_budget", "snapshot requires more space on the destination volume", **budget)
    return layout, files


def copy_inputs(project, target, layout):
    return apply_layout(layout, project.parent, target)


def changed_files(before, after):
    return [dict(path=path, before=before.get(path), after=after.get(path))
            for path in sorted(before.keys() | after.keys()) if before.get(path) != after.get(path)]
