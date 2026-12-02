"""Bounded signature reuse for verified, content-addressed snapshots."""

from collections import OrderedDict
from threading import RLock

from ...blueprint.interfaces import signatures as blueprint_signatures
from ...material.interfaces import signatures as material_signatures
from ...errors import SyncError
from .decode import to_document

_cache = OrderedDict()
_lock = RLock()
CAPACITY = 4096


def signatures(store, identifier):
    path = store.objects.path(identifier)
    try:
        stamp = path.stat()
    except OSError as exc:
        raise SyncError("store_corrupt", f"cannot read {path}: {exc}", dict(path=str(path))) from exc
    key = (str(store.objects.root), identifier, stamp.st_ino, stamp.st_size, stamp.st_mtime_ns)
    with _lock:
        if key in _cache:
            _cache.move_to_end(key)
            return _cache[key]
    snapshot = store.objects.data(identifier, "snapshot")
    kind = snapshot["semantic"]["kind"]
    items = [(kind, to_document(snapshot, include_defaults=True))] if kind in ("blueprint", "material_function") else []
    result = (material_signatures(items), blueprint_signatures(items))
    # Retain only the small callable contract. Whole snapshots carry graph,
    # binding and raw data and would multiply memory by the project history.
    with _lock:
        _cache[key] = result
        _cache.move_to_end(key)
        while len(_cache) > CAPACITY:
            _cache.popitem(last=False)
    return result
