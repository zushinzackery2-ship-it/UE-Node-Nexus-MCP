"""Wait for the manager's declared recovery window before closing an owned editor."""

import time

from ue_node_nexus_mcp.instances.errors import InstanceError
from ue_node_nexus_mcp.safety.isolation.session import transient_close_blocker, normal_exit
from ue_node_nexus_mcp.safety.isolation.close import drain_released_scopes


def close_owned(session, identifier, saved_packages=()):
    policy = session.broker.policy
    deadline = time.monotonic() + max(180, policy["recovery_seconds"] + 2 * policy["sweep_seconds"] + 15)
    drain_released_scopes(session, deadline)
    while True:
        session.status(dict(instance_id=identifier, fresh=True))
        preview = session.call("close", dict(instance_id=identifier, dry_run=True))
        blockers = preview["blockers"]
        if not blockers:
            return normal_exit(session, identifier, deadline)
        waiting_saved_sample = (set(blockers) == set(("instance_dirty",))
                                and set(preview["instance"].get("dirty_packages", [])) <= set(saved_packages))
        waiting_compiler = transient_close_blocker(dict(preview["instance"], blockers=blockers))
        instance = preview["instance"]
        draining_read = (set(blockers) <= {"editor_busy", "work_in_progress"}
                         and not any(instance.get(key) for key in ("users", "scopes", "pie", "dirty_packages", "failed_packages")))
        if set(blockers) != {"recovery_quarantine"} and not (waiting_saved_sample or waiting_compiler or draining_read):
            raise InstanceError("close_blocked", "owned editor has active close blockers", preview)
        if time.monotonic() >= deadline:
            raise InstanceError("close_blocked", "owned editor close prerequisites did not settle", preview)
        time.sleep(.5)
