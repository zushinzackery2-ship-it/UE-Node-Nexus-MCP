"""Lint the selected worktree snapshots using typed diagnostics and cached schema."""

from __future__ import annotations

from pathlib import Path

from ...lint.service import lint_document
from ...diff.service import build_plan
from ...interfaces import documents
from ...text.parser import parse
from ...storage.paths import display_path, iter_text_files, parse_text_path
from ...sync.files import read_text
from ...errors import Diagnostic, SyncError
from ..semantic.decode import to_document
from ..semantic.interfaces import tree as interface_tree
from .files import capture_files


def report(rows: list[dict], diagnostics: list, **extra) -> dict:
    return dict(rows=rows, diagnostics=[item.format() for item in diagnostics],
                ok_files=sum(1 for row in rows if row["errors"] == 0),
                error_count=sum(item.severity == "error" for item in diagnostics),
                warning_count=sum(item.severity == "warning" for item in diagnostics), **extra)


def lint(workspace, paths, delete=False) -> dict:
    """Check the selected files; ``delete`` reads registered deletions like stage does.

    A registered deletion has left the index, so it is skipped rather than
    reported again; an unregistered missing file still raises ``local-deleted``
    unless ``delete`` reads it as one more registered deletion.
    """
    try:
        entries, files, selected = capture_files(workspace, paths, delete)
    except SyncError as error:
        # Scene structure is validated while its aliases are captured; lint
        # reports that failure instead of turning the whole selection into a
        # transport error. Other collection failures keep their original code.
        if not error.code.startswith(("invalid_scene", "unknown_scene", "duplicate_scene")):
            raise
        diagnostic = Diagnostic("error", error.code, str(error), error.details.get("file"), error.details.get("line"))
        return report([], [diagnostic], action="lint")
    present = [asset for asset in selected if asset in entries]
    candidates = [workspace.store.objects.data(entries[asset], "snapshot") for asset in present]
    # The catalog is the tree the commit of this selection would record, not only
    # the files just read: a provider that lives in the index still owns the pins
    # its callers are checked against. Lint and commit must reach one verdict.
    with interface_tree(workspace.store, entries):
        return lint_candidates(workspace, present, files, candidates)


def lint_candidates(workspace, selected, files, candidates):
    diagnostics, rows = [], []
    baseline = workspace.history.entries(workspace.state["base"])
    required = {}
    for asset, snapshot in zip(selected, candidates):
        sink = lint_document(to_document(snapshot), snapshot["semantic"]["kind"], workspace.schema,
                             file=files[asset], current_key=workspace.schema.key if workspace.schema else None)
        diagnostics.extend(sink.items)
        row = dict(asset=asset, file=files[asset], errors=len(sink.errors()), warnings=len(sink.items) - len(sink.errors()))
        if not sink.has_errors and snapshot["semantic"]["kind"] != "scene":
            previous = workspace.store.objects.data(baseline[asset], "snapshot") if asset in baseline else None
            plan = build_plan(to_document(snapshot), to_document(previous) if previous else None,
                              snapshot["semantic"]["kind"], schema=workspace.schema)
            removals = plan.risky()
            if removals:
                required["allow_delete"] = True
                row.update(required_options=dict(allow_delete=True), removals=[verb.to_payload() for verb in removals])
        rows.append(row)
    return report(rows, diagnostics, required_options=required)


def lint_root(context, files_root: str, paths: list[str] | None = None) -> dict:
    """Lint mirror files in a directory no workspace has to own.

    Offline validation is the one thing that needs neither an editor nor a
    registered mirror: a hand-prepared tree of ``.nexus`` files is checkable
    against the cached schema exactly as a worktree is.
    """
    root = Path(files_root).expanduser()
    if not root.is_dir():
        raise SyncError("invalid_option", "files_root must be an existing directory", dict(files_root=str(root)))
    wanted = set(paths or ())
    skipped = []
    candidates = []
    for file in iter_text_files(root):
        parsed = parse_text_path(root, file)
        label = display_path(root, file)
        if parsed is None:
            skipped.append(label)
            continue
        asset, kind = parsed
        if wanted and not (label in wanted or asset in wanted):
            continue
        document, sink = parse(read_text(file) or "", file=label)
        candidates.append((asset, kind, label, document, sink))
    with documents((kind, document) for _, kind, _, document, sink in candidates if not sink.has_errors):
        return lint_root_candidates(context, root, candidates, skipped)


def lint_root_candidates(context, root, candidates, skipped):
    diagnostics, rows = [], []
    for asset, kind, label, document, sink in candidates:
        if not sink.has_errors:
            sink.extend(lint_document(document, kind, context.schema, label, context.schema_key or None))
        diagnostics.extend(sink.items)
        rows.append(dict(asset=asset, kind=kind, file=label, errors=len(sink.errors()), warnings=len(sink.items) - len(sink.errors())))
    return report(rows, diagnostics, action="lint", files_root=str(root), skipped=skipped,
                  schema_available=bool(context.schema and context.schema.available))
