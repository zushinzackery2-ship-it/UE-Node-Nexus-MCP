"""Author identities for Niagara simulation stages and event handlers."""

from .text.model import Decl
from .raw.common import prop_defaults, prop_types, prop_values


EVENT_CLASS = "EventHandler"


def stage_class(type_name: str) -> str:
    if type_name == EVENT_CLASS or type_name.startswith("/"):
        return type_name
    return "/Script/Niagara." + type_name


def stage_kind(type_name: str) -> str:
    return "Event" if type_name == EVENT_CLASS else "Stage"


def extended_group(group: str) -> bool:
    return group.startswith(("Stage:", "Event:"))


def stage_decl(identifier: str, stage: dict, owner: str) -> Decl:
    properties = stage.get("props") or []
    return Decl(
        id=identifier,
        type_name=stage["class"],
        props=[(item["name"], str(item["value"])) for item in properties
               if str(item.get("value", "")) != str(item.get("default", ""))],
        meta=dict(guid=stage["guid"], owner=owner, **{
            "class": stage["class"], "prop_types": prop_types(properties),
            "prop_defaults": prop_defaults(properties), "prop_values": prop_values(properties),
        }),
    )


def diff_stages(local, base, plan):
    """Create identities before their stacks, then set their authored properties."""
    from .diff.common import diff_brace_props

    for section in local.find_sections("stages"):
        before = base.section("stages", section.args) if base else None
        old = before.decl_map() if before else {}
        for index, decl in enumerate(section.decls()):
            previous = old.get(decl.id)
            if previous and stage_class(previous.type_name) != stage_class(decl.type_name):
                plan.error("stage_class_changed", f"{decl.id}: remove the stage before changing its class", decl.line)
                continue
            common = dict(emitter=section.args.strip(), id=decl.id, kind=stage_kind(decl.type_name))
            if previous is None:
                plan.add("ns_stage_add", line=decl.line, **common, **{"class": decl.type_name}, index=index)
                for key, val in decl.prop_values().items():
                    plan.add("ns_stage_set_prop", line=decl.line, **common, name=key, value=val)
            else:
                diff_brace_props(decl, previous, plan, "ns_stage_set_prop", **common)


def move_stages(local, base, plan):
    """Resolve final indices after removed stages no longer occupy their slots."""
    for section in local.find_sections("stages"):
        before = base.section("stages", section.args) if base else None
        for kind in ("Stage", "Event"):
            current_order = [decl.id for decl in section.decls() if stage_kind(decl.type_name) == kind]
            old_order = [decl.id for decl in before.decls() if stage_kind(decl.type_name) == kind] if before else []
            if current_order != old_order:
                for index, identifier in enumerate(current_order):
                    plan.add("ns_stage_move", emitter=section.args.strip(), id=identifier, kind=kind, index=index)


def remove_stages(local, base, plan):
    for section in base.find_sections("stages") if base else []:
        remaining = local.section("stages", section.args)
        keep = remaining.decl_map() if remaining else {}
        if local.header.cls.rsplit(".", 1)[-1] == "NiagaraSystem" and not local.section("emitter", section.args):
            continue
        for decl in section.decls():
            if decl.id not in keep:
                plan.add("ns_stage_remove", emitter=section.args.strip(), id=decl.id, kind=stage_kind(decl.type_name))
