"""Workspace state and atomic local index/commit operations."""

from __future__ import annotations

from uuid import uuid4

from ...errors import SyncError
from ..semantic.interfaces import tree as interface_tree
from ..history import History
from ..semantic.snapshot import text_of
from ..semantic.validation import validate
from ...storage.io import byte_hash, confined
from ..store.refs import move_ref
from . import cache
from .files import capture_files, discover, filename, select
from .queries import pending


class Workspace:
    def __init__(self, store, identifier: str, schema=None) -> None:
        self.store, self.history, self.schema = store, History(store), schema
        state = store.record("workspace", identifier)
        if state is None:
            raise SyncError("workspace_not_found", identifier)
        if state.get("closed"):
            raise SyncError("workspace_closed", identifier)
        self.state = state
        self.root = confined(store.root / "workspaces", identifier) / "files"

    def reload(self) -> None:
        self.state = self.store.record("workspace", self.state["id"])

    def persist(self, state: dict, expected: int | None = None, connection=None) -> None:
        roots = [state["head"], state["index"], state["base"]]
        generation = self.store.put_record("workspace", state["id"], state, roots,
                                          self.state["generation"] if expected is None else expected, connection)
        self.state = dict(state, generation=generation)

    def snapshot(self, snapshot: dict) -> str:
        return self.store.snapshot(snapshot, self.schema)

    def info(self) -> dict:
        return dict(self.state, files_root=str(self.root), file_paths=dict((asset, str(confined(self.root, relative))) for asset, relative in self.state["files"].items()),
                    workspace_schema_key=self.state.get("schema_key"), schema_key=self.schema.key if self.schema else "",
                    schema_path=str(self.schema.directory / "index.md") if self.schema else None)

    def status(self) -> dict:
        state = self.state
        head, index = self.history.entries(state["head"]), self.history.entries(state["index"])
        try:
            # One worktree pass answers both questions; walking it twice was the
            # single most expensive thing status did on a large project.
            working, files, captured = capture_files(self, delete=True)
            deleted = sorted(asset for asset, value in captured.items() if value is None)
            unstaged = [asset for asset in working.keys() | index.keys() if working.get(asset) != index.get(asset)]
            errors = []
        except (SyncError, UnicodeError) as exc:
            files = discover(self.root, state["files"])
            deleted = [asset for asset, path in files.items() if not confined(self.root, path).is_file()]
            unstaged, errors = sorted(files), [str(exc)]
        staged = [asset for asset in head.keys() | index.keys() if head.get(asset) != index.get(asset)]
        branch_head = self.store.ref(state["branch"])
        observations = self.store.ref("refs/ue/observed")
        sessions, applies = pending(self.store, state["id"])
        ours = self.history.ancestors(state["head"]) if observations else set()
        theirs = self.history.ancestors(observations) if observations else set()
        ahead, behind = len(ours - theirs), len(theirs - ours)
        return dict(workspace_id=state["id"], head=state["head"], index=state["index"], branch=state["branch"], generation=state["generation"],
                    staged=sorted(staged), unstaged=sorted(unstaged), local_deleted=deleted, errors=errors,
                    dirty=bool(staged or unstaged), branch_moved=branch_head != state["head"], ahead=ahead, behind=behind,
                    sessions=sessions, applies=applies, workspace_schema_key=state.get("schema_key"),
                    schema_key=self.schema.key if self.schema else "", files_root=str(self.root),
                    schema_path=str(self.schema.directory / "index.md") if self.schema else None)

    def require_clean(self) -> None:
        status = self.status()
        if status["dirty"]:
            raise SyncError("dirty_workspace", "commit or stash the affected local layers first", status)
        if status["branch_moved"]:
            raise SyncError("branch_moved", "branch advanced in another workspace", status)

    def introduced(self, entries: dict, selected=None) -> list[str]:
        """States this workspace is recording that it has not accepted before.

        Re-checking an entry the index already holds re-reads and re-lints the
        whole project on every stage, and can only ever reach the same verdict
        unless the schema itself moved. When it did, only what this workspace
        authored is re-checked: an untouched asset is the project's history, and
        its findings under a newer catalog must not stop a commit that never
        touched it. Publication still validates every state it writes.
        """
        indexed = self.history.entries(self.state["index"])
        stale = bool(self.schema) and self.state.get("schema_key") != self.schema.key
        base = self.history.entries(self.state["base"]) if stale else dict()
        wanted = entries.keys() if selected is None else entries.keys() & set(selected)
        return sorted(asset for asset in wanted if entries[asset] != indexed.get(asset) or (stale and entries[asset] != base.get(asset)))

    def accept(self, entries: dict, selected=None, code="candidate_invalid") -> None:
        with interface_tree(self.store, entries):
            self.accept_candidates(entries, selected, code)

    def accept_candidates(self, entries, selected, code):
        for asset in self.introduced(entries, selected):
            findings = validate(self.store.objects.data(entries[asset], "snapshot"), self.schema)
            if findings:
                raise SyncError(code, "recorded semantic state is invalid", dict(asset=asset, diagnostics=findings))

    def stage(self, paths=None, delete=False) -> dict:
        entries, files, _ = capture_files(self, paths, delete)
        self.accept(entries, select(self.root, files, paths))
        self.persist(dict(self.state, index=self.history.tree(entries), files=files))
        self.store.event("stage", workspace_id=self.state["id"], index=self.state["index"])
        return self.status()

    def unstage(self, paths=None) -> dict:
        entries, head = self.history.entries(self.state["index"]), self.history.entries(self.state["head"])
        files = discover(self.root, self.state["files"])
        for asset in select(self.root, files, paths):
            if asset in head:
                entries[asset] = head[asset]
            else:
                entries.pop(asset, None)
        self.persist(dict(self.state, index=self.history.tree(entries)))
        return self.status()

    def commit(self, message: str, all_files=False, paths=None, delete=False, amend=False) -> dict:
        if not message.strip() and not amend:
            raise SyncError("message_required", "commit message is required")
        before = dict(self.state)
        index, files = before["index"], before["files"]
        if all_files:
            entries, files, _ = capture_files(self, paths, delete)
            self.accept(entries)
            index = self.history.tree(entries)
        return self.commit_tree(message, index, files, amend=amend)

    def commit_tree(self, message, tree, files, *, staged=None, amend=False, preview=False):
        before = dict(self.state)
        previous = self.history.commit(before["head"])
        if tree == previous["tree"] and not amend:
            return dict(action="unchanged", commit_id=before["head"])
        parents = [before["head"]]
        if amend:
            self.history.private(before["head"], before["id"])
            self.history.safety(before["id"], before["head"], "amend")
            parents = previous["parents"]
        identifier = self.history.create(tree, parents, message or previous["message"], before["agent_id"], "amend" if amend else "commit",
                                         schema_key=self.schema.key if self.schema else before.get("schema_key"))
        if preview:
            return dict(action="preview", commit_id=identifier)
        after = dict(before, head=identifier, index=staged or tree, files=files)
        with self.store.db.connection(write=True) as connection:
            move_ref(connection, before["branch"], identifier, before["head"], before["id"], "commit")
            self.persist(after, expected=before["generation"], connection=connection)
        self.store.event("commit", workspace_id=before["id"], commit_id=identifier)
        return dict(action="committed", commit_id=identifier, parents=parents, workspace_id=before["id"])

    def projected(self, asset: str, identifier: str, relative: str, indexed: dict, memo: dict) -> bool:
        """The worktree already holds this exact state, verified byte by byte.

        Rendering every asset to decide that nothing moved is what made a pull
        or a publication cost the whole project instead of the part that changed.
        """
        known = memo.get(asset)
        if indexed.get(asset) != identifier or not known or known[2] != identifier:
            return False
        path = confined(self.root, relative)
        return path.is_file() and byte_hash(path.read_bytes()) == known[0]

    def install(self, head: str, index: str | None = None, files_tree: str | None = None, reason="checkout",
                branch: str | None = None, base: str | None = None, projection_id: str | None = None, include=(), project_assets=None,
                file_map=None, authored=None) -> dict:
        from .projection import execute, prepare

        pending = self.store.record("projection", projection_id) if projection_id else None
        if pending:
            execute(self, pending)
            return self.info()
        index = index or self.history.commit(head)["tree"]
        entries = self.history.entries(files_tree or index)
        included = set(self.state["files"]) | set(include) if self.state.get("sparse") else set(entries)
        scope = set(project_assets) if project_assets is not None else None
        selected = dict((asset, identifier) for asset, identifier in entries.items()
                        if asset in included and (scope is None or asset in scope))
        indexed, memo = self.history.entries(self.state["index"]), cache.load(self)
        known_files = dict(self.state["files"], **(file_map or dict()))
        files, texts, taken, sources = dict(), dict(), dict(), dict()
        if scope is not None:
            files = dict((asset, relative) for asset, relative in self.state["files"].items() if asset not in scope)
            taken = dict((relative, asset) for asset, relative in files.items())
        for asset, identifier in selected.items():
            relative = known_files.get(asset) or filename(asset, self.store.objects.data(identifier, "snapshot"))
            if relative in taken:
                raise SyncError("duplicate_asset", "two semantic assets map to the same workspace file", dict(file=relative))
            files[asset], taken[relative] = relative, asset
            if asset in (authored or dict()):
                texts[relative] = authored[asset]
                continue
            if self.projected(asset, identifier, relative, indexed, memo):
                continue
            texts[relative] = text_of(self.store.objects.data(identifier, "snapshot")).encode("utf-8")
            sources[relative] = identifier
        for asset, relative in known_files.items():
            if scope is not None and asset not in scope:
                continue
            if relative not in taken:
                texts[relative] = None
        after = dict(self.state, head=head, index=index, files=files, base=base or self.state["base"], branch=branch or self.state["branch"])
        execute(self, prepare(self, after, texts, reason, projection_id, sources))
        return self.info()


