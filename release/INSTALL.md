# UE Node Nexus MCP 0.7.0

## Install

1. Finish work, save the intended changes and close editors using the target
   engine. Install the archive's two plugin directories under
   `UE_5.8/Engine/Plugins/Marketplace`. The paths must include
   `Engine/Plugins/Marketplace/UeNodeNexusBridge/UeNodeNexusBridge.uplugin` and
   `Engine/Plugins/Marketplace/UeNodeNexusVfxBridge/UeNodeNexusVfxBridge.uplugin`. Bridge must contain
   both Core and Guard DLLs plus the module manifest. VFX is optional.
   Keep Nexus enabled in project descriptors. Compare an older project copy's
   complete sources against the delivery and merge local extensions first.
   Preserve the complete original tree in a backup outside plugin discovery,
   then remove its copy from the project's `Plugins` directory.
2. Install Python 3.11+ and the matching wheel from the same release or local build:

   ```bat
   py -3 -m venv .venv
.venv\Scripts\python.exe -m pip install --upgrade ue_node_nexus_mcp-0.7.0-py3-none-any.whl
   ```

3. Configure your MCP client to run the absolute path to
   `.venv/Scripts/ue-node-nexus-mcp.exe` using stdio. Pass
   `--project D:/UEProjects/Demo/Demo.uproject`, or set `UE_NEXUS_PROJECT_PATH`.
   All workspaces for this project use the same physical project path.
4. Query `ue_context_get`, then preview/apply `bridge_instance_ensure`.
   Default mode is `reuse_only`; explicitly choose `reuse_or_start` to start
   an absent editor. Apply with `dry_run=False`: the call is held while the
   editor starts and its `startup` report says `ready`, `waiting_for_user`
   (answer the named prompt, then call again) or `starting` (call again).
   Finish tasks with `bridge_instance_release`.
5. Use ensure's shared `mirror_root` and create a separate `ue_sync("checkout")`
   for each agent. Existing UE repository bindings take precedence; conflicting
   explicit roots return `repository_mismatch` with the current location.

The Wheel also provides `ue-node-nexus-manager`. Clients bootstrap its fixed,
self-contained archive in the user's Runtime directory; ordinary workspaces
share that directory automatically. `INSTANCES.md` describes policy and diagnosis.
Automatic bootstrap uses the same Windows user's desktop shell as the process
parent, keeping the manager and editors alive when the initiating MCP host ends
its process tree. An accessible signed-in desktop is required for bootstrap.
Noninteractive clients can connect to an already running manager; start
`ue-node-nexus-manager` in an independent user terminal for that setup.
Unavailable shell/process access returns `manager_launch_unavailable` with
diagnostic details. Startup helpers remain hidden.

The included `skill/ue-node-nexus-mcp` directory contains optional agent workflow
instructions. Full documentation and source:
https://github.com/zushinzackery2-ship-it/UE-Node-Nexus-MCP

## Compatibility

UE 5.8 Launcher builds compile `Engine/Plugins/Marketplace`'s
rules in `MarketplaceRules.dll`; installing additional C++ modules under
`Engine/Plugins/Editor` leaves them absent from the precompiled `UE5Rules.dll`.
The repository's `tests/compile_check/install_engine.py` verifies and stages
both plugins before replacing the installation. It moves older Editor and
Marketplace copies to `.nexus-plugin-install/<id>/backup` outside plugin discovery,
records a receipt, and restores the original directories if promotion fails.
Close editors before running the installer. Project builds should retain enabled
Nexus plugins; `-DisablePlugin` also persists disabled state in target receipts.
After installation, `tests/compile_check/build_installed_project.bat` builds a
complete C++ editor target against those engine plugins, exercising UHT's engine
module rules as well as UBT rule discovery. Set `UE_NEXUS_ENGINE_DIR` first.

The binaries target UE 5.8.4 Launcher on Windows x64, module BuildId `55116800`.
They are editor Development binaries. Source is included for rebuilding against
other engine builds; matching Python and plugin versions are required.
The primary viewport diagnostic library includes input/state/history control,
normal-draw phase capture, pixel/TSR probes and GPU profiling. Its renderer
integration targets UE 5.8. The wheel's `guides/viewport_diagnostics.md` describes
API contracts and native texture availability.

