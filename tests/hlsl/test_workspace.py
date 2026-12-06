"""Generation uses recoverable projection and recognizes recorded graph states."""

from copy import deepcopy
from pathlib import Path
import pytest

from ue_node_nexus_mcp.hlsl.workspace import generate
from ue_node_nexus_mcp.transcode.collaboration.store import Store
from ue_node_nexus_mcp.transcode.collaboration.history import History
from ue_node_nexus_mcp.transcode.collaboration.workspace.service import checkout
from ue_node_nexus_mcp.transcode.errors import SyncError
from ue_node_nexus_mcp.transcode.text.parser import parse
from ue_node_nexus_mcp.transcode.text.emitter import emit
from ue_node_nexus_mcp.hlsl.ownership import publication_conflict
from ue_node_nexus_mcp.transcode.collaboration.semantic.snapshot import capture

ASSET = "/Game/MF_Hlsl"
SOURCE = "float Main(float x){return x*2.0;}"


def workspace(tmp_path):
    store = Store(tmp_path / "repo")
    history = History(store)
    tree = history.tree({})
    commit = history.create(tree, [], "initial", "test")
    return checkout(store, commit, None, agent_id="compiler")


def test_preview_generates_no_files_or_recipe(tmp_path):
    ws = workspace(tmp_path)
    result = generate(ws, [ASSET], dict(source_text=SOURCE, entry="Main", dry_run=True))
    assert result["status"] == "preview"
    assert not Path(result["file"]).exists()
    assert not ws.store.records("hlsl")
    assert result["validation"]["nexus_semantics"]
    document, sink = parse(result["text"])
    assert not sink.has_errors
    canonical = capture(result["text"], None, "hlsl", "material_function")
    assert canonical["semantic_hash"] == result["semantic_hash"]


def test_regeneration_preserves_layout_and_rejects_hand_edited_values(tmp_path):
    ws = workspace(tmp_path)
    result = generate(ws, [ASSET], dict(source_text=SOURCE, entry="Main", dry_run=False))
    file = Path(result["file"])
    document, _ = parse(file.read_text())
    node = next(n for n in document.section("graph").decls() if n.type_name == "Constant")
    node.pos = (700, 900)
    file.write_text(emit(document))
    generated = generate(ws, [ASSET], dict(source_text=SOURCE.replace("2.0", "3.0"), entry="Main", dry_run=False))
    updated, _ = parse(file.read_text())
    assert updated.section("graph").decl_map()[node.id].pos == (700, 900)
    changed = next(n for n in updated.section("graph").decls() if n.type_name == "Constant")
    changed.args = [("R", "9")]
    file.write_text(emit(updated))
    before = file.read_bytes()
    with pytest.raises(SyncError, match="outside its HLSL recipe"):
        generate(ws, [ASSET], dict(source_text=SOURCE, entry="Main", dry_run=False))
    assert file.read_bytes() == before
    assert generated["changed"]


def test_historical_recipe_survives_new_checkout_and_missing_file_cannot_take_over(tmp_path):
    ws = workspace(tmp_path)
    created = generate(ws, [ASSET], dict(source_text=SOURCE, entry="Main", dry_run=False))
    ws.commit("generated", all_files=True)
    second = checkout(ws.store, ws.state["head"], None, agent_id="second")
    assert generate(second, [ASSET], dict(source_text=SOURCE, entry="Main"))["changed"] is False
    Path(created["file"]).unlink()
    with pytest.raises(SyncError) as error:
        generate(ws, [ASSET], dict(source_text=SOURCE, entry="Main", dry_run=False))
    assert error.value.code == "hlsl_missing_workspace_file"


def test_remote_hand_edit_is_rejected_even_when_three_way_merge_could_accept_it(tmp_path):
    ws = workspace(tmp_path)
    generated = generate(ws, [ASSET], dict(source_text=SOURCE, entry="Main", dry_run=False))
    recipe = ws.store.record("hlsl", generated["recipe_id"])
    before = ws.store.objects.data(recipe["snapshot"], "snapshot")
    text = Path(generated["file"]).read_text()
    document, _ = parse(text)
    constant = next(node for node in document.section("graph").decls() if node.type_name == "Constant")
    constant.args = [("R", "99")]
    hand = capture(emit(document), before, "hand", "material_function")
    hand_id = ws.store.objects.put("snapshot", hand)
    assert publication_conflict(ws, ASSET + ".MF_Hlsl", recipe["snapshot"], recipe["snapshot"], hand_id, hand_id)["code"] == "hlsl_remote_edit_conflict"
    assert publication_conflict(ws, ASSET + ".MF_Hlsl", recipe["snapshot"], recipe["snapshot"], recipe["snapshot"], recipe["snapshot"]) is None
