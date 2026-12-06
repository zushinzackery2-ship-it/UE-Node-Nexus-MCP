"""Hand-written example payloads served by `ue_capability_get(detail="examples")`.

Only operations whose minimal synthesized example would be misleading need an
entry here; everything else is derived from the wrapper signature.
"""

from __future__ import annotations

from typing import Any
from ...transcode.scene.schema import examples as scene_examples

OPERATION_EXAMPLES: dict[str, dict[str, Any]] = {
    "movie_render_job_set": {
        "sequence_path": "/Game/Cinematics/Shot01.Shot01", "map_path": "/Game/Maps/Studio.Studio",
        "job_name": "Shot01_Final", "preset_path": "/Game/Render/FinalPreset.FinalPreset",
    },
    "movie_render_settings_set": {
        "job_id": "MoviePipelineExecutorJob_0",
        "settings": [{"class_path": "/Script/MovieRenderPipelineCore.MoviePipelineOutputSetting",
                      "properties": {"OutputResolution": "(X=1920,Y=1080)", "OutputDirectory": '(Path="D:/Renders/Shot01")'}}],
    },
    "batch_execute": {
        "operations": [
            {"operation": "asset_compile", "payload": {"asset_path": "/Game/Path/M_Example.M_Example"}},
            {"operation": "asset_save", "payload": {"asset_path": "/Game/Path/M_Example.M_Example", "dry_run": False}},
        ],
        "continue_on_error": False,
    },
    "workflow_guide_get": {"category": "getting_started"},
    "task_submit": {
        "operation": "asset_compile",
        "payload": {"asset_path": "/Game/Path/M_Example.M_Example"},
    },
    "viewport_capture": {"filename": "before_fix", "dry_run": False},
    "level_actors_spawn_batch": {"items": [{"class_path": "/Script/Engine.StaticMeshActor", "label": "Prop"}]},
    "level_actors_transform_set": {"items": [{"actor_path": "/Game/Map.Map:PersistentLevel.Prop", "location": {"x": 50, "y": 0, "z": 10}}]},
    "level_actors_properties_set": {"items": [{"actor_path": "/Game/Map.Map:PersistentLevel.Prop", "properties": {"bHidden": True}}]},
    "level_snapshot_manifest": {"map_path": "/Game/Maps/City"},
    "level_snapshot_export": {"map_path": "/Game/Maps/City", "target_dir": "D:/Snapshots/CityReview"},
    "landscape_height_region_get": {"actor_path": "/Game/Maps/City.City:PersistentLevel.Landscape", "region": {"min_x": 0, "min_y": 0, "max_x": 64, "max_y": 64}},
    "landscape_height_region_set": {"actor_path": "/Game/Maps/City.City:PersistentLevel.Landscape", "edit_layer": "Sculpt", "region": {"min_x": 8, "min_y": 8, "max_x": 8, "max_y": 8}, "samples": [32772], "dry_run": True},
    "blueprint_components_patch": {
        "asset_path": "/Game/BP/BP_Character.BP_Character",
        "operations": [
            {
                "op": "add_component",
                "component_class": "/Script/Niagara.NiagaraComponent",
                "name": "AimVFX",
                "parent": "Mesh",
                "defaults": {
                    "Asset": "/Game/FX/NS_AimMagicCircle.NS_AimMagicCircle",
                    "bAutoActivate": False,
                    "RelativeTransform": {
                        "location": {"x": 0, "y": 0, "z": 50},
                        "rotation": {"pitch": 0, "yaw": 0, "roll": 0},
                        "scale": {"x": 1, "y": 1, "z": 1},
                    },
                },
            },
        ],
        "dry_run": True,
    },
    "graph_patch_apply": {
        "asset_path": "/Game/BP/BP_Character.BP_Character",
        "graph_kind": "blueprint",
        "operations": [
            {
                "op": "create_node",
                "client_id": "branch",
                "node_class": "Branch",
                "position": {"x": 300, "y": 0},
            },
            {
                "op": "connect_pins",
                "from_node_id": "<from_node_GUID>",
                "from_pin": "Then",
                "to_node_id": "branch",
                "to_pin": "execute",
            },
        ],
        "dry_run": True,
    },
    "project_input_mappings_patch": {
        "operations": [
            {"op": "add_action_mapping", "action_name": "Aim", "key": "RightMouseButton"},
            {"op": "add_axis_mapping", "axis_name": "MoveForward", "key": "W", "scale": 1.0},
        ],
        "dry_run": True,
    },
    "landscape_layer_info_set": {
        "actor_path": "/Game/Maps/Demo.Demo:PersistentLevel.Landscape_0",
        "layers": [
            {
                "name": "Cliff",
                "layer_info_asset_path": "/Game/Maps/Demo_sharedassets/Cliff_LayerInfo.Cliff_LayerInfo",
                "create_if_missing": True,
                "no_weight_blend": False,
            },
        ],
        "dry_run": True,
        "save": False,
    },
    "level_actor_properties_set": {
        "actor_path": "/Game/Maps/Demo.Demo:PersistentLevel.PostProcessVolume_0",
        "properties": {
            "bUnbound": True,
            "Settings.bOverride_AutoExposureMethod": True,
            "Settings.AutoExposureMethod": "AEM_Manual",
            "Settings.bOverride_AutoExposureBias": True,
            "Settings.AutoExposureBias": 0.0,
        },
        "dry_run": True,
    },
    "node_params_set": {
        "asset_path": "/Game/BP/BP_Character.BP_Character",
        "graph_kind": "blueprint",
        "node_id": "<node_GUID>",
        "params": {"InputPinName": "value_as_string_or_number"},
        "dry_run": True,
    },
    "transcode_apply": {
        "asset_path": "/Game/Materials/M_Glass.M_Glass",
        "kind": "material",
        "ids": {"c_eps": "<node_GUID>"},
        "dry_run": True,
        "plan": [
            {"op": "set_node_param", "id": "c_eps", "name": "R", "value": "0.000002"},
            {"op": "connect_pins", "from": "c_eps", "from_pin": None, "to": "out", "to_pin": "BaseColor"},
        ],
    },
}

OPERATION_EXAMPLES.update(scene_examples())
