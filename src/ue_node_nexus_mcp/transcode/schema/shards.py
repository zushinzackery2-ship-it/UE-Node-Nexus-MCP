"""Immutable family indexes referenced by one atomically replaced manifest."""

from collections.abc import Mapping
from pathlib import Path
from threading import RLock

from ..errors import SyncError
from ..storage.io import atomic_write, canonical, digest, read_json
from .records import FAMILIES


class FamilyTables(Mapping):
    def __init__(self, directory: Path, manifest: dict):
        self.directory = directory
        self.references = manifest.get("family_shards", {})
        self.loaded = dict(manifest.get("tables", {}))
        self.lock = RLock()

    def __iter__(self):
        return iter(self.references or self.loaded)

    def __len__(self):
        return len(self.references or self.loaded)

    def __contains__(self, family):
        return family in self.references or family in self.loaded

    def __getitem__(self, family):
        with self.lock:
            if family not in self.loaded:
                reference = self.references[family]
                filename = shard_name(family, reference["hash"])
                if reference.get("file") != filename:
                    raise SyncError("schema_corrupt", "invalid schema shard identity", dict(family=family))
                entries = read_json(self.directory / filename)
                if len(entries) != reference["count"] or digest(entries) != reference["hash"]:
                    raise SyncError("schema_corrupt", "schema shard checksum mismatch", dict(family=family))
                self.loaded[family] = entries
            return self.loaded[family]

    def count(self, family):
        if family in self.references:
            return self.references[family]["count"]
        return len(self.loaded[family])


def shard_name(family, checksum):
    if family not in FAMILIES or len(checksum) != 64 or any(char not in "0123456789abcdef" for char in checksum):
        raise SyncError("schema_corrupt", "invalid schema shard reference", dict(family=family))
    return f"families/{family}.{checksum}.json"


def write_shard(directory, family, entries):
    checksum = digest(entries)
    filename = shard_name(family, checksum)
    path = directory / filename
    if not path.is_file():
        atomic_write(path, canonical(entries))
    return dict(file=filename, count=len(entries), hash=checksum)
