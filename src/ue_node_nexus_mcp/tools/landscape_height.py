"""Read or update a bounded region of a Landscape heightmap."""

from typing import Literal

from ..runtime import call_bridge


def landscape_height_region_get(
    actor_path: str,
    region: dict,
    edit_layer: str | None = None,
    sample_format: Literal["uint16", "centimeters"] = "uint16",
    file_path: str | None = None,
) -> dict:
    """Read samples from the specified layer or the final composite."""
    payload = {name: value for name, value in locals().items() if value is not None}
    return call_bridge("landscape_height_region_get", payload)


def landscape_height_region_set(
    actor_path: str,
    region: dict,
    edit_layer: str | None = None,
    samples: list[float] | None = None,
    sample_format: Literal["uint16", "centimeters"] = "uint16",
    file_path: str | None = None,
    sha256: str | None = None,
    expected_revision: str | None = None,
    allow_base_layer: bool = False,
    dry_run: bool = False,
    save: bool = False,
) -> dict:
    """Set row-major samples and return the height and component revisions."""
    payload = {name: value for name, value in locals().items() if value is not None}
    return call_bridge("landscape_height_region_set", payload)
