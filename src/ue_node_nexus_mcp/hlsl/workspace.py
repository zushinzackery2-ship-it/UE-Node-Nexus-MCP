"""Compile into the existing workspace projection and publication workflow."""

import logging

from .compiler import compile_source
from .syntax import CompileError
from .ownership import comparable, require_recipe
from ..transcode.errors import SyncError
from ..transcode.text.emitter import emit
from ..transcode.text.parser import parse
from ..transcode.storage.io import confined, digest
from ..transcode.storage.paths import object_path, package_name, text_path
from ..transcode.collaboration.semantic.snapshot import capture, text_of
from ..transcode.collaboration.semantic.normalization import normalize_snapshot
from ..transcode.collaboration.semantic.validation import validate
from ..transcode.collaboration.workspace import projection

LOG = logging.getLogger(__name__)


def generate(workspace, paths, options):
    if not paths or len(paths) != 1 or not paths[0].startswith("/Game/"):
        raise SyncError("hlsl_target", "hlsl requires exactly one /Game/ material-function asset path")
    if options.get("proposal_id"):
        raise SyncError("invalid_option", "hlsl previews are recompiled with current workspace checks; execute with dry_run=false")
    source, entry = options.get("source_text"), options.get("entry")
    if not isinstance(source, str) or not isinstance(entry, str) or not entry:
        raise SyncError("hlsl_source_required", "source_text and entry are required strings")
    asset = object_path(paths[0])
    schema = workspace.schema
    try:
        document, result = compile_source(source, entry, package_name(asset), schema.key if schema else "")
    except CompileError as error:
        LOG.info("hlsl_compile_failed asset=%s code=%s line=%s column=%s", asset, error.code, error.line, error.column)
        raise SyncError("hlsl_compile_failed", str(error), dict(asset=asset, diagnostics=[error.diagnostic()])) from error
    relative = text_path(workspace.root, asset, "material_function").relative_to(workspace.root).as_posix()
    path = confined(workspace.root, relative)
    current = None
    history = {**workspace.history.entries(workspace.state["head"]), **workspace.history.entries(workspace.state["index"])}
    if not path.is_file() and asset in history:
        raise SyncError("hlsl_missing_workspace_file", "existing function is absent from the worktree; restore or pull it before regenerating", dict(asset=asset))
    if path.is_file():
        old_text = path.read_text(encoding="utf-8")
        previous_id = workspace.history.entries(workspace.state["head"]).get(asset)
        previous = workspace.store.objects.data(previous_id, "snapshot") if previous_id else None
        current = capture(old_text, previous, "hlsl", "material_function", schema)
        require_recipe(workspace, asset, current)
        old, _ = parse(old_text)
        old_nodes = old.section("graph").decl_map()
        for node in document.section("graph").decls():
            if node.id in old_nodes:
                node.pos = old_nodes[node.id].pos
                node.annotations = old_nodes[node.id].annotations
    text = emit(document)
    candidate = capture(text, current, "hlsl", "material_function", schema)
    candidate = normalize_snapshot(candidate, current, schema)
    findings = validate(candidate, schema)
    if findings:
        raise SyncError("hlsl_graph_invalid", "generated graph does not match this engine's material schema",
                        dict(asset=asset, diagnostics=findings))
    dry_run = options.get("dry_run", False)
    text = text_of(candidate)
    # The caller receives the same canonical document that commit and push
    # consume, including resolved native types, defaults and pin aliases.
    result.update(action="hlsl", asset=asset, dry_run=dry_run, status="preview" if dry_run else "generated",
                  text=text, file=str(path), workspace_id=workspace.state["id"], backend="material_function",
                  semantic_hash=candidate["semantic_hash"], schema_key=candidate["schema_key"],
                  validation=dict(syntax=True, types=True, nexus_semantics=True, engine_schema=bool(schema and schema.available)),
                  changed=current is None or comparable(normalize_snapshot(candidate, current, schema)) != comparable(current))
    if dry_run:
        return result
    snapshot_id = workspace.snapshot(candidate)
    recipe_id = digest(dict(asset=asset, source_text=source, entry=entry, snapshot=snapshot_id))
    if workspace.store.record("hlsl", recipe_id) is None:
        # An immutable recipe is valid independently of projection success.
        # Ownership is recovered only by matching the current semantic graph.
        workspace.store.put_record("hlsl", recipe_id, dict(id=recipe_id, asset=asset, source_text=source,
            entry=entry, snapshot=snapshot_id, status="generated", version=1), [snapshot_id], expected=0)
    after = dict(workspace.state, files=dict(workspace.state["files"], **{asset: relative}))
    journal = projection.prepare(workspace, after, {relative: text.encode("utf-8")}, "hlsl")
    projection.execute(workspace, journal)
    result.update(recipe_id=recipe_id, projection_id=journal["id"],
                  next_actions=["commit", "push"])
    workspace.store.event("hlsl", workspace_id=workspace.state["id"], asset=asset, recipe_id=recipe_id,
                          nodes=result["nodes"], changed=result["changed"])
    LOG.info("hlsl_generated asset=%s recipe=%s nodes=%s changed=%s", asset, recipe_id, result["nodes"], result["changed"])
    return result
