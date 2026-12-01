"""Private JSON-lines worker: only snapshots and read-only accessibility queries."""
import contextlib
import json
import os
import sys

# comtypes and the UIA client must initialize on this process's single MTA thread.
sys.coinit_flags = 0

from core.windows import enable_per_monitor_dpi
enable_per_monitor_dpi()
from core.geometry import PixelRect
from core.window_inventory import snapshot_windows, window_bounds, window_responds


def main():
    for line in sys.stdin:
        if len(line) > 16384:
            break
        try:
            request = json.loads(line)
            if request["command"] == "snapshot":
                result = {"type": "snapshot", "process_id": os.getpid(),
                          "windows": [item.to_dict() for item in snapshot_windows(request.get("exclude", []))]}
            elif request["command"] == "probe":
                hwnd = int(request["hwnd"])
                point = tuple(map(int, request["point"]))
                expected = PixelRect(*request["window"])
                result = {
                    "type": "probe",
                    "id": request["id"],
                    "hwnd": hwnd,
                    "rect": None,
                    "chain": [],
                    "backend": "window",
                }
                current = window_bounds(hwnd)
                if current and current.intersection(expected) == expected and window_responds(hwnd):
                    import io as _io
                    with contextlib.redirect_stdout(sys.stderr or _io.StringIO()):
                        from core.accessibility import probe_hierarchy
                        chain, backend = probe_hierarchy(hwnd, point, expected)
                    if chain:
                        leaf = chain[-1]
                        result.update(
                            rect=[leaf.x, leaf.y, leaf.width, leaf.height],
                            chain=[[r.x, r.y, r.width, r.height] for r in chain],
                            backend=backend,
                        )
            else:
                break
        except Exception as exc:
            result = {"type": "error", "error": str(exc)[:300]}
        sys.stdout.write(json.dumps(result, ensure_ascii=False) + "\n")
        sys.stdout.flush()


if __name__ == "__main__":
    main()
