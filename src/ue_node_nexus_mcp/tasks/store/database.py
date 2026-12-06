"""SQLite locations and transactional access for task receipts."""

from contextlib import closing, contextmanager
import json
from pathlib import Path
import sqlite3

from ...instances.identity.paths import runtime_root


def project_database(project_path: str) -> Path:
    return Path(project_path).resolve().parent / "Saved/Nexus/Tasks/tasks.sqlite"


@contextmanager
def connect(path: Path, *, write=False, index=False):
    if write:
        path.parent.mkdir(parents=True, exist_ok=True)
        target = str(path)
    else:
        target = path.resolve().as_uri() + "?mode=ro"
    with closing(sqlite3.connect(target, uri=not write, timeout=5.0)) as connection:
        if write:
            connection.execute("PRAGMA journal_mode=WAL")
            connection.execute("PRAGMA synchronous=FULL")
        with connection:
            if write and index:
                connection.execute("CREATE TABLE IF NOT EXISTS task_index "
                                   "(task_id TEXT PRIMARY KEY, project_path TEXT NOT NULL, store_path TEXT NOT NULL)")
            elif write:
                connection.execute("CREATE TABLE IF NOT EXISTS tasks (task_id TEXT PRIMARY KEY, receipt TEXT NOT NULL)")
            yield connection


def index_receipt(task_id: str, project_path: str, path: Path):
    with connect(runtime_root() / "task_index.sqlite", write=True, index=True) as conn:
        conn.execute("INSERT INTO task_index VALUES (?, ?, ?)", (task_id, project_path, str(path)))


def lookup(task_id: str) -> Path | None:
    index = runtime_root() / "task_index.sqlite"
    if not index.is_file():
        return None
    with connect(index) as conn:
        row = conn.execute("SELECT store_path FROM task_index WHERE task_id=?", (task_id,)).fetchone()
    return Path(row[0]) if row else None


def save(path: Path, receipt: dict):
    with connect(path, write=True) as conn:
        conn.execute("INSERT INTO tasks VALUES (?, ?) ON CONFLICT(task_id) DO UPDATE SET receipt=excluded.receipt",
                     (receipt["task_id"], json.dumps(receipt, ensure_ascii=False, separators=(",", ":"))))


def load(path: Path, task_id: str) -> dict | None:
    if not path.is_file():
        return None
    with connect(path) as conn:
        row = conn.execute("SELECT receipt FROM tasks WHERE task_id=?", (task_id,)).fetchone()
    return json.loads(row[0]) if row else None
