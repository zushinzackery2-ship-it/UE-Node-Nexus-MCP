"""Document pair -> :class:`AssetPlan` (kind dispatch + material / MI / generic)."""

from __future__ import annotations

from .blueprint import diff_blueprint
from .common import diff_prop_section
from .graph import diff_graph_section
from .niagara import diff_niagara
from ..material.calls import rebound_calls, rebuild_wired_calls
from ..material.custom_inputs import rewire_inputs
from ..material.instance import parameter_identity
from ..text.model import Document, Section
from ..storage.paths import object_path
from .plan import AssetPlan
from ..raw.simple import INSTANCE_SECTIONS
from ..schema.lock import SchemaLock
from ..text.semantic import values_equal
from ..blueprint.defaults import normalize_member_defaults

FUNCTION_INTERFACE_CLASSES = {"FunctionInput", "FunctionOutput"}


def build_plan(local: Document, base: Document | None, kind: str, ids: dict[str, str] | None = None,
               schema: SchemaLock | None = None) -> AssetPlan:
    """Diff ``local`` (text) against ``base`` (last synced raw); ``base`` None means create.

    ``schema`` resolves class spellings, so a class written as its short name in one
    document and as its full path in the other is not read as a class change.
    """
    plan = AssetPlan(asset_path=object_path(local.header.asset), kind=kind, ids=dict(ids or {}), asset_class=local.header.cls)
    plan.creates_asset = base is None
    if kind == "stub":
        if base is None or _text_equal(local, base) is False:
            plan.error("stub_read_only", "stub files mirror AssetRegistry tags and cannot be pushed", line=1)
        return plan
    if kind in ("material", "material_function"):
        diff_prop_section(local.section("asset"), base.section("asset") if base else None, plan, "set_asset_prop", schema=schema)
        local_graph = local.section("graph") or Section(name="graph")
        base_graph = base.section("graph") if base else None
        diff_graph_section(local_graph, base_graph, plan, kind, schema=schema, rebound=rebound_calls(local_graph, base_graph))
        rebuild_wired_calls(local_graph, plan)
        rewire_inputs(local_graph, plan)
        if kind == "material_function":
            plan.interface_identity_changed = _function_identity_changed(local_graph, base_graph, plan)
            plan.interface_changed = _function_interface_changed(local_graph, base_graph) or plan.interface_identity_changed
    elif kind == "material_instance":
        diff_prop_section(local.section("asset"), base.section("asset") if base else None, plan, "set_asset_prop", schema=schema)
        for name in INSTANCE_SECTIONS:
            current = {section.args: section for section in local.sections if section.name == name}
            previous = {section.args: section for section in base.sections if section.name == name} if base else {}
            for scope in sorted(current.keys() | previous.keys()):
                _diff_instance_params(current.get(scope), previous.get(scope), name, plan, scope)
    elif kind == "asset":
        diff_prop_section(local.section("asset"), base.section("asset") if base else None, plan, "set_asset_prop", schema=schema)
        if local.header.cls.rsplit(".", 1)[-1] == "MaterialParameterCollection":
            plan.interface_changed = any(verb.args.get("name") in ("ScalarParameters", "VectorParameters") for verb in plan.verbs)
    elif kind == "blueprint":
        diff_blueprint(normalize_member_defaults(local), normalize_member_defaults(base) if base else None, plan, schema)
    elif kind in ("niagara_system", "niagara_emitter"):
        diff_niagara(local, base, plan, kind, schema)
    else:
        plan.error("unsupported_kind", f"cannot push kind {kind!r}")
    return plan


def _text_equal(local: Document, base: Document) -> bool:
    from ..text.emitter import emit

    return emit(local) == emit(base)


def _diff_instance_params(local: Section | None, base: Section | None, kind_name: str, plan: AssetPlan, scope: str) -> None:
    identity = parameter_identity(scope)
    local_props = local.prop_map() if local else {}
    base_props = base.prop_map() if base else {}
    for name, prop in local_props.items():
        before = base_props.get(name)
        if before is None or not values_equal(before.value, prop.value, before.type_name or prop.type_name):
            plan.add("mi_set_param", line=prop.line, kind=kind_name, name=name, value=prop.value, **identity)
    for name in base_props:
        if name not in local_props:
            plan.add("mi_clear_param", kind=kind_name, name=name, **identity)


def _function_interface_changed(local: Section, base: Section | None) -> bool:
    """FunctionInput / FunctionOutput set, names, types or order changed."""
    def signature(section: Section | None) -> list[tuple[str, str, str, str]]:
        if section is None:
            return []
        items: list[tuple[str, str, str, str]] = []
        for decl in section.decls():
            class_name = decl.type_name.rsplit(".", 1)[-1].removeprefix("MaterialExpression")
            if class_name in FUNCTION_INTERFACE_CLASSES:
                keyed = decl.keyed()
                items.append((class_name, keyed.get("InputName", keyed.get("OutputName", "")), keyed.get("InputType", ""), keyed.get("SortPriority", "")))
        return sorted(items)

    return signature(local) != signature(base)


def _function_identity_changed(local: Section, base: Section | None, plan: AssetPlan) -> bool:
    interfaces = {decl.id for section in (local, base) if section
                  for decl in section.decls() if decl.type_name.rsplit(".", 1)[-1].removeprefix("MaterialExpression") in FUNCTION_INTERFACE_CLASSES}
    return any(verb.op in ("create_node", "delete_node") and verb.args.get("id") in interfaces for verb in plan.verbs)
