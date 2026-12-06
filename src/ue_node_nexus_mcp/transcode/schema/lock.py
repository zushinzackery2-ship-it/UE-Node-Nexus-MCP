"""Schema lock: the reflection catalog one ``schema_export`` published.

Under ``<root>/.nexus/schema/<key>/``, ``key.json`` names immutable family indexes
and ``index.md`` links their readable views. Earlier embedded tables and
checksum bindings remain readable. The first release's files migrate on read.
"""

from __future__ import annotations

from collections import OrderedDict
import json
from dataclasses import dataclass, field
from pathlib import Path
from threading import RLock
from typing import Any

from ..storage.paths import schema_dir
from .shards import FamilyTables


@dataclass
class _SharedCatalog:
    stamp: tuple
    manifest: dict
    tables: FamilyTables
    indexes: dict = field(default_factory=dict)
    records: dict = field(default_factory=dict)
    lock: Any = field(default_factory=RLock)


_catalogs = OrderedDict()
_catalog_lock = RLock()
_catalog_limit = 16


@dataclass
class ClassInfo:
    name: str
    path: str
    props: dict[str, dict[str, Any]] = field(default_factory=dict)
    inputs: list[str] = field(default_factory=list)
    outputs: list[str] = field(default_factory=list)
    pins: list[dict[str, Any]] = field(default_factory=list)
    dynamic_pins: bool = False
    inheritance: str = ""
    pin_aliases: dict[str, str] = field(default_factory=dict)

    def prop(self, name: str) -> dict[str, Any] | None:
        return self.props.get(name)


class SchemaLock:
    def __init__(self, directory: Path, key: str) -> None:
        self.directory = directory
        self.key = key
        self.used: dict[tuple[str, str], str] = dict()
        self.project_content_roots: frozenset[str] | None = None
        self._catalog = None

    @property
    def available(self) -> bool:
        return (self.directory / "key.json").is_file()

    def info(self) -> dict[str, Any]:
        catalog = self.catalog()
        return catalog.manifest if catalog else dict()

    def catalog(self) -> _SharedCatalog | None:
        path = self.directory / "key.json"
        try:
            stat = path.stat()
        except FileNotFoundError:
            self._catalog = None
            return None
        stamp = (stat.st_mtime_ns, stat.st_size, stat.st_ino)
        if self._catalog and self._catalog.stamp == stamp:
            return self._catalog
        location = (self.directory.resolve(), self.key)
        with _catalog_lock:
            shared = _catalogs.get(location)
            if shared is None or shared.stamp != stamp:
                manifest = _read_json(path) or dict()
                if manifest.get("format") not in (2, 3, 4):
                    from .catalog import ensure_format

                    manifest = ensure_format(self.directory, self.key)
                    stat = path.stat()
                    stamp = (stat.st_mtime_ns, stat.st_size, stat.st_ino)
                shared = _SharedCatalog(stamp, manifest, FamilyTables(self.directory, manifest))
                _catalogs[location] = shared
            _catalogs.move_to_end(location)
            if len(_catalogs) > _catalog_limit:
                _catalogs.popitem(last=False)
        self._catalog = shared
        return shared

    def tables(self):
        catalog = self.catalog()
        return catalog.tables if catalog else {}

    @property
    def records(self):
        return self._catalog.records if self._catalog else {}

    def index(self, family: str):
        """Ranked spellings of one family, rebuilt only when the manifest moves."""
        from .names import NameIndex

        catalog = self.catalog()
        if not catalog:
            return NameIndex(family, {})
        with catalog.lock:
            if family not in catalog.indexes:
                catalog.indexes[family] = NameIndex(family, catalog.tables.get(family, {}))
            return catalog.indexes[family]

    def resolve_class(self, family: str, name: str, *, aliases: bool = True) -> ClassInfo | None:
        """Resolve a short name, prefixed name or ``/Script/Module.Class`` path.

        ``aliases=False`` accepts only the path and the real class name, the only
        spellings a reference written from a native class path can take.
        """
        from .catalog import lookup_class

        record = lookup_class(self, family, name.strip(), aliases=aliases)
        if record is None:
            return None
        pin_aliases = record.get("pin_aliases") or dict()
        return ClassInfo(name=record["name"], path=record["path"], props=record.get("props", dict()),
                         inputs=record.get("inputs", []), outputs=record.get("outputs", []),
                         pins=record.get("pins", []), dynamic_pins=record.get("dynamic_pins", False),
                         inheritance=record.get("inheritance", ""),
                         pin_aliases=dict((str(key), str(value)) for key, value in pin_aliases.items()))

    def material_function(self, path: str) -> dict[str, Any] | None:
        from .catalog import lookup_record

        return lookup_record(self, "material_functions", path)

    def niagara_module(self, name: str) -> dict[str, Any] | None:
        """The module record a short name or path names; its ``name`` is the script path."""
        from .catalog import lookup_record

        return lookup_record(self, "niagara_modules", name)

    def macro(self, reference: str) -> dict[str, Any] | None:
        """The macro record ``Owner.Macro`` names, by short owner or full library path."""
        from .catalog import lookup_record

        return lookup_record(self, "macros", reference)

    def function(self, owner: str, name: str) -> dict[str, Any] | None:
        from .functions import resolve

        return resolve(self, owner, name)

    def direct_function(self, owner: str, name: str) -> dict[str, Any] | None:
        from .catalog import lookup_record

        key = owner + "." + name
        return lookup_record(self, "functions", key) or lookup_record(self, "callable_functions", key)

    def delegate(self, owner: str, name: str) -> dict[str, Any] | None:
        from .catalog import lookup_record
        from .functions import resolve_member

        return resolve_member(self, owner, name, lambda current, member:
                              lookup_record(self, "delegates", current + "." + member))

    def binding(self) -> dict:
        return dict(schema_key=self.key, entries=[dict(family=family, name=name, hash=hash_value) for (family, name), hash_value in sorted(self.used.items())])


def _read_json(path: Path) -> dict[str, Any] | None:
    if not path.is_file():
        return None
    try:
        data = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError):
        return None
    return data if isinstance(data, dict) else None


def load_schema_lock(root: Path, key: str) -> SchemaLock:
    return SchemaLock(schema_dir(root, key), key)


def find_any_schema_lock(root: Path) -> SchemaLock | None:
    base = root / ".nexus" / "schema"
    if not base.is_dir():
        return None
    # Dot-prefixed directories are in-progress collections, never a usable catalog.
    candidates = sorted((path for path in base.iterdir() if not path.name.startswith(".") and (path / "key.json").is_file()),
                        key=lambda item: item.stat().st_mtime, reverse=True)
    if not candidates:
        return None
    return SchemaLock(candidates[0], candidates[0].name)
