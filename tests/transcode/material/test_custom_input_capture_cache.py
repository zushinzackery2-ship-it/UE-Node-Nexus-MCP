"""The same author file must escape a stale memo after graph-input semantics change."""

from copy import deepcopy
import json
from unittest.mock import patch

from tests.collaboration.semantic.test_kinds import repository
from tests.transcode.material import test_custom_input_replay as fixtures
from ue_node_nexus_mcp.transcode.collaboration.workspace import cache, files
from ue_node_nexus_mcp.transcode.storage.io import digest
from ue_node_nexus_mcp.transcode.text.emitter import emit
from ue_node_nexus_mcp.transcode.text.parser import parse


def test_original_sparse_author_file_is_recaptured_after_codec_upgrade(tmp_path, monkeypatch):
    contract = deepcopy(fixtures.INPUTS)
    contract["element"]["fields"]["Input"].update(
        path="/Script/Engine.ExpressionInput", default="(Expression=None,OutputIndex=0,Mask=0,MaskR=0)")
    monkeypatch.setattr(fixtures, "INPUTS", contract)
    store, _, workspace, snapshots = repository(tmp_path, lambda: fixtures.raw(fixtures.inputs()))
    asset = next(iter(snapshots))
    file = workspace.root / workspace.state["files"][asset]
    document, _ = parse(file.read_text(encoding="utf-8"))
    custom = next(decl for _, decl in document.iter_decls() if decl.type_name.endswith("Custom"))
    custom.args = [("Inputs", '((InputName="Gain"))')]
    file.write_text(emit(document), encoding="utf-8")
    current, _, _ = files.capture_files(workspace)
    memo_path = cache.location(workspace)
    memo = json.loads(memo_path.read_bytes())
    old = deepcopy(store.objects.data(current[asset], "snapshot"))
    entity = next(entity for entity in old["semantic"]["sections"]["graph:"]["entities"].values()
                  if entity["type"].endswith("Custom"))
    entity["args"]["Inputs"]["value"] = fixtures.inputs()
    old["semantic_hash"] = digest(old["semantic"])
    old_id = store.objects.put("snapshot", old)
    memo["format"] = 8
    memo["entries"][asset][2] = old_id
    memo_path.write_text(json.dumps(memo), encoding="utf-8")
    original = file.read_bytes()
    with patch.object(files, "capture", wraps=files.capture) as capture:
        updated, _, _ = files.capture_files(workspace)
        assert capture.call_count == 1
        assert updated[asset] != old_id
        capture.reset_mock()
        assert files.capture_files(workspace)[0] == updated
        assert capture.call_count == 0
    assert file.read_bytes() == original
    assert json.loads(memo_path.read_bytes())["format"] == cache.FORMAT
    new = store.objects.data(updated[asset], "snapshot")
    entity = next(entity for entity in new["semantic"]["sections"]["graph:"]["entities"].values()
                  if entity["type"].endswith("Custom"))
    assert "Input=" not in entity["args"]["Inputs"]["value"]