Version 0.7.0 uses bridge contract 4 and lifecycle protocol 1. `bridge_capabilities_get` reports each loaded
module's embedded source fingerprint, commit/dirty state, version, path and
BuildId. Python checks this contract before writes. Each plugin includes a
`BuildIdentity.json`; the packaging verifier checks its fingerprint against
both the source and a string embedded in every DLL, including Guard. Core and
Guard must share a source fingerprint; all required modules share the engine
BuildId. The manager checks installed Guard binaries before creating an editor.

Existing editors keep their loaded DLLs and remain external/protected. Old or
unverified editors prevent duplicate managed startup; finish their work before
upgrading and restarting them. For a mismatched manager, release its work and
let it exit before starting the new version.

`SCENES.md` describes loaded Actor/Blueprint/ISM/HISM groups. Start with an
explicit `ue_sync("pull", options=...)` scene selector, then edit `.scene.nexus`
files. Python logs rotate under `%LOCALAPPDATA%/UE-Node-Nexus-MCP/Logs`, overridable
with `UE_NEXUS_LOG_DIR`.

Manager state lives in `%LOCALAPPDATA%/UE-Node-Nexus-MCP/Runtime`. Admission checks
available memory and allows one concurrent startup; an ensure with explicit
`allow_low_memory=true` admits that one start below the memory requirement.
A manager running from before this option reports `manager_outdated` until it
exits and restarts on the installed version. Unused leases expire after
300 seconds, with 120 seconds of idle grace. Heartbeats/status queries do not renew use. Other users, work,
dirty packages, interactive protection and recovery receipts block cleanup.
Lifecycle logs are 10 MiB × 4 files. MCP logs are independent per session,
with one 1 MiB active file and three backups. Each session reserves 5 MiB,
within a 256 MiB total budget and seven-day inactive retention.

## Verify Downloads

`SHA256SUMS.txt` covers the ZIP, wheel and release manifest. Use
`Get-FileHash -Algorithm SHA256` in PowerShell to compare downloaded files.
The manifest also records the source commit and checksums for packaged files.

Local build manifests use `mode=local-build` and record `source_dirty`; they
do not imply a Git tag or a published release. Validation logs and the local
delivery report distinguish compilation/static checks from runtime testing.

After restart, `diagnostics_get` includes retained PIE/script/RHI errors and
loaded Blueprint/AnimBlueprint/material compile state. Detail reads preserve
coverage and counters through paged artifacts. Historical logs remain separate;
bound log reads use the exact instance log. EXITED status carries correlated
fatal/ensure evidence, dump/log paths and a historical editor snapshot.
For execution acceptance, include `level_open` and `runtime_smoke_start` in a
`safety_validate` copy: success requires an independently verified rendered PNG,
zero runtime errors/lost events and a confirmed worker exit with code 0.

High-risk checkout publication now requires isolation contract 1. It validates
Niagara changes, material rendering contracts and function interfaces through
complete worker apply/compile/save/export before the main transaction. Results
bind the live-memory baseline, candidate/dependencies, engine/plugins and RHI.
Effective runtime INI values, rendering CVars and supported rendering launch
arguments are reproduced and compared before the candidate executes. Initialization
values precede RHI startup; dependent change callbacks wait for engine initialization.
Unsupported rendering launch overrides return `safety_launch_unsupported`.
Use matching Python and all three plugin modules. Legacy high-risk push requires
checkout. Low-memory startup remains a user-authorized per-invocation override:
`safety_allow_low_memory` for push/continue or `allow_low_memory` for explicit
`safety_validate`. Install after the active editors finish and exit normally.

Niagara storage reads and existing-value writes share category, size/range and
object-slot validation. Engine byte copies handle packed vector/quaternion
values and LWC conversion. Storage failures retain the parameter name/type and
reason through export and publication. Isolation receipts include copied bytes
and per-phase timings for measuring project-specific validation cost.

One committed publication validates its ordered high-risk candidates in one copy
and one worker. Per-asset receipts bind the exact payload and dependencies; external
revision or environment changes invalidate that evidence. The copied project moves
to the validation directory's `.del` after confirmed exit; receipts and runtime logs
remain available. `UE_NEXUS_VALIDATION_DIR` selects the output volume. Disk admission
accounts for that volume's allocation units, live package snapshots and working space.

`viewport_capture` accepts `level`, `active` and `pie`. A completed PNG receipt includes
`producer_view` with the producing world, viewport type and matching `engine_frame`.
Use `pie` when verifying the game's rendered view across editor focus changes.
