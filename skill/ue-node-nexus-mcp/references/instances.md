## Connect and finish

Use the exact `.uproject` from the task or `--project` / `UE_NEXUS_PROJECT_PATH`.
Context queries inspect the selection. To start an authorized project, call once:

```python
ue_execute("bridge_instance_ensure", dict(
    project_path="D:/UEProjects/Demo/Demo.uproject",
    mode="reuse_or_start", dry_run=False))
```

The default launch profile is `interactive`; all new instances open usable
windows. Use `-RenderOffscreen`, `--offscreen`, or an equivalent hidden launch
only when the user explicitly requests it for this task. Background work does
not authorize an invisible editor: keep the normal window available without
bringing it to the foreground. This rule also applies to project QA scripts and
direct process launches; inspect their arguments before running them.
Normal managed launches use
`UnrealEditor.exe` windows, using `d3d12` (default) or `d3d11`. Supply `engine_path` when EngineAssociation cannot
resolve the installed engine. The default mode is `reuse_only`. Use `dry_run=True` for a preview.
An executed ensure is held while the editor starts (`wait_seconds`, default 45)
and returns `startup.outcome`: `ready`; `waiting_for_user` with `blocking_dialog`,
which you show to the user and then call ensure again; or `starting`, which you
repeat as `startup.next` says. Callers share the existing launch.
A start refused for memory returns `capacity_exceeded` naming `allow_low_memory`.
Use `allow_low_memory=True` when the task already authorizes starting below the
requirement; otherwise obtain that authorization. The startup slot still applies.

Confirm the selected project with `project_context_get` and loaded modules with
`bridge_capabilities_get`. Version 0.7.0 uses contract 4; engine BuildIds must
match, and Guard/Core must share a source fingerprint. A running process keeps
the build it loaded until it restarts.

Engine-wide installs use `Engine/Plugins/Marketplace` so Launcher UBT builds
discover the added module rules; migrate older Editor copies with the verified installer.

Tasks and publications automatically hold work scopes. Windowed instances are
protected from automatic reclamation. Routine work requires no `pin` calls or
renewals. The hidden legacy pin operation only supports old background editors;
on a windowed instance it reports `requires_renewal=False` without changing state.

Finish with `bridge_instance_release`. Ending the MCP session releases its usage
and leaves the editor window available to the user. When the task includes closing
the editor, `bridge_instance_close(dry_run=False)` waits for actual process exit
and returns `exit_confirmed=True`, `state=EXITED`, and `exit_code`.
`wait=False` requests asynchronous close and reports `exit_confirmed=False`.
Other users, work scopes, dirty packages, PIE, compilation, saving and pending
recovery are reported as close blockers. Save only the named packages authorized
by the task. List/status include `windows` (hidden ones too), `waiting_for_user`,
`blocking_dialog`, `dialog_notices`, `startup_progress`, freshness, resources and
logs; use these to tell a prompt, a long load and a stalled start or exit apart.

For shared policy, adoption, legacy instance cleanup or upgrades, load
`workflow_guide_get(category="instances")`. Exact instance selection remains
available to inspect and close an older offscreen editor.
