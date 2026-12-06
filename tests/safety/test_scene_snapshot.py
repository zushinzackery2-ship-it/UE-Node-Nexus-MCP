"""Saved maps stay coherent across handoff and concurrent saves."""

from pathlib import Path

import pytest

from ue_node_nexus_mcp.instances.errors import InstanceError
from ue_node_nexus_mcp.safety.scene_snapshot.service import export


@pytest.fixture
def scene(tmp_path):
    source = tmp_path / "source"
    project = source / "Demo.uproject"
    path = source / "Content/Map.umap"
    path.parent.mkdir(parents=True)
    project.write_text("{}", encoding="utf-8")
    path.write_bytes(b"saved map version")
    return project, path


def response(project, extra=None):
    rows = [dict(package="/Game/Map", files=["Content/Map.umap"], unsaved_in_editor=True)]
    if extra:
        rows.append(dict(package="/Game/__ExternalActors__/Map/New", files=[extra]))
    return dict(ok=True, data=dict(project_file_path=str(project), map_path="/Game/Map", packages=rows))


def test_handoff_receipt_names_saved_copy_and_dirty_source(scene, tmp_path):
    project, path = scene
    target = tmp_path / "review"
    report = export(lambda *_: response(project), "/Game/Map", str(target), "full")
    assert Path(report["project_path"]).is_file()
    assert Path(report["manifest_path"]).is_file()
    assert report["unsaved_in_editor"] == ["/Game/Map"]
    assert (target / path.relative_to(project.parent)).read_bytes() == path.read_bytes()
    assert report["dependencies"][0]["sha256"] == report["saved_version"]["sha256"]


@pytest.mark.parametrize("membership", [False, True])
def test_concurrent_save_detects_replaced_file_or_new_external_actor(scene, tmp_path, membership):
    project, path = scene
    target = tmp_path / "review"
    calls = []

    def call(*_):
        calls.append(None)
        if len(calls) == 1:
            return response(project)
        if membership:
            relative = "Content/__ExternalActors__/Map/New.uasset"
            extra = project.parent / relative
            extra.parent.mkdir(parents=True)
            extra.write_bytes(b"new actor")
            return response(project, relative)
        path.write_bytes(b"newly saved map version")
        return response(project)

    with pytest.raises(InstanceError) as error:
        export(call, "/Game/Map", str(target), "full")
    assert error.value.code == "snapshot_source_changed"
    assert error.value.details["changed_files"]
    assert not target.exists()
