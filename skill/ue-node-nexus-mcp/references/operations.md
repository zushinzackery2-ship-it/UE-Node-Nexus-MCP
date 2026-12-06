# Narrow operations and response handling

Use this reference for operations outside normal `.nexus` publication. Read the
selected operation's schema for exact payloads; the in-band workflow guide owns
the complete catalog.

## Reads

| Intent | Operation |
|---|---|
| Asset metadata or fuzzy name | `ue_read(target="asset")`, `target="auto"` |
| Material, MF or Blueprint graph | `ue_read(target="graph")`, `graph_snapshot_get` |
| Node values and pin names | `node_params_get`, `graph_node_info_get` |
| Blueprint members and inherited components | `blueprint_details_get` |
| MI parameters and parent chain | `ue_read(target="material_instance")`, `material_interface_resolve` |
| Niagara/Cascade | `ue_read(target="niagara_system")`, `niagara_stack`, `cascade_system` |
| Level actors and component properties | `level_actors_list`, `level_actor_get`, `object_properties_get` |
| Dependencies and referencers | `asset_dependencies_get`, `asset_referencers_get` |
| AnimBP state machines | `anim_blueprint_summary_get`, `anim_state_machine_summary_get` |
| Diagnostics and UE logs | `diagnostics_get`, `log_tail_get` |
| Viewport preview | `viewport_camera_get/set`, `viewport_capture` |

Use `asset_list(format="compact"/"full")` for rows; indexed results carry index
metadata. Graph snapshots list available graphs and support scoped node filters.
Animation state machines use their own read operations.

`ue_read` and common `ue_execute` reads return up to 48 KiB inline. Set
`response=dict(mode="full")` to request the full result from other operations. `response` accepts `mode` and
`allow_heavy`; read format belongs in the operation payload or `ue_read(format=...)`.
Modes are `silent`, `brief`, `ids_only`, `delta`, `summary`, `full`, `debug`.
Whole-graph full node parameters require `allow_heavy=True`.

Large results return `next_read` and `page_lists_with`. Follow the call for the
list being inspected. Artifact pages default to 48 KiB, with a 4 MiB maximum.
List pages contain complete items and `next_cursor`; an `oversized_item` can be
read under `path.<index>`. For `encoding="json-text"`, concatenate all chunks in
cursor order before parsing. Historical log diagnostics carry `stale_possible`.

## Graph and scene writes

For a graph patch, build one ordered `graph_patch_apply` per asset. New nodes get
a `client_id` usable by later patch entries, including dry runs. Forward or
duplicate client ids are rejected. Use known pin names or query the node after
dynamic configuration. Supported verbs include create/delete, connect/disconnect,
parameter edits and positions. Root material properties use `MaterialOutput`.

`blueprint_components_patch` accepts add/remove and component default/property
edits. `node_params_set` writes named graph parameters. Asset create/move/rename/
duplicate/delete and folder operations handle asset management. Source-controlled
read-only saves report the blocked path.

Placed actor/component properties use `level_actor_properties_set`, discovered
through `object_properties_get(format="full")`. Values may be primitives, typed
vectors/rotators/colors, object paths or UE ExportText. `level_open` requires an
explicit discard decision for a dirty map; actor paths must be read again after
the map changes. Landscape layer names must match the material paint layer.

For `.scene.nexus`, first pull supplies `scene.map_path`, `name`, and
`actor_paths`. Root actor transforms are world space; attached actors, components
and instances use local space. Loaded hidden levels are included. Construction
script instance arrays remain read-only; ambiguous instance identity requires
an explicit `pull(force="ue")`. Load the scene guide for transaction boundaries.

## Batching and timeouts

UE processes requests on its game thread. Keep writes on one asset ordered.
`batch_execute` validates up to 100 ordered operations and normally stops on the
first failure. Use `$steps[0].data.actor_path` to pass the created Actor to a later
operation. For a single editor transaction, use the typed Actor batch operations.
`task_submit` queues long operations and returns a task ID. Project-bound
receipts can be reopened after the MCP process restarts.

`landscape_height_region_get/set` address inclusive `min_x`, `min_y`, `max_x`,
and `max_y` bounds. Write an explicit edit layer and row-major samples, or use a
little-endian `.r16` file with SHA-256. Use `expected_revision` from the prior read.

`level_snapshot_export` takes a map and an unused absolute target directory.
Overlay mode copies the map and its package dependencies and shares uncovered
content. Use `copy_mode="full"` for a fully copied project.

Task submission, whole batches and push/recover automatically reserve their
original project and instance. Later selection cannot redirect accepted work.
Lifecycle operations run directly rather than inside batches or tasks. For long
compiles, configure `UE_NEXUS_TIMEOUT_SECONDS` for the expected work.

## Movie Render Queue

For existing sequence rendering, load `workflow_guide_get(category="movie_render")`.
Inspect `movie_render_queue_get`, create/update a job with `movie_render_job_set`,
discover native settings with `movie_render_settings_get`, then use
`movie_render_settings_set`. Start with `movie_render_start` and follow its
`render_id` via `movie_render_status` until `done=true`. `movie_render_cancel`
requests cancellation; the status confirms when it has finished. Save/load queue
assets with `movie_render_queue_save/load`. Outputs and errors are recorded in
the native render receipt. Traditional presets and existing Movie Render Graph
presets use the local PIE executor; graph authoring is a separate capability.
