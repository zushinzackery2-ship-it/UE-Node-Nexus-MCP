"""Measure one interface update against the same UE-generated catalog on both versions."""

import argparse
import json
import logging
from pathlib import Path
import shutil
from time import perf_counter

from tests.performance.issues30_bridge import stats
from ue_node_nexus_mcp.transcode.schema.catalog import publish
from ue_node_nexus_mcp.transcode.schema.lock import load_schema_lock
from ue_node_nexus_mcp.transcode.schema.progress import scope


def run(source, output, upgrade):
    key = source.name
    schema_root = output / ".nexus/schema"
    directory = schema_root / key
    shutil.copytree(source, directory)
    shutil.copytree(source.parent / ".objects", schema_root / ".objects")
    asset = "/Game/Hlsl/MF_Uniform.MF_Uniform"
    schema = load_schema_lock(output, key)
    entries = json.loads((directory / "key.json").read_text(encoding="utf-8"))["tables"]["material_functions"]
    name = next(name for name, value in entries.items() if value["path"] == asset)
    record = schema.material_function(asset)
    assert record["path"] == asset, record
    if upgrade:
        publish(directory, key, {}, incremental=True)
    logging.getLogger("ue_nexus.schema").setLevel(logging.WARNING)
    elapsed, writes = [], []
    for index in range(6):
        modified = dict(record)
        ports = [dict(port) for port in modified["inputs"]]
        ports[0]["name"] += f"Benchmark{index}"
        modified["inputs"] = ports
        with scope(key) as measurement:
            started = perf_counter()
            manifest = publish(directory, key, dict(material_functions={name: modified}), incremental=True)
            duration = perf_counter() - started
        if index:
            elapsed.append(duration)
            writes.append(measurement.io.report()["bytes"])
        current = load_schema_lock(output, key).material_function(asset)
        assert current["inputs"] == ports, current
    report = dict(key=key, asset=asset, format=manifest["format"], warmup=1, repeats=5,
                  workload="rename one input of a UE-exported MaterialFunction interface",
                  elapsed_seconds=stats(elapsed), bytes_written=stats(writes),
                  historical_reference=dict(seconds=1.8756033000099706, bytes_written=34989881))
    (output / "schema-performance.json").write_text(json.dumps(report, indent=2), encoding="utf-8")
    return report


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("catalog", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--upgrade", action="store_true")
    args = parser.parse_args()
    print(json.dumps(run(args.catalog.resolve(), args.output.resolve(), args.upgrade)))
