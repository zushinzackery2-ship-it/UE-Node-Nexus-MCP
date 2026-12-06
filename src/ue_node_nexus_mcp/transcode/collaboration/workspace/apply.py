"""Capture, lint and publish one selected workspace edit."""

from ...errors import SyncError
from ..apply.publish import push
from ..jobs.state import checkpoint
from ..semantic.interfaces import tree as interface_tree
from .files import capture_files
from .lint import lint_candidates


def run(bridge, context, workspace, paths, options, ensure_idle, connect=None):
    lock = "workspace-" + workspace.state["id"]
    dry_run = options.get("dry_run", False)

    def capture():
        workspace.reload()
        ensure_idle(workspace, "apply")
        entries, files, captured = capture_files(workspace, paths, options.get("delete", False))
        selected = sorted(captured)
        if paths is None:
            return entries, entries, files, selected
        candidate = workspace.history.entries(workspace.state["head"])
        for asset in selected:
            if asset in entries:
                candidate[asset] = entries[asset]
            else:
                candidate.pop(asset, None)
        return candidate, entries, files, selected

    def inspect(candidate, files, selected):
        present = [asset for asset in selected if asset in candidate]
        snapshots = [workspace.store.objects.data(candidate[asset], "snapshot") for asset in present]
        with interface_tree(workspace.store, candidate):
            result = lint_candidates(workspace, present, files, snapshots)
        if result["required_options"].get("allow_delete") and not options.get("allow_delete") and not dry_run:
            raise SyncError("delete_not_allowed", "publication removes authored content", result)
        return result

    with workspace.store.lock(lock):
        candidate, _, files, selected = capture()
        lint = inspect(candidate, files, selected)
    if lint["error_count"]:
        return dict(lint, action="apply", status="lint_failed", workspace_id=workspace.state["id"], applied=0)

    if connect is not None:
        context = connect()

    def prepare_source():
        # Publication already holds the outer gate. Recheck the captured bytes
        # and schema under the workspace lock before committing their state.
        with workspace.store.lock(lock):
            candidate, staged, files, selected = capture()
            lint = inspect(candidate, files, selected)
            if lint["error_count"]:
                raise SyncError("lint_failed", "workspace candidate failed lint", lint)
            message = options.get("message") or f"Apply workspace changes ({len(selected)} selected assets)"
            source = workspace.commit_tree(message, workspace.history.tree(candidate), files,
                                           staged=workspace.history.tree(staged), preview=dry_run)["commit_id"]
            checkpoint(stage="apply_publish", workspace_id=workspace.state["id"], source_commit=source)
            return source

    result = push(bridge, context, workspace, paths, options, prepare_source=prepare_source)
    if dry_run:
        result["execute"] = dict(action="apply", paths=paths, options=dict(options, dry_run=False, workspace_id=workspace.state["id"]))
    return dict(context.info(), **dict(result, action="apply", workspace_id=workspace.state["id"]))
