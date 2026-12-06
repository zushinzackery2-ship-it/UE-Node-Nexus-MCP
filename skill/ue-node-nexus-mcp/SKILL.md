---
name: ue-node-nexus-mcp
description: Operate the UE Node Nexus MCP bridge to inspect and edit Unreal Editor assets, graphs, levels and diagnostics, and author .nexus assets through ue_sync. Use for UE Node Nexus MCP, UEMCP Bridge, ue_sync, Content_Transcoded, ue_execute, ue_read, ue_capability_get, and MCP-to-Unreal bridge troubleshooting.
---

# UE Node Nexus MCP

Use the editor for engine semantics and the manager for project startup and usage.
Live operation schemas and returned evidence describe the available behavior.

## Everyday paths

- Read with `ue_read(target="level")` or `target="auto", asset_path=...`.
  Data up to 48 KiB comes inline; larger results provide `next_read`.
- Edit assets from `ue_sync("checkout", paths=[...])`, then publish the files with
  `ue_sync("apply", paths=[...])`. Reuse the checkout for later edits.
- Compose level operations with `batch_execute` and previous results such as
  `$steps[0].data.created_ids.0`. A batch accepts up to 100 operations.
- Capture with `viewport_capture(target="level")`. It waits up to 10 seconds for
  a verified PNG, including nonrealtime viewports; follow `next` if still pending.
- Read or sculpt a region with `landscape_height_region_get/set`, specifying the
  edit layer and vertex bounds. Use the affected components and revision in follow-up work.
- Export a saved map copy with `level_snapshot_export`. The result identifies the
  disk version, dependencies, unsaved packages and the independent project path.

## Bind the project

Use the exact task `.uproject` or the configured `--project` / `UE_NEXUS_PROJECT_PATH`.
Inspect the selection with `ue_context_get`; start an authorized project with:

```python
ue_execute("bridge_instance_ensure", dict(
    project_path="D:/UEProjects/Demo/Demo.uproject",
    mode="reuse_or_start", dry_run=False))
```

Follow ensure's `startup.next` until ready. Apply existing authorization when a
memory threshold requires `allow_low_memory=True`; otherwise obtain that decision.
Normal starts use a usable window. Keep it available without activating it.
Use offscreen launch only when the task requests it.

Confirm the physical project with `project_context_get`. Loaded identities from
`bridge_capabilities_get` distinguish source, installation and running versions.
Version 0.7.0 uses contract 4; Guard/Core fingerprints and engine BuildIds must match.
Package updates require a fresh MCP connection; DLL updates require a new editor process.

## Choose an operation and inspect its result

| Tool | Use |
| --- | --- |
| `ue_context_get` | Selected project, groups and relevant guides |
| `ue_capability_get` | One operation's schema or examples |
| `ue_execute` | Typed operation execution |
| `ue_read` | Direct reads and artifact pages |
| `ue_diff_get` | Changes since a diff token |
| `ue_plan_validate` | Payload validation when needed |
| `ue_sync` | Author text, publish, query jobs and resolve conflicts |

Read a schema when the payload is unknown, then reuse it.
Asset content belongs in the returned `.nexus` files. Typed operations cover
level/component work and other capabilities outside that format.
`apply` validates, commits, compiles, checks readback and saves touched packages.
Use `dry_run=True` for a preview; select `workspace_id` when several are active.

Long operations return `job_id` or `task_id` and the next query.
Queued, running and completing states need another observation; use `completed`.
Task IDs retain project, map, steps and saved-package evidence across MCP restarts.
An unknown outcome requires its receipt and current state before replaying a write.

A successful operation proves its stated effect. Runtime acceptance comes from
the task's actual behavior, scoped diagnostics and required image or cold read.
For failures, retain the first producer error, field/asset, instance and receipt path.
Use accepted-field suggestions for invalid payloads.

Finish usage with `bridge_instance_release`. Tasks and publication already hold
their work scopes. Close the editor when the task authorizes it, using the returned
exit confirmation. Installation belongs in the verified Marketplace installer.

## Read details when the task needs them

- [Operations](references/operations.md): payload/response modes, scoped graph
  and scene operations, pagination and batch references.
- [Instances](references/instances.md): startup progress, dialogs, shared usage,
  close blockers and exact instance selection.
- [Publication](references/publication.md): full collaboration, conflicts,
  recovery and history.
- [Capture and validation](references/capture-validation.md): target provenance,
  screenshot receipts and optional isolated validation.
- [Formats](references/formats.md): domain grammar, schema bindings and supported
  Material, Blueprint, Niagara and scene declarations.
- [Diagnostics](references/diagnostics.md): PIE evidence, coverage, runtime
  verification and transport/exit behavior.

Use `workflow_guide_get(category=...)` for current domain recipes and the full
operation catalog. Load the relevant category when doing that work.
