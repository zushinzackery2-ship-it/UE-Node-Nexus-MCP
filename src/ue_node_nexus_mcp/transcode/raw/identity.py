"""Owner-qualified bookkeeping; native plans always retain the original GUID."""

from collections import Counter


def physical_key(physical: str, owner: str = "") -> str:
    return f"{owner}/{physical}" if owner and physical else physical


def scope_owner(raw: dict, scope: str) -> str:
    section, _, args = scope.partition(":")
    if section not in ("stack", "renderers", "stages"):
        return ""
    emitters = raw.get("niagara", {}).get("emitters", [])
    if raw.get("kind") == "niagara_emitter":
        return str(emitters[0].get("guid", "")) if len(emitters) == 1 else ""
    name = args.split("/", 1)[0] if section == "stack" else args
    matches = [str(item.get("guid", "")) for item in emitters if item.get("name") == name]
    return matches[0] if len(matches) == 1 else ""


def owned_bindings(snapshot: dict) -> dict:
    """Upgrade a description on read, preserving the immutable stored object."""
    result = {}
    for identifier, binding in snapshot.get("bindings", {}).items():
        meta = dict(binding.get("meta", {}))
        if not meta.get("owner"):
            owner = scope_owner(snapshot.get("raw", {}), binding.get("scope", ""))
            if owner:
                meta["owner"] = owner
        result[identifier] = dict(binding, meta=meta)
    return result


def qualify_ids(raw: dict, ids: dict) -> dict:
    """Lift legacy bare GUID keys only when the raw evidence identifies one owner."""
    if raw.get("kind") not in ("niagara_system", "niagara_emitter"):
        return dict(ids)
    rows = []
    for emitter in raw.get("niagara", {}).get("emitters", []):
        owner = str(emitter.get("guid", ""))
        modules = [module for stack in emitter.get("stacks", []) for module in stack.get("modules", [])]
        rows.extend((owner, str(item.get("guid", "")), str(item.get("legacy_guid", "")))
                    for item in [*modules, *emitter.get("renderers", []), *emitter.get("stages", [])])
    counts = Counter(physical for _, guid, legacy in rows for physical in {guid, legacy} if physical)
    owned = {guid for owner, guid, _ in rows if owner}
    result = dict(ids)
    for owner, guid, legacy in rows:
        key = physical_key(guid, owner)
        candidates = [key, physical_key(legacy, owner)]
        candidates.extend(value for value in (guid, legacy) if counts[value] == 1)
        alias = next((ids[value] for value in candidates if value and value in ids), None)
        if alias is not None:
            result[key] = alias
    for _, guid, legacy in rows:
        if guid in owned:
            result.pop(guid, None)
        if legacy:
            result.pop(legacy, None)
    return result


def native_ids(document) -> dict[str, str]:
    return {decl.id: str(decl.meta["guid"]) for _, decl in document.iter_decls() if decl.meta.get("guid")}


def result_ids(raw: dict, document, aliases: dict) -> dict[str, str]:
    """Resolve native alias→GUID results with the actual exported emitter owners."""
    result = {}
    for section, decl in document.iter_decls():
        physical = aliases.get(decl.id)
        if physical:
            owner = scope_owner(raw, f"{section.name}:{section.args}")
            result[physical_key(str(physical), owner)] = decl.id
    return result
