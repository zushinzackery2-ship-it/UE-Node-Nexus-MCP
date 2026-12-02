"""Repository facade for immutable objects and generation-checked metadata."""

from __future__ import annotations

import json
import logging
import os
import time
import uuid
from pathlib import Path
from typing import Any, Iterable

from ...errors import SyncError
from ...transaction.lock import MirrorLock
from .database import Database
from ...storage.io import canonical
from .objects import Objects
from .refs import get_ref, move_ref, reflog
from . import records as record_queries

LOG = logging.getLogger("ue_nexus.collaboration")
# Publication is the one serialized project-wide stage. A bounded wait lets two
# agents overlap by seconds instead of failing; beyond it the holder is reported.
PUBLICATION_WAIT_SECONDS = 30.0


class Store:
    def __init__(self, root: Path, project_file: str = "") -> None:
        # Keep the repository identity used by UE when storage is redirected.
        self.root = Path(os.path.abspath(root.expanduser()))
        self.db = Database(self.root / "index.sqlite")
        self.objects = Objects(self.root / "objects", self.db)
        canonical_project = os.path.normcase(str(Path(project_file).resolve())) if project_file else ""
        try:
            self.project_id = self.identity(canonical_project)
        except BaseException:
            self.db.discard()
            raise

    def identity(self, canonical_project: str) -> str:
        with self.db.connection() as connection:
            metadata = dict(connection.execute("SELECT key, value FROM meta WHERE key IN ('project_id', 'project_file')"))
        if "project_id" in metadata and (not canonical_project or "project_file" in metadata):
            if canonical_project and metadata["project_file"] != canonical_project:
                raise SyncError("project_mismatch", "repository belongs to a different project",
                    dict(expected=metadata["project_file"], actual=canonical_project))
            return metadata["project_id"]
        with self.db.connection(write=True) as connection:
            connection.execute("INSERT OR IGNORE INTO meta VALUES ('project_id', ?)", (str(uuid.uuid4()),))
            row = connection.execute("SELECT value FROM meta WHERE key='project_file'").fetchone()
            if row and canonical_project and row[0] != canonical_project:
                raise SyncError("project_mismatch", "repository belongs to a different project", dict(expected=row[0], actual=canonical_project))
            if canonical_project:
                connection.execute("INSERT OR IGNORE INTO meta VALUES ('project_file', ?)", (canonical_project,))
            return connection.execute("SELECT value FROM meta WHERE key='project_id'").fetchone()[0]

    def lock(self, name: str, timeout: float = 0.0, **holder: Any) -> MirrorLock:
        if not name.replace("-", "").replace("_", "").isalnum():
            raise SyncError("invalid_lock", "invalid lock name")
        return MirrorLock(self.root, lock_file=self.root / "locks" / f"{name}.lock", timeout=timeout,
                          holder=dict(holder, action=name, project_id=self.project_id))

    def snapshot(self, snapshot: dict, schema=None) -> str:
        from ..semantic.schema import bind

        snapshot = bind(self, snapshot, schema)
        return self.objects.put("snapshot", snapshot, snapshot.get("schema_objects", []))

    def ref(self, name: str) -> str | None:
        with self.db.connection() as connection:
            return get_ref(connection, name)

    def move(self, name: str, target: str | None, expected: str | None, actor: str = "", reason: str = "") -> None:
        with self.db.connection(write=True) as connection:
            if target:
                self.objects.require(target, connection)
            move_ref(connection, name, target, expected, actor, reason)
        self.event("ref", ref=name, old=expected, new=target, actor=actor, reason=reason)

    def refs(self, prefix: str = "refs/") -> dict[str, str]:
        with self.db.connection() as connection:
            return dict(connection.execute("SELECT name, target FROM refs WHERE substr(name, 1, ?)=? ORDER BY name", (len(prefix), prefix)))

    def reflog(self, ref: str | None = None, before: int | None = None, limit: int = 50) -> list[dict]:
        with self.db.connection() as connection:
            return reflog(connection, ref, before, limit)

    def record(self, category: str, identifier: str) -> dict | None:
        with self.db.connection() as connection:
            row = connection.execute("SELECT payload, generation FROM records WHERE category=? AND id=?", (category, identifier)).fetchone()
        if row is None:
            return None
        result = json.loads(row[0])
        result["generation"] = row[1]
        return result

    def records(self, category: str, *, workspace_id=None, job_id=None, exclude_status=(), exclude_phase=(), summary=False) -> list[dict]:
        with self.db.connection() as connection:
            return record_queries.query(connection, category, workspace_id=workspace_id, job_id=job_id, exclude_status=exclude_status,
                                        exclude_phase=exclude_phase, summary=summary)

    def put_record(self, category: str, identifier: str, payload: dict, roots: Iterable[str] = (), expected: int | None = None, connection=None) -> int:
        targets = sorted(set(item for item in roots if item))
        if connection is None:
            with self.db.connection(write=True) as transaction:
                return self.put_record(category, identifier, payload, targets, expected, transaction)
        for target in targets:
            self.objects.require(target, connection)
        row = connection.execute("SELECT generation FROM records WHERE category=? AND id=?", (category, identifier)).fetchone()
        actual = row[0] if row else 0
        if expected is not None and expected != actual:
            raise SyncError("stale_state", "metadata generation changed", dict(category=category, id=identifier, expected=expected, actual=actual))
        data = dict(payload)
        data.pop("generation", None)
        connection.execute("INSERT INTO records VALUES (?, ?, ?, ?, ?, ?) ON CONFLICT(category,id) DO UPDATE SET payload=excluded.payload, roots=excluded.roots, generation=excluded.generation, updated=excluded.updated",
                           (category, identifier, canonical(data).decode(), json.dumps(targets), actual + 1, time.time()))
        record_queries.put(connection, category, identifier, data)
        return actual + 1

    def drop_record(self, category: str, identifier: str, expected: int) -> None:
        with self.db.connection(write=True) as connection:
            changed = connection.execute("DELETE FROM records WHERE category=? AND id=? AND generation=?", (category, identifier, expected)).rowcount
            if not changed:
                raise SyncError("stale_state", "record changed or was already removed")

    def event(self, action: str, **payload: Any) -> None:
        payload["project_id"] = self.project_id
        LOG.info("%s %s", action, canonical(payload).decode())
        with self.db.connection(write=True) as connection:
            connection.execute("INSERT INTO events(at, action, payload) VALUES (?, ?, ?)", (time.time(), action, canonical(payload).decode()))
