"""Compare twenty background bridge reads across old and new UE plugins."""

import argparse
import ctypes
from ctypes import wintypes
import json
from pathlib import Path
import statistics
import sys
import time

from tests.live.editor.session import EditorSession
from tests.live.issues30 import ROOT, prepare
from ue_node_nexus_mcp import runtime


def stats(samples):
    return dict(samples=samples, median=statistics.median(samples), mean=statistics.mean(samples),
                stddev=statistics.stdev(samples), minimum=min(samples), maximum=max(samples))


def run_in_background(pid):
    user32 = ctypes.WinDLL("user32")
    user32.GetForegroundWindow.restype = wintypes.HWND
    user32.GetWindowThreadProcessId.argtypes = (wintypes.HWND, ctypes.POINTER(wintypes.DWORD))
    user32.ShowWindowAsync.argtypes = (wintypes.HWND, ctypes.c_int)
    user32.IsWindowVisible.argtypes = (wintypes.HWND,)
    callback = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)

    def owner(window):
        result = wintypes.DWORD()
        user32.GetWindowThreadProcessId(window, ctypes.byref(result))
        return result.value

    @callback
    def minimize(window, _):
        if owner(window) == pid and user32.IsWindowVisible(window):
            user32.ShowWindowAsync(window, 7)  # SW_SHOWMINNOACTIVE
        return True

    user32.EnumWindows.argtypes = (callback, wintypes.LPARAM)
    user32.EnumWindows(minimize, 0)
    time.sleep(0.6)
    return lambda: owner(user32.GetForegroundWindow()) != pid


def measure(project, engine, plugin_root, label, repeats):
    with EditorSession(project, engine, label, allow_low_memory=True) as editor:
        assert engine / "Engine" == editor.engine / "Engine"
        builds = editor.verify_builds(plugin_root)["build"]
        pid = editor.session.current()["pid"]
        unfocused = run_in_background(pid)
        totals, hops = [], []
        for repeat in range(repeats + 1):
            assert unfocused(), "the benchmark editor must stay in the background"
            burst = []
            started = time.perf_counter_ns()
            for index in range(20):
                before = time.perf_counter_ns()
                operation = "level_current_get" if index % 2 == 0 else "project_context_get"
                result = runtime.call_bridge(operation, {})
                assert result["ok"], result
                burst.append((time.perf_counter_ns() - before) / 1e6)
            elapsed = (time.perf_counter_ns() - started) / 1e6
            assert unfocused(), "focus changed during the burst"
            if repeat:
                totals.append(elapsed)
                hops.append(burst)
            time.sleep(0.4)
        return dict(label=label, pid=pid, fingerprints={name: row["source_fingerprint"] for name, row in builds.items()},
                    burst_ms=stats(totals), hop_ms=stats([value for burst in hops for value in burst]), per_burst_hops_ms=hops)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    parser.add_argument("--engine", type=Path, required=True)
    parser.add_argument("--build", type=Path, required=True)
    parser.add_argument("--repeats", type=int, default=5)
    args = parser.parse_args()
    root, engine, build = args.directory.resolve(), args.engine.resolve(), args.build.resolve()
    root.relative_to(ROOT / "build")
    if sys.platform != "win32" or args.repeats < 5:
        parser.error("requires Windows and at least five measured repetitions")
    report = dict(workload="20 sequential managed UE reads with the editor window minimized", warmup=1, repeats=args.repeats)
    for label, build_dir, plugin_root in (("before", None, engine / "Engine/Plugins/Marketplace"), ("after", build, None)):
        project = prepare(root / label, build_dir)
        report[label] = measure(project, engine, plugin_root, label, args.repeats)
        (root / "bridge-performance.json").write_text(json.dumps(report, indent=2), encoding="utf-8")
    print(json.dumps(dict(before=report["before"]["burst_ms"], after=report["after"]["burst_ms"])))


if __name__ == "__main__":
    main()
