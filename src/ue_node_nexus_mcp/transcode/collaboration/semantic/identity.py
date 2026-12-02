"""Stable semantic IDs with separate physical bindings and text aliases."""

from __future__ import annotations

from dataclasses import asdict, is_dataclass
from uuid import NAMESPACE_URL, uuid5

from ...text.model import Decl, Section
from ...errors import SyncError
from .contracts import same_contract
from ...scene.identifiers import canonical_key
from ...raw.identity import owned_bindings


def stable_id(key: str) -> str:
    return uuid5(NAMESPACE_URL, "nexus:" + key).hex


def plain(value):
    if is_dataclass(value):
        return plain(asdict(value))
    if isinstance(value, dict):
        return dict((key, plain(item)) for key, item in value.items())
    if isinstance(value, (tuple, list)):
        return [plain(item) for item in value]
    return value


def section_name(section: Section) -> str:
    args = section.args.split("(", 1)[0].strip() if section.name == "function" else section.args
    return f"{section.name}:{args}"


class Identities:
    def __init__(self, previous: dict | None, namespace: str, asset: str) -> None:
        self.previous = previous or dict()
        self.namespace = namespace
        self.asset = asset
        self.bindings = dict()
        self.sections = self.previous.get("semantic", dict()).get("sections", dict())
        self.old_bindings = owned_bindings(self.previous)
        if self.previous.get("semantic", {}).get("kind") == "scene":
            self.old_bindings = {identifier: dict(binding, physical=canonical_key(binding.get("physical", "")))
                                for identifier, binding in self.old_bindings.items()}
        self.by_alias = dict()
        self.by_physical = dict()
        self.by_owner = dict()
        self.section_aliases = dict()
        ambiguous = set()
        for key, section in self.sections.items():
            self.section_aliases[section_name(Section(section["name"], section["args"]))] = key
            for identifier, entity in section["entities"].items():
                self.by_alias[(key, entity["alias"])] = identifier
        for identifier, binding in self.old_bindings.items():
            if binding.get("physical"):
                if binding["physical"] in self.by_physical:
                    ambiguous.add(binding["physical"])
                self.by_physical[binding["physical"]] = identifier
                owner = binding.get("meta", dict()).get("owner")
                if owner:
                    self.by_owner[(owner, binding["physical"])] = identifier
        for physical in ambiguous:
            self.by_physical.pop(physical)

    def matches(self, identifier, decl: Decl, family: str = "") -> bool:
        binding = self.old_bindings.get(identifier, {})
        meta = binding.get("meta", {})
        owner = decl.meta.get("owner")
        if owner and meta.get("owner") and owner != meta["owner"]:
            return False
        physical = canonical_key(str(decl.meta.get("physical") or decl.meta.get("guid") or ""))
        if not physical or binding.get("physical") in (None, "", physical):
            return True
        return family == "niagara_renderer" and (binding.get("physical") == decl.meta.get("legacy_guid")
                                                or physical == meta.get("legacy_guid"))

    def scope(self, section: Section) -> str:
        name = section_name(section)
        return self.section_aliases.get(name, name)

    def entity(self, scope: str, decl: Decl, family: str = "", schema=None) -> tuple[str, dict]:
        physical = canonical_key(str(decl.meta.get("physical") or decl.meta.get("guid") or ""))
        owner = str(decl.meta.get("owner") or "")
        alias_match = self.by_alias.get((scope, decl.id))
        if not self.matches(alias_match, decl, family):
            alias_match = None
        known = self.by_owner.get((owner, physical)) if physical and owner else self.by_physical.get(physical)
        explicit = decl.meta.get("semantic_id")
        if explicit in self.old_bindings and not self.matches(explicit, decl, family):
            explicit = None
        identifier = explicit or known or alias_match
        if identifier is None:
            # Inherited modules and renderers may legally share a physical GUID.
            if physical and owner:
                source = f"physical:{owner}/{physical}"
            else:
                source = "physical:" + physical if physical else f"new:{self.namespace}:{scope}:{decl.id}"
            identifier = stable_id(self.asset + ":" + source)
        if identifier in self.bindings:
            raise SyncError("ambiguous_identity", f"duplicate entity identity {decl.id}")
        old = self.old_bindings.get(identifier, dict())
        previous = self.sections.get(scope, dict()).get("entities", dict()).get(identifier)
        old_metadata = old.get("meta", dict())
        retained = old_metadata if same_contract(decl, previous, family, schema, old_metadata) else dict()
        # Identity survives replacement; reflected defaults and pin metadata
        # describe a class and must be rebuilt for the new declaration.
        metadata = dict(retained, **plain(decl.meta))
        metadata.pop("semantic_id", None)
        binding = dict(physical=physical or old.get("physical", ""), scope=scope, alias=decl.id, meta=metadata)
        self.bindings[identifier] = binding
        return identifier, metadata


def scene_metadata(document, aliases: dict) -> None:
    actor_names = dict((alias, key.split("/")[1]) for key, alias in aliases.items() if key.startswith("actor/"))
    by_alias = dict()
    for key, alias in aliases.items():
        prefix, _, _ = key.rpartition("/")
        by_alias.setdefault((prefix + "/", alias), []).append(key)
    for section in document.sections:
        for decl in section.decls():
            prefix = "actor/"
            if section.name == "components":
                prefix = f"component/{actor_names.get(section.args, '')}/"
            elif section.name == "instances":
                actor, _, component = section.args.partition(".")
                owner = actor_names.get(actor, "")
                candidates = by_alias.get((f"component/{owner}/", component), [])
                component_id = candidates[0].rsplit("/", 1)[-1] if len(candidates) == 1 else ""
                prefix = f"instance/{owner}/{component_id}/"
            matches = by_alias.get((prefix, decl.id), [])
            if len(matches) == 1:
                decl.meta["physical"] = matches[0]
