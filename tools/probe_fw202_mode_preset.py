#!/usr/bin/env python3
"""Read-only probe for FW 2.02 Mode Preset calibration.

Prints:
  1) Current plugin runtime log status (boot health).
  2) Movie recording Backup keys (TV system, format, size, 4K/HD fps & rec spec).
  3) viewUnified2.so base and PP/exposure symbol offsets + 24-byte prologues.

Zero writes to camera flash or NVRAM.
"""
from __future__ import annotations

import os
import sys

SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
REPO_ROOT = os.path.dirname(SCRIPT_DIR)
CAM_PY = os.path.join(REPO_ROOT, "third_party", "camtool", "cam.py")
PMCA_ROOT = os.path.join(REPO_ROOT, "third_party", "pmca")

REMOTE_CMD = r"""
echo "=== VERSION ==="
cat /version.txt 2>/dev/null || true
echo "=== VIEWUNIFIED2 MAP ==="
IM_PID=$(pidof im.elf)
echo "IM_PID=$IM_PID"
if [ -n "$IM_PID" ]; then
  grep viewUnified2.so /proc/$IM_PID/maps | head -n 3
fi
echo "=== PLUGIN LOG (TAIL 40) ==="
if [ -f /log/zve10plugin.log ]; then
  busybox tail -n 40 /log/zve10plugin.log 2>/dev/null || cat /log/zve10plugin.log
else
  echo "NO_LOG"
fi
"""


def main() -> int:
    env = os.environ.copy()
    env["PMCA_ROOT"] = PMCA_ROOT
    env["PYTHONIOENCODING"] = "utf-8"
    import subprocess
    rc = subprocess.call([sys.executable, CAM_PY, "sh", "-t", "25", REMOTE_CMD], env=env)
    return rc


if __name__ == "__main__":
    raise SystemExit(main())
