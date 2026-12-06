"""Public collaboration workflow with separate workspace/publication locks."""

from __future__ import annotations

from contextlib import nullcontext

from ..errors import SyncError
from ..sync.schema import ensure_schema
from ..sync.project import write_project_info
from .apply.observe import capture
from .history import History
from .merge.sessions import Sessions
from .report.options import mutates, validate
from .report.proposals import check, create
from ..storage.io import atomic_write, canonical
from .store.migration import enabled, migrate, survey
from .store.repository import PUBLICATION_WAIT_SECONDS, Store
from .workspace.commands import run as command
from .workspace.service import Workspace, checkout
from .jobs.state import checkpoint
from .report.options import JOB_ACTIONS


def run(bridge, context, action: str, paths, options: dict, *, connect=None) -> dict:
    validate(action, options)
    if action in ("checkout", "stage", "commit", "hlsl", "apply") and "dry_run" not in options:
        options = dict(options, dry_run=bool(options.get("allow_delete") or options.get("force") == "local"))
    checkpoint(stage=action)
    store = Store(context.project / ".nexus" / "collaboration", context.project_file)
    if action in JOB_ACTIONS:
        from .jobs.service import observe

        return observe(store, action, options)
    if action == "workspaces":
        from .workspace.queries import workspaces

        return workspaces(store, context.schema)
    if action == "checkout":
        return create_workspace(bridge, context, store, paths, options)
    identifier = options.get("workspace_id")
    if action == "apply":
        from .workspace.apply import run as apply

        if paths == []:
            raise SyncError("invalid_option", "apply paths must contain at least one path when supplied")
        if options.get("proposal_id"):
            raise SyncError("invalid_option", "apply validates current workspace files on each call")
        if not identifier:
            identifier = default_workspace(store, options.get("agent_id"))
        if not identifier:
            if connect is not None:
                context, connect = connect(), None
                store = Store(context.project / ".nexus" / "collaboration", context.project_file)
            initialized = create_workspace(bridge, context, store, paths, dict(dry_run=False, agent_id=options.get("agent_id", ""))) if not options["dry_run"] else None
            if initialized is None:
                raise SyncError("workspace_required", "checkout a workspace before previewing apply", dict(
                    checkout=dict(action="checkout", paths=paths, options=dict(dry_run=False))))
            identifier = default_workspace(store, options.get("agent_id")) or initialized["id"]
        return apply(bridge, context, Workspace(store, identifier, context.schema), paths, options, ensure_idle, connect)
    if not identifier:
        raise SyncError("workspace_required", "use an independent workspace for this task", dict(workspaces=[row["id"] for row in store.records("workspace")], checkout=dict(action="checkout", options=dict(dry_run=False))))
    workspace = Workspace(store, identifier, context.schema)
    if action == "continue" and options.get("merge_id") and Sessions(workspace).get(options["merge_id"])["operation"] == "push":
        action = "push"
    proposal = check(workspace, action, paths, options) if options.get("proposal_id") else None
    if proposal:
        options, paths = proposal["execution_options"], proposal["paths"]
    if action == "push":
        from .apply.publish import push

        return push(bridge, context, workspace, paths, options, proposal)
    if action == "recover":
        from .apply.recover import recover

        return recover(bridge, context, workspace, options)
    if action == "abort" and options.get("apply_id"):
        # Publication is the outer lock everywhere else; ending a transaction
        # must not take it from inside the workspace lock.
        from .apply.recover import discard

        return discard(workspace, options)
    # Observers must queue before holding the workspace: publication installs
    # its canonical result under that same lock before releasing the gate.
    gate = store.lock("publication", PUBLICATION_WAIT_SECONDS, workspace_id=identifier) if action in ("fetch", "pull") else nullcontext()
    with gate, store.lock("workspace-" + identifier):
        workspace.reload()
        if proposal:
            check(workspace, action, paths, options)
        ensure_idle(workspace, action)
        if action == "hlsl":
            from ...hlsl.workspace import generate

            return generate(workspace, paths, options)
        if action in ("fetch", "pull"):
            return fetch(bridge, context, workspace, action, paths, options, proposal)
        if mutates(action, options) and options.get("dry_run", True):
            return create(workspace, action, paths, options)
        result = command(workspace, action, paths, options)
        store.event(action, workspace_id=identifier, commit_id=workspace.state["head"])
        return dict(result, action=action, workspace_id=identifier)


def ensure_idle(workspace, action: str) -> None:
    guarded = set(("stage", "unstage", "commit", "apply", "amend", "switch", "reset", "restore", "merge", "revert", "cherry-pick", "rebase", "stash", "pull", "hlsl"))
    if action not in guarded:
        return
    identifier = workspace.state["id"]
    active = workspace.store.records("session", workspace_id=identifier, exclude_status=("completed", "aborted", "stale"), summary=True)
    if active:
        raise SyncError("unmerged_workspace", "resolve/continue or abort the current operation", dict(merge_ids=[item["id"] for item in active]))
    running = workspace.store.records("rebase", workspace_id=identifier, exclude_status=("completed", "aborted"), summary=True)
    if running:
        raise SyncError("unmerged_workspace", "continue or abort the running rebase", dict(rebase_ids=[item["id"] for item in running]))
    # A half-applied projection left the worktree between two versions; capturing
    # those bytes as an edit would record a state neither side ever authored.
    stuck = workspace.store.records("projection", workspace_id=identifier, exclude_phase=("completed", "aborted"), summary=True)
    if stuck:
        raise SyncError("projection_pending", "recover the interrupted file update first",
                        dict(projection_ids=[item["id"] for item in stuck], recover=dict(action="recover", options=dict(projection_id=stuck[0]["id"], dry_run=False))))


