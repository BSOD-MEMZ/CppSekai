"""Dump chartdl's 下载内容 rows for one song, without a screenshot.

Why this exists
---------------
The panel's whole job is "which rows can I tick", and that state is invisible in
a PNG unless someone looks at it - and the failure we hit (a level table with no
row for the CN-only songs -> all five difficulty boxes greyed out) looked like a
perfectly normal panel.

2026-12-04: the panel is no longer a stack of BUTTON checkboxes, it is one
ListView (see `gDetailList` in downloader/chartdl.cpp). ListView text cannot be
read from another process without marshalling a pointer into it, so the app now
*logs* the panel instead:

    [detail] 0015: easy=Lv6 normal=Lv12 hard=Lv17 expert=Lv25 master=Lv29 \\
             jacket sidecar 0015_01 0015_02 an_0015_01 an_0015_02  (11 rows)

One token per row, `<name>=<state>`:
  `none`         这首歌没有这一档（勾不上）
  `Lv<n>` / `-`  能下（有定数 / 表里没这首歌的定数）
  `<state>/have` 已经在输出目录里（勾不上，行上带 ✓已下载）
  jacket / sidecar / vocal 行同样只有 `have` 后缀一种状态。
That line is printed by note(), so it lands in `chartdl.log` in the current
directory - which is all this tool reads.

Usage:  python chartdl_detail_check.py <chartdl.exe> <row> [seconds]
"""

import os
import re
import subprocess
import sys
import time

DETAIL_RE = re.compile(r"^\[detail\] (\d{4}): (.*)  \((\d+) rows\)$")


def read_detail(log_path: str, timeout: float) -> tuple[str, str, int] | None:
    deadline = time.time() + timeout
    while time.time() < deadline:
        if os.path.exists(log_path):
            try:
                with open(log_path, encoding="utf-8", errors="replace") as fh:
                    for line in fh:
                        hit = DETAIL_RE.match(line.strip())
                        if hit:
                            return hit.group(1), hit.group(2), int(hit.group(3))
            except OSError:
                pass
        time.sleep(0.2)
    return None


def main() -> int:
    if len(sys.argv) < 3:
        print(__doc__)
        return 2
    exe, row = sys.argv[1], int(sys.argv[2])
    settle = float(sys.argv[3]) if len(sys.argv) > 3 else 4.0

    log_path = os.path.join(os.getcwd(), "chartdl.log")
    if os.path.exists(log_path):
        os.remove(log_path)

    proc = subprocess.Popen([exe, "--select", str(row)])
    try:
        found = read_detail(log_path, settle)
        if found is None:
            print("!! no [detail] line in chartdl.log")
            return 1
        song_id, tokens, rows = found
        print(f"song {song_id}: {rows} rows")
        for index, token in enumerate(tokens.split()):
            name, _, state = token.partition("=")
            if state == "none":
                verdict = "not in this song (cannot tick)"
            elif state == "have" or state.endswith("/have"):
                verdict = "have (cannot tick)"
            elif state.startswith("Lv"):
                verdict = f"tickable, level {state[2:]}"
            else:
                verdict = "tickable"
            print(f"  {index:>2}  {name:<16} {verdict}")
        return 0
    finally:
        proc.terminate()
        try:
            proc.wait(timeout=5)
        except subprocess.TimeoutExpired:
            proc.kill()


if __name__ == "__main__":
    sys.exit(main())
