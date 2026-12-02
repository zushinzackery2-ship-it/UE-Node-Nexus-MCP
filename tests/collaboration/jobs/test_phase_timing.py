"""Actual workflow phases stay observable through job settlement and reload."""

import pytest

from ue_node_nexus_mcp.transcode.collaboration.jobs import service, state
from ue_node_nexus_mcp.transcode.errors import SyncError
from .test_jobs import commit, finish, project as project, submit


def test_publication_exposes_observation_merge_and_settlement_timings(project):
    commit(project)
    result = finish(project, submit(project))
    expected = {"observe", "merge", "receipt_reconcile", "history_serialization"}
    assert expected <= result["stage_timings"].keys()
    assert all(result["stage_timings"][stage] >= 0 for stage in expected)
    status = service.observe(project[4], "job_status", dict(job_id=result["job_id"]))
    assert status["stage_timings"] == result["stage_timings"]
    with project[4].db.connection() as connection:
        assert len(list(connection.execute("SELECT 1 FROM events WHERE action='sync_job_phase'"))) >= len(expected)


def test_nested_phase_restores_observation_progress_and_records_failure(project):
    store = project[4]
    job = service.create(store, "pull", None, dict(project[2]))
    with state.active(store, job["id"]), state.timed("observe"):
        before = store.record("sync_job", job["id"])
        assert before["stage"] == "observe" and before["phase_started_at"] is not None
        with pytest.raises(SyncError, match="observed failure"):
            with state.timed("merge"):
                assert store.record("sync_job", job["id"])["stage"] == "merge"
                raise SyncError("test_failure", "observed failure")
        restored = store.record("sync_job", job["id"])
        assert restored["stage"] == "observe" and restored["phase_started_at"] == before["phase_started_at"]
    result = store.record("sync_job", job["id"])
    assert result["stage"] == "running" and set(result["stage_timings"]) == {"observe", "merge"}


def test_settlement_timing_preserves_a_cancelled_job_instead_of_stopping_reconciliation(project):
    store = project[4]
    job = service.create(store, "push", None, dict(project[2]))
    state.update(store, job["id"], cancel_requested=True)
    with state.timed("receipt_reconcile", store, job["id"]):
        service.reconcile_result(store, job["id"], dict(status="cancelled"))
    assert store.record("sync_job", job["id"])["stage_timings"]["receipt_reconcile"] >= 0