def default_workspace(store, agent):
    rows = [row for row in store.records("workspace") if not row.get("closed")]
    if len(rows) <= 1:
        return rows[0]["id"] if rows else None
    owned = [row["id"] for row in rows if agent and row.get("agent_id") == agent]
    if len(owned) == 1:
        return owned[0]
    raise SyncError("workspace_ambiguous", "select a workspace by ID or a unique agent_id",
                    dict(workspaces=[row["id"] for row in rows]))


def reusable_workspace(store, context, paths, options):
    from .workspace.files import select

    if not paths or not options.get("reuse", True) or options.get("branch") or options.get("scene") or options.get("revision") not in (None, "UE"):
        return None
    candidates = []
    for row in store.records("workspace"):
        if row.get("closed") or not row.get("sparse") or row.get("agent_id", "") != options.get("agent_id", ""):
            continue
        workspace = Workspace(store, row["id"], context.schema)
        try:
            selected = select(workspace.root, row["files"], paths)
        except SyncError as error:
            if error.code != "path_not_found":
                raise
            continue
        if set(selected) == set(row["files"]):
            candidates.append(workspace)
    return candidates[0] if len(candidates) == 1 else None


def create_workspace(bridge, context, store, paths, options: dict) -> dict:
    dry_run = options.get("dry_run", True)
    if context.bridge_available:
        ensure_schema(bridge, context)
    if dry_run and not enabled(context):
        return dict(action="checkout", dry_run=True, repository=str(store.root), revision=options.get("revision", "UE"),
                    paths=paths, migration=survey(context))
    with store.lock("initialize"):
        if not enabled(context):
            migrate(store, context)
        if not dry_run and (reused := reusable_workspace(store, context, paths, options)) is not None:
            return dict(action="checkout", reused=True, workspace_id=reused.state["id"], **reused.info())
        revision = options.get("revision")
        from_editor = not revision or revision == "UE"
        if from_editor:
            with store.lock("publication", PUBLICATION_WAIT_SECONDS):
                selectors = dict()
                scene = options.get("scene")
                if scene:
                    key = scene["map_path"] + "#" + scene["name"]
                    selectors[key] = scene
                selected = list(selectors) if selectors else checkout_paths(bridge, context, paths)
                observed = capture(bridge, context, store, selected, discover=paths is None and not selectors,
                                   selectors=selectors, persist=not dry_run)
            revision = observed["commit"]
        if dry_run:
            head = History(store).resolve(revision)
            assets = selected if from_editor and selected is not None else list(History(store).entries(head))
            return dict(action="checkout", dry_run=True, commit_id=head, assets=assets)
        from .workspace.files import filename, select

        entries = History(store).entries(revision)
        files = dict((asset, filename(asset, store.objects.data(value, "snapshot"))) for asset, value in entries.items())
        # A scoped observation retains unrelated history in its commit. Project
        # the native selection, or retired paths under the same root reappear.
        assets = selected if from_editor else (select(context.project, files, paths) if paths else None)
        workspace = checkout(store, revision, context.schema, options.get("branch"), options.get("agent_id", ""), assets)
        atomic_write(store.root / "active.json", canonical(dict(format=1, project_id=store.project_id)))
        write_project_info(context, dict(collaboration_format=1, project_id=store.project_id))
        return dict(action="checkout", workspace_id=workspace.state["id"], **workspace.info())


def checkout_paths(bridge, context, paths):
    if paths is None:
        return None
    from ..sync.status import query_ue
    from .workspace.files import select
    from ..storage.paths import text_path

    infos, known = query_ue(bridge, context, [], discover=True, include_stubs=True)
    if not known:
        raise SyncError("observation_failed", "cannot resolve checkout selection")
    files = dict((asset, text_path(context.project, asset, info.kind).relative_to(context.project).as_posix()) for asset, info in infos.items())
    return select(context.project, files, paths)


def fetch(bridge, context, workspace, action: str, paths, options: dict, proposal) -> dict:
    """Observe with publication then workspace locks held by the dispatcher."""
    from .workspace.files import select

    # A live environment must be published before observation opens a merge:
    # resolve/continue subsequently reopen this catalog without the editor.
    ensure_schema(bridge, context)
    workspace.schema = context.schema
    assets = select(workspace.root, workspace.state["files"], paths) if paths else None
    observation = capture(bridge, context, workspace.store, assets, reference=workspace.state["head"],
                          discover=options.get("discover", False), persist=not options.get("dry_run", True))
    if proposal and proposal["preview"].get("target_tree") != observation["tree"]:
        raise SyncError("stale_proposal", "UE state changed since preview")
    if options.get("dry_run", True):
        preview = dict(target=observation["commit"], target_tree=observation["tree"], revisions=observation["revisions"])
        return create(workspace, action, paths, options, preview)
    if action == "fetch":
        return dict(action=action, observation_id=observation["id"], commit_id=observation["commit"], revisions=observation["revisions"])
    return command(workspace, "pull", paths, dict(options, revision=observation["commit"]))
