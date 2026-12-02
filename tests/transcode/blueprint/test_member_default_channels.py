"""Both legal own-variable default spellings share one state and strict readback."""

from copy import deepcopy

import pytest

from tests.support.semantics import receipt_workspace
from ue_node_nexus_mcp.transcode.blueprint.defaults import normalize_member_defaults
from ue_node_nexus_mcp.transcode.collaboration.apply.transactions import actual_snapshot
from ue_node_nexus_mcp.transcode.collaboration.semantic.snapshot import capture, from_raw, text_of
from ue_node_nexus_mcp.transcode.diff.service import build_plan
from ue_node_nexus_mcp.transcode.errors import SyncError
from ue_node_nexus_mcp.transcode.text.emitter import emit
from ue_node_nexus_mcp.transcode.text.model import Prop
from ue_node_nexus_mcp.transcode.text.parser import parse


def raw(default="41"):
    return dict(raw_version=1, asset_path="/Game/BP_Test.BP_Test", kind="blueprint", schema_key="key",
                class_short="Blueprint", props=[], blueprint=dict(parent_class="/Script/Engine.ActorComponent",
                variables=[dict(name="CurrentState", type=dict(category="int"), default=default, flags=[])], defaults=[], graphs=[]))


def spellings():
    prior = from_raw(raw())
    inline, sink = parse(text_of(prior))
    assert not sink.has_errors
    separate = deepcopy(inline)
    separate.section("variables").decls()[0].default = None
    separate.ensure_section("defaults").entries.append(Prop("CurrentState", "41"))
    return prior, inline, separate


def test_own_default_spellings_share_native_semantics_and_a_zero_write_plan():
    prior, inline, separate = spellings()
    snapshots = [capture(emit(document), prior, "workspace", "blueprint") for document in (inline, separate)]
    assert snapshots[0]["semantic"] == snapshots[1]["semantic"] == prior["semantic"]
    assert snapshots[0]["semantic_hash"] == snapshots[1]["semantic_hash"] == prior["semantic_hash"]
    assert not build_plan(inline, separate, "blueprint").verbs
    assert not build_plan(separate, inline, "blueprint").verbs
    normalized = normalize_member_defaults(separate)
    assert normalized.section("defaults") is None
    assert emit(normalize_member_defaults(normalized)) == emit(normalized)
    assert separate.section("defaults") is not None


def test_only_own_defaults_move_and_the_default_block_keeps_its_final_value():
    _, inline, _ = spellings()
    inline.ensure_section("defaults").entries.extend([Prop("CurrentState", "67"), Prop("bAutoActivate", "true")])
    normalized = normalize_member_defaults(inline)
    assert normalized.section("variables").decls()[0].default == "67"
    assert list(normalized.section("defaults").prop_map()) == ["bAutoActivate"]


def test_duplicate_own_default_writes_still_fail():
    _, _, separate = spellings()
    separate.section("defaults").entries.append(Prop("CurrentState", "67"))
    with pytest.raises(SyncError, match="defaults"):
        normalize_member_defaults(separate)


@pytest.mark.parametrize("actual", ["41", "0"])
def test_own_default_public_verb_reads_the_real_native_variable(tmp_path, actual):
    workspace, commit, asset = receipt_workspace(tmp_path, from_raw(raw()))
    record = dict(id="apply", asset=asset, candidate=commit,
                  request=dict(plan=[dict(op="bp_variable_add", name="CurrentState", default="41"),
                                     dict(op="bp_default_set", name="CurrentState", value="41")]), receipt=dict(after=raw(actual)))
    if actual == "41":
        assert actual_snapshot(workspace, record)["raw"]["blueprint"]["variables"][0]["default"] == "41"
    else:
        with pytest.raises(SyncError, match="readback differs"):
            actual_snapshot(workspace, record)
