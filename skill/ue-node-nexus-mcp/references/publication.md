## Author and publish assets

Load `workflow_guide_get(category="collaboration")` for the full local protocol.
Use ensure's shared `mirror_root`; an existing UE repository binding takes
precedence. Each workspace gets an independent checkout and files directory.
Schema format 4 keeps checksummed family indexes under each environment and
shares immutable definitions under `.nexus/schema/.objects/`.

1. `ue_sync("checkout", paths=["/Game/MyFolder"])`. Reuse that checkout for later edits.
2. Edit the returned `files_root` / `file_paths`; pass the returned `id` as
   `workspace_id` in later calls. Use file editing tools and the `.nexus` grammar.
3. `ue_sync("apply", paths=["/Game/MyFolder"])` lints, commits, and publishes changes.
   Pass `dry_run=True` to preview. Use a workspace ID when several are active.
4. Inspect per-asset rows and diagnostics. Publication compiles, verifies readback
   and saves touched packages. Read the relevant result when checking behavior.

Editor workflows wait up to 30 seconds by default, then return a durable `job_id`
and `next` call. `background=True` returns immediately; `wait_seconds=0..60`
controls the wait. Use `job_status.completed` and its `next` call; queued/running/completing are nonterminal. Read `job_result` after completion, or request `job_cancel`
through `ue_sync`. Cancellation/deadlines take effect between atomic applies;
completed results and native receipts remain in the repository. A queued push
holds the source commit it accepted. `workspaces` returns lightweight metadata;
use `status(workspace_id=...)` for file changes and pending-record summaries.

New assets use the same grammar beneath `files_root`. Asset and entity deletion
requires `allow_delete=True`; staging a missing file also requires `delete=True`.
Ids identify authored entities; changing an id recreates that entity unless the
format supplies a supported rename annotation. Keep conflict markers out of files.

Publication reports `origin=ue/workspace` and `comparison.before/after` for changes.
`ue_drift_adopted` explains UE changes incorporated into the candidate, including
why its execution plan may be empty. To publish committed text over UE drift, use
`force="local"`; validation and revision guards still apply. Abort an existing
merge session before a fresh forced push.

Ordinary value defaults and omitted defaults represent the same value.
Omitted ExpressionInput members defer to graph connections; explicitly supplied
mask and output-index members remain strict assignments. Canonical
publication preserves float32/float64 precision and reconciles authored aliases,
generated ids and pin names. A writable readback mismatch produces
`apply_result_mismatch` with file/line/field evidence and guarded restoration;
the requested commit remains available to retry.

## Resolve, recover and inspect history

Conflicts return `merge_id`, `conflict_id`, layer and base/ours/theirs values.
`resolve` accepts `conflict_id`, `conflict_ids`, `asset` glob, `conflict_type`,
`layer`, or `all=True`. Use an allowed `choice`; `custom` and `rename` address
one conflict at a time. Large values are represented by a digest; `ours`,
`theirs` and `base` still resolve the stored value.

`continue(merge_id=...)` completes a resolved publication and accepts the push
preview's `proposal_id`. `abort` ends the session while retaining local edits.
`show(revision=...)` returns historical `.nexus` text; show/diff accept asset paths
and current or historical workspace filenames. Use branch/tag, log, blame,
restore/revert, cherry-pick, stash and reflog as documented by the history guide.
Published history is append-only; reverse it with a new revert publication.

`recover` without `apply_id` handles pending records in the repository, including
records belonging to closed workspaces. Choose `resolution`:

- `inspect`: inspect the durable receipt and adopt an already committed result.
- `restore`: restore the guarded checkpoint; this is the default.
- `abandon`: retain current editor state and close the record.

`abort(apply_id=...)` closes the local pending record without contacting UE.
Failed new-asset creation restores prior absence. Readback rejection can restore
only an unpublished result whose recorded memory and files still match.
`recovery_conflict` preserves the user's dirty state and reports what changed.
Restoring an existing package uses UE's native reload to update references,
preserves the checkpoint's unsaved memory and original disk bytes, and resets
the editor undo history as part of the native reload. The receipt records this.
Published receipts require a revert, rather than checkpoint restoration.
