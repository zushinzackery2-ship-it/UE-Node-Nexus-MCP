"""Job settlement reads its durable write set independently of unrelated history."""

import json
import sqlite3
import threading
from concurrent.futures import ThreadPoolExecutor
from types import SimpleNamespace

import pytest

from ue_node_nexus_mcp.transcode.collaboration.jobs.results import reconcile_result
from ue_node_nexus_mcp.transcode.collaboration.store import Store


@pytest.fixture
def history(tmp_path):
    store = Store(tmp_path / "repository")
    for index in range(8):
        store.put_record("apply", f"unrelated-{index}", dict(
            id=f"unrelated-{index}", job_id="other-job", phase="completed",
            asset=f"/Game/Other{index}.Other{index}", published="other-commit", padding="x" * 1000000))
    yield store
    store.db.discard()


def decoded_history(monkeypatch):
    original, decoded = json.loads, []

    def load(payload, *args, **kwargs):
        if isinstance(payload, str) and '"padding"' in payload:
            decoded.append(len(payload))
        return original(payload, *args, **kwargs)

    monkeypatch.setattr(json, "loads", load)
    return decoded


@pytest.mark.parametrize("operation", ["pull", "preview", "push", "continue", "recover"])
def test_zero_write_job_never_decodes_unrelated_apply_history(history, monkeypatch, operation):
    history.put_record("sync_job", "job", dict(id="job", operation=operation, planned_assets=[]))
    decoded = decoded_history(monkeypatch)
    result = reconcile_result(history, "job", dict(status="unchanged", error_count=0))
    assert decoded == [], f"decoded {sum(decoded)} bytes of unrelated apply history"
    assert result["status"] == "unchanged" and result["error_count"] == 0
    if operation in ("push", "continue", "recover"):
        assert result["applied"] == 0 and result["pending_transactions"] == []


@pytest.mark.parametrize("status", ["published", "cancelled", "failed", "interrupted"])
def test_settlement_decodes_only_its_committed_receipt(history, monkeypatch, status):
    history.put_record("sync_job", "job", dict(id="job", operation="push", planned_assets=["/Game/A.A", "/Game/B.B"]))
    history.put_record("apply", "done", dict(id="done", job_id="job", phase="completed", asset="/Game/A.A",
        published="commit", consume=False, safety_validation=dict(validation_id="verified"),
        request=dict(delete_asset=True), padding="receipt"))
    decoded = decoded_history(monkeypatch)
    result = reconcile_result(history, "job", dict(status=status, error_count=0))
    assert len(decoded) == 1 and decoded[0] < 1000, decoded
    assert result["applied"] == 1 and result["completed_assets"] == ["/Game/A.A"]
    assert result["unapplied_assets"] == ["/Game/B.B"]
    assert result["rows"] == [dict(asset="/Game/A.A", action="pushed", apply_id="done", commit_id="commit",
        caller_refresh=True, deleted=True, safety_validation=dict(validation_id="verified"))]
    assert result["status"] == ("published" if status == "published" else "partial")


@pytest.mark.parametrize("phase", ["applying", "ue_committed", "recovery_required", "result_rejected"])
def test_pending_receipt_retains_recovery_state_without_reading_other_jobs(history, monkeypatch, phase):
    history.put_record("sync_job", "job", dict(id="job", operation="recover", planned_assets=["/Game/A.A"]))
    history.put_record("apply", "pending", dict(id="pending", job_id="job", phase=phase, asset="/Game/A.A"))
    decoded = decoded_history(monkeypatch)
    result = reconcile_result(history, "job", dict(status="published", error_count=0))
    assert decoded == []
    assert result["status"] == "failed" and result["error"]["code"] == "recovery_required"
    assert result["pending_transactions"] == [dict(apply_id="pending", asset="/Game/A.A", phase=phase)]


def test_record_job_index_tracks_owner_updates_and_summary_reads(history, monkeypatch):
    history.put_record("apply", "owned", dict(id="owned", job_id="first", phase="applying", padding="receipt"))
    decoded = decoded_history(monkeypatch)
    rows = history.records("apply", job_id="first", summary=True)
    assert [row["id"] for row in rows] == ["owned"]
    assert rows[0]["job_id"] == "first" and "padding" not in rows[0]
    history.put_record("apply", "owned", dict(id="owned", job_id="second", phase="completed"), expected=rows[0]["generation"])
    assert history.records("apply", job_id="first", summary=True) == []
    assert [row["id"] for row in history.records("apply", job_id="second")] == ["owned"]
    assert decoded == []


def downgrade_to_v2(history):
    with history.db.connection(write=True) as connection:
        connection.execute("ALTER TABLE record_metadata RENAME TO legacy_metadata")
        connection.execute("CREATE TABLE record_metadata (category TEXT NOT NULL, id TEXT NOT NULL, "
            "workspace_id TEXT NOT NULL, status TEXT NOT NULL, phase TEXT NOT NULL, summary TEXT NOT NULL, "
            "PRIMARY KEY(category, id), FOREIGN KEY(category, id) REFERENCES records(category, id) ON DELETE CASCADE)")
        connection.execute("INSERT INTO record_metadata SELECT category, id, workspace_id, status, phase, summary FROM legacy_metadata")
        connection.execute("DROP TABLE legacy_metadata")
        connection.execute("PRAGMA user_version=2")
        before = list(connection.execute("SELECT id, generation, updated FROM records ORDER BY id"))
    history.db.discard()
    return before


def test_v2_job_owners_are_backfilled_once_without_changing_records(history):
    before = downgrade_to_v2(history)
    upgraded = Store(history.root)
    try:
        rows = upgraded.records("apply", job_id="other-job", summary=True)
        assert len(rows) == 8 and all(row["job_id"] == "other-job" for row in rows)
        with upgraded.db.connection() as connection:
            assert connection.execute("PRAGMA user_version").fetchone()[0] == 3
            assert list(connection.execute("SELECT id, generation, updated FROM records ORDER BY id")) == before
            plan = " ".join(row[3] for row in connection.execute(
                "EXPLAIN QUERY PLAN SELECT id FROM record_metadata WHERE category='apply' AND job_id='other-job'"))
            assert "record_metadata_job" in plan, plan
    finally:
        upgraded.db.discard()


def test_concurrent_v2_openers_recheck_the_format_under_the_migration_lock(history, monkeypatch):
    before = downgrade_to_v2(history)
    barrier = threading.Barrier(2)
    connect = sqlite3.connect

    class OpeningConnection(sqlite3.Connection):
        def execute(self, sql, parameters=()):
            cursor = super().execute(sql, parameters)
            if sql == "PRAGMA user_version" and not self.in_transaction:
                row = cursor.fetchone()
                barrier.wait(timeout=5)
                return SimpleNamespace(fetchone=lambda: row)
            return cursor

    monkeypatch.setattr(sqlite3, "connect", lambda *args, **kwargs: connect(*args, factory=OpeningConnection, **kwargs))

    def open_repository():
        store = Store(history.root)
        try:
            with store.db.connection() as connection:
                assert list(connection.execute("SELECT id, generation, updated FROM records ORDER BY id")) == before
            return len(store.records("apply", job_id="other-job", summary=True))
        finally:
            store.db.discard()

    with ThreadPoolExecutor(max_workers=2) as pool:
        results = list(pool.map(lambda _: open_repository(), range(2)))
    assert results == [8, 8]