def checkout(store, revision: str, schema=None, branch: str | None = None, agent_id="",
             assets: list[str] | None = None, identifier: str | None = None) -> Workspace:
    history = History(store)
    head = history.resolve(revision)
    workspace_id = identifier or uuid4().hex
    branch = branch or f"refs/heads/agents/{workspace_id}"
    if not branch.startswith("refs/heads/"):
        branch = "refs/heads/" + branch
    current = store.ref(branch)
    if current and current != head:
        raise SyncError("branch_exists", "branch points to a different version")
    entries = history.entries(head)
    files = dict((asset, filename(asset, store.objects.data(snapshot, "snapshot"))) for asset, snapshot in entries.items() if assets is None or asset in assets)
    state = dict(id=workspace_id, agent_id=agent_id, head=head, index=history.commit(head)["tree"], base=head,
                 branch=branch, files=files, sparse=assets is not None, schema_key=schema.key if schema else "", closed=False)
    with store.db.connection(write=True) as connection:
        move_ref(connection, branch, head, current, agent_id, "checkout")
        store.put_record("workspace", workspace_id, state, [head, state["index"]], expected=0, connection=connection)
    workspace = Workspace(store, workspace_id, schema)
    workspace.install(head)
    store.event("checkout", workspace_id=workspace_id, branch=branch, commit_id=head)
    return workspace
