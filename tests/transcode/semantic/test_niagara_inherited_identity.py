"""Inherited Niagara nodes retain NodeGuid inside different emitter owners."""

from copy import deepcopy
from types import SimpleNamespace

import pytest

from tests.transcode.fixtures import niagara_raw
from ue_node_nexus_mcp.transcode.collaboration.apply.planning import unit
from ue_node_nexus_mcp.transcode.collaboration.semantic.decode import to_document
from ue_node_nexus_mcp.transcode.collaboration.semantic.identity import stable_id
from ue_node_nexus_mcp.transcode.collaboration.semantic.normalization import normalize_snapshot
from ue_node_nexus_mcp.transcode.collaboration.semantic.snapshot import capture, from_raw, text_of
from ue_node_nexus_mcp.transcode.raw.codec import document_from_raw
from ue_node_nexus_mcp.transcode.storage.io import digest


def inherited_raw():
    raw = niagara_raw()
    first = raw["niagara"]["emitters"][0]
    first["opaque_stacks"] = []
    second = deepcopy(first)
    second.update(name="Inherited", guid="E-2")
    raw["niagara"]["emitters"].append(second)
    return raw


def owners(snapshot):
    return {(binding["meta"].get("owner"), binding["physical"]): (identifier, binding["alias"])
            for identifier, binding in snapshot["bindings"].items() if binding["physical"]}


def test_inherited_nodes_survive_three_complete_round_trips():
    raw = inherited_raw()
    current = from_raw(raw)
    initial = owners(current)
    assert len(initial) == 8
    assert len({alias for _, alias in initial.values()}) == 8
    workspace = SimpleNamespace(schema=None)
    for _ in range(3):
        authored = capture(text_of(current), current, "author", "niagara_system")
        normalized = normalize_snapshot(authored, current)
        assert normalized["semantic"] == current["semantic"]
        plan = unit(workspace, raw["asset_path"], normalized, current, raw, {})
        assert plan["empty"]
        current = from_raw(raw, normalized)
        assert owners(current) == initial


def test_only_one_inherited_module_is_changed_and_native_ids_stay_raw():
    raw = inherited_raw()
    before = from_raw(raw)
    document = to_document(before)
    target = document.section("stack", "Inherited/ParticleSpawn").decls()[0]
    from ue_node_nexus_mcp.transcode.text.emitter import emit

    target.args = [("Lifetime", "3.0")]
    after = capture(emit(document), before, "author", "niagara_system")
    result = unit(SimpleNamespace(schema=None), raw["asset_path"], after, before, raw, {})
    operations = [{key: value for key, value in operation.items() if key != "line"}
                  for operation in result["payload"]["plan"]]
    assert operations == [dict(op="ns_module_input_set", id=target.id,
        input="Lifetime", value="3", emitter="Inherited", group="ParticleSpawn")]
    assert list(result["payload"]["ids"].values()).count("M-2") == 2
    assert set(result["payload"]["ids"].values()) == {"M-1", "M-2", "M-3", "R-1"}


def test_ownerless_history_keeps_semantic_id_custom_alias_and_original_bytes():
    raw = niagara_raw()
    raw["ids"] = {"M-2": "my_lifetime"}
    old = from_raw(raw)
    scope = "stack:Sparks/ParticleSpawn"
    entities = old["semantic"]["sections"][scope]["entities"]
    identifier = next(iter(entities))
    legacy_id = stable_id(old["semantic"]["header"]["asset"] + ":physical:M-2")
    entities[legacy_id] = entities.pop(identifier)
    old["semantic"]["sections"][scope]["order"] = [legacy_id]
    old["bindings"][legacy_id] = old["bindings"].pop(identifier)
    old["locations"][legacy_id] = old["locations"].pop(identifier)
    old["bindings"][legacy_id]["meta"].pop("owner", None)
    old["semantic_hash"] = digest(old["semantic"])
    preserved = deepcopy(old)
    new = from_raw(raw, old)
    assert owners(new)[("E-1", "M-2")] == (legacy_id, "my_lifetime")
    assert normalize_snapshot(old, new)["semantic"] == new["semantic"]
    assert old == preserved


@pytest.mark.parametrize("change", ["reorder", "remove", "replace", "rename"])
def test_emitter_changes_preserve_only_the_same_owner(change):
    raw = inherited_raw()
    old = from_raw(raw)
    before = owners(old)
    emitters = raw["niagara"]["emitters"]
    if change == "reorder":
        emitters.reverse()
    elif change == "remove":
        emitters.pop(0)
    elif change == "replace":
        emitters[0]["guid"] = "E-3"
    else:
        emitters[0]["name"] = "Renamed"
    new = from_raw(raw, old)
    for key, identity in owners(new).items():
        if key in before:
            assert identity == before[key]
        else:
            assert identity[0] not in {value[0] for value in before.values()}
    if change == "replace":
        normalized = normalize_snapshot(new, old)
        assert owners(normalized) == owners(new)


def test_raw_allocator_keeps_all_inherited_owner_bindings():
    raw = inherited_raw()
    _, ids, order = document_from_raw(raw)
    assert len(ids) == len(set(ids.values())) == 8
    _, repeated, repeated_order = document_from_raw(raw, ids, order)
    assert repeated == ids and repeated_order == order
