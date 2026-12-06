"""A fresh editor context replaces redundant capability and root requests."""

from ue_node_nexus_mcp.transcode.sync.project import ensure_root_registered, resolve_context


def test_published_editor_binding_avoids_repeat_hops(tmp_path):
    repository = tmp_path / "Fixture/.nexus/collaboration"
    calls = []
    binding = dict(root=str(tmp_path), collaboration_root=str(repository), project_id="project-a",
                   collaboration_version=1, editor_epoch="editor-a")

    def bridge(operation, payload):
        calls.append((operation, payload))
        if operation == "project_context_get":
            return dict(ok=True, data=dict(project_name="Fixture", schema_key="5.8-a", engine_version="5.8.4",
                                           mirror_binding=binding))
        assert operation == "transcode_root_set"
        return dict(ok=True, data=binding)

    context = resolve_context(bridge, env=dict(UE_NEXUS_TRANSCODE_DIR=str(tmp_path)))
    assert context.schema_key == "5.8-a"
    assert ensure_root_registered(bridge, context)["root"] == str(tmp_path)
    assert ensure_root_registered(bridge, context, repository, "project-a")["editor_epoch"] == "editor-a"
    assert [operation for operation, _ in calls] == ["project_context_get"]

    ensure_root_registered(bridge, context, repository, "project-b")
    assert calls[-1] == ("transcode_root_set", dict(root=str(tmp_path), collaboration_root=str(repository), project_id="project-b"))
