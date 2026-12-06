"""Immutable recipe ownership across workspaces, history and UE observation."""

from copy import deepcopy

from ..transcode.errors import SyncError
from ..transcode.collaboration.semantic.normalization import normalize_snapshot


def comparable(snapshot):
    state = deepcopy(snapshot["semantic"])
    state["header"].pop("schema", None)
    for section in state["sections"].values():
        for entity in section["entities"].values():
            entity.pop("position", None)
            entity.pop("annotations", None)
    return state


def same_graph(left, right, schema):
    if left is None or right is None:
        return left is right
    return comparable(normalize_snapshot(left, right, schema)) == comparable(right)


def find_recipe(workspace, asset, current):
    if current is None or current["semantic"]["kind"] != "material_function":
        return None
    candidates = [item for item in workspace.store.records("hlsl", summary=True) if item.get("asset") == asset]
    for summary in reversed(candidates):
        recipe = workspace.store.record("hlsl", summary["id"])
        baseline = workspace.store.objects.data(recipe["snapshot"], "snapshot")
        if same_graph(baseline, current, workspace.schema):
            return recipe
    return None


def require_recipe(workspace, asset, current):
    recipe = find_recipe(workspace, asset, current)
    if recipe is None:
        raise SyncError("hlsl_manual_edit_conflict", "generated function contains changes outside its HLSL recipe; preserve them or restore a recorded revision before regenerating",
                        dict(asset=asset))
    return recipe


def publication_conflict(workspace, asset, ours_id, base_id, current_id, candidate_id):
    def snapshot(identifier):
        return workspace.store.objects.data(identifier, "snapshot") if identifier else None

    ours = snapshot(ours_id)
    if find_recipe(workspace, asset, ours) is None:
        return None
    current, baseline = snapshot(current_id), snapshot(base_id)
    if same_graph(current, ours, workspace.schema):
        return None
    if not same_graph(current, baseline, workspace.schema) or not same_graph(snapshot(candidate_id), ours, workspace.schema):
        return dict(code="hlsl_remote_edit_conflict",
                    message="UE changed the generated function since the submitted source's base; pull and reconcile the graph before regenerating",
                    details=dict(asset=asset))
    return None
