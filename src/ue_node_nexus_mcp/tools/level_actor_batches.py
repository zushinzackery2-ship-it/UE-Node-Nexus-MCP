"""Batch actor edits in a single editor transaction."""

from ..runtime import call_bridge


def level_actors_spawn_batch(items: list[dict], dry_run: bool = False, save: bool = False) -> dict:
    """Spawn actors with optional transform, label, tags and folder."""
    return call_bridge("level_actors_spawn_batch", dict(items=items, dry_run=dry_run, save=save))


def level_actors_transform_set(items: list[dict], dry_run: bool = False, save: bool = False) -> dict:
    """Update loaded actors in world or relative space."""
    return call_bridge("level_actors_transform_set", dict(items=items, dry_run=dry_run, save=save))


def level_actors_properties_set(items: list[dict], dry_run: bool = False, save: bool = False) -> dict:
    """Set properties on loaded actors or named components."""
    return call_bridge("level_actors_properties_set", dict(items=items, dry_run=dry_run, save=save))
