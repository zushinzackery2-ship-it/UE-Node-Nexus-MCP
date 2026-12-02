"""Repeated candidate catalogs reuse signatures while snapshot changes stay authoritative."""

import pytest

from ue_node_nexus_mcp.transcode.blueprint.interfaces import records
from ue_node_nexus_mcp.transcode.collaboration.semantic.interfaces import tree
from ue_node_nexus_mcp.transcode.collaboration.semantic.snapshot import capture
from ue_node_nexus_mcp.transcode.collaboration.store import Store
from ue_node_nexus_mcp.transcode.collaboration.store.objects import Objects
from ue_node_nexus_mcp.transcode.errors import SyncError

OWNER = "/Game/BP_Provider.BP_Provider_C"
HEADER = "nexus: 1\nasset: /Game/BP_Provider\nclass: Blueprint\n"


@pytest.fixture
def store(tmp_path):
    repository = Store(tmp_path / "repository")
    yield repository
    repository.db.discard()


def snapshot(store, name="GetState"):
    return store.objects.put("snapshot", capture(HEADER + f"[function {name}() -> (State: int) {{Pure}}]\n", None, "test", "blueprint"))


def test_new_store_handle_reuses_only_the_same_immutable_signature(store, monkeypatch):
    identifier = snapshot(store)
    entries = {OWNER: identifier}
    with tree(store, entries):
        assert "GetState" in records(OWNER)
    original, reads = Objects.get, []

    def get(self, object_id, kind=None):
        if kind == "snapshot":
            reads.append(object_id)
        return original(self, object_id, kind)

    monkeypatch.setattr(Objects, "get", get)
    reopened = Store(store.root)
    try:
        with tree(reopened, entries):
            assert "GetState" in records(OWNER)
        assert reads == []
        changed = snapshot(store, "GetNextState")
        reads.clear()
        with tree(reopened, {OWNER: changed}):
            assert "GetNextState" in records(OWNER) and "GetState" not in records(OWNER)
        assert reads == [changed]
    finally:
        reopened.db.discard()


def test_corrupted_bytes_under_a_cached_id_are_rejected(store):
    identifier = snapshot(store)
    with tree(store, {OWNER: identifier}):
        assert "GetState" in records(OWNER)
    path = store.objects.path(identifier)
    path.write_text(path.read_text(encoding="utf-8").replace("GetState", "BadState"), encoding="utf-8")
    with pytest.raises(SyncError) as rejected:
        with tree(store, {OWNER: identifier}):
            pass
    assert rejected.value.code == "store_corrupt"


def test_missing_file_under_a_cached_id_retains_the_store_error_contract(store):
    identifier = snapshot(store)
    with tree(store, {OWNER: identifier}):
        assert "GetState" in records(OWNER)
    path = store.objects.path(identifier)
    path.unlink()
    with pytest.raises(SyncError) as rejected:
        with tree(store, {OWNER: identifier}):
            pass
    assert rejected.value.code == "store_corrupt" and rejected.value.details["path"] == str(path)


def test_identical_ids_in_other_repositories_do_not_share_unverified_bytes(store, tmp_path):
    identifier = snapshot(store)
    with tree(store, {OWNER: identifier}):
        assert "GetState" in records(OWNER)
    other = Store(tmp_path / "other")
    try:
        assert snapshot(other) == identifier
        path = other.objects.path(identifier)
        path.write_text(path.read_text(encoding="utf-8").replace("GetState", "BadState"), encoding="utf-8")
        with pytest.raises(SyncError) as rejected:
            with tree(other, {OWNER: identifier}):
                pass
        assert rejected.value.code == "store_corrupt"
    finally:
        other.db.discard()
