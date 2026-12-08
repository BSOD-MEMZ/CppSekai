#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""sonolus2sus - Sonolus LevelData -> PJSK SUS.

目标：把 Next-SEKAI（以及同源的 NextRUSH+ / Chart Cyanvas）引擎的 LevelData
转成 CppSekai 能直接玩的 SUS 文本。这是**有损**转换，规格见 SONOLUS-COMPAT.md。

⚠ 2026-12-07 起游戏本体自己也能导入了（`platform/SonolusImport.cpp`，是这个脚本的
C++ 移植，输出逐字节一致），选曲界面直接认 `charts/sonolus/**`、`--sonolus <path>`。
这个脚本仍然有用：**从终端看一眼谱面里有什么**（`--report`）比开游戏快。
改映射规则时两边要一起改 —— 改动后按 SONOLUS-COMPAT.md §8.3 对一遍。

用法：
    python .workbuddy/tools/sonolus2sus.py level.json -o 0123_master.sus
    python .workbuddy/tools/sonolus2sus.py chart.nsld --report
    python .workbuddy/tools/sonolus2sus.py level.json.gz -o out.sus --title "曲名"

支持输入：裸 LevelData 的 .json / .json.gz / .nsld，以及 .scp / .nxsp / .oskp
这类 zip（自动找里面的 level.json）。

坐标约定（与 PJSK 官方 SUS 一致，来自 rg-converters 的 sus_common.hpp）：
    SUS lane 是 2..13 的 12 条轨道；LevelData 的 note 用 center=lane、
    halfWidth=size，范围 -6..6。
        sus_lane  = trunc(lane - size + 8)
        sus_width = ceil(size * 2)
    这个映射和 CppSekai 的 mmw_preview.cpp（note.lane = tap.lane - 2）对得上。

有损点（转换时会打印，也记在 SONOLUS-COMPAT.md）：
    * timescale 组 / 变速：只影响滚动速度，判定时间不变；SUS 没有这个概念，
      转出来整张谱匀速滚动。
    * 曲线/跨轨长条：SUS 的 slide 通道能表达跨轨，但曲线会变成点之间的直线。
    * DamageNote / Fake*：直接丢弃。
    * AnchorNote：当隐藏连接点（type 5）写，不参与判定。
    * 超出 12 轨的 lane 会被夹到 2..13。
"""

from __future__ import annotations

import argparse
import gzip
import io
import json
import math
import re
import sys
import zipfile

TICKS_PER_BEAT = 480
BEATS_PER_MEASURE = 4
MEASURE_TICKS = TICKS_PER_BEAT * BEATS_PER_MEASURE
MIN_LANE = 2
MAX_LANE = 13
MIN_WIDTH = 1
MAX_WIDTH = 15

BASE36 = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ"


# ---------------------------------------------------------------------------
# 输入
# ---------------------------------------------------------------------------


def read_level_data(path: str) -> dict:
    """读 LevelData：.json / .json.gz / .nsld / zip（.scp/.nxsp/.oskp）。"""
    with open(path, "rb") as fh:
        raw = fh.read()
    return parse_level_bytes(raw, path)


def parse_level_bytes(raw: bytes, name: str = "<bytes>") -> dict:
    if raw[:2] == b"\x1f\x8b":
        raw = gzip.decompress(raw)
    elif raw[:2] == b"PK":
        raw = _extract_zip_member(raw, name)
    text = raw.decode("utf-8-sig")
    data = json.loads(text)
    if not isinstance(data, dict) or "entities" not in data:
        raise ValueError(f"{name}: not a Sonolus LevelData (missing 'entities')")
    return data


def _extract_zip_member(raw: bytes, name: str) -> bytes:
    zf = zipfile.ZipFile(io.BytesIO(raw))
    members = [n for n in zf.namelist() if not n.startswith("__MACOSX")]
    # 优先 level.json / levelData.json，其次任意 .json/.nsld
    def rank(n: str) -> tuple[int, int]:
        low = n.lower()
        if low.endswith(("level.json", "leveldata.json")):
            return (0, len(n))
        if low.endswith((".json", ".nsld")):
            return (1, len(n))
        return (2, len(n))

    members.sort(key=rank)
    for n in members:
        if rank(n)[0] < 2:
            data = zf.read(n)
            if data[:2] == b"\x1f\x8b":
                data = gzip.decompress(data)
            return data
    raise ValueError(f"{name}: no LevelData json inside the zip")


# ---------------------------------------------------------------------------
# 实体访问
# ---------------------------------------------------------------------------


class Entity:
    __slots__ = ("archetype", "name", "fields", "raw")

    def __init__(self, raw: dict):
        self.raw = raw
        self.archetype = raw.get("archetype", "")
        self.name = raw.get("name") or raw.get("ref") or ""
        self.fields = {}
        for item in raw.get("data") or []:
            self.fields[item.get("name")] = item

    def num(self, key: str, default=None):
        item = self.fields.get(key)
        if item is None or "value" not in item:
            return default
        return item["value"]

    def ref(self, key: str):
        item = self.fields.get(key)
        if item is None:
            return None
        return item.get("ref")


def detect_family(entities: list[Entity]) -> str:
    names = set()
    for e in entities:
        names.update(e.fields.keys())
    arch = {e.archetype for e in entities}
    if "#TIMESCALE_GROUP" in names or "#TIMESCALE_CHANGE" in arch:
        return "next-sekai"
    if "timeScaleGroup" in names or "TimeScaleChange" in arch:
        return "nextrush"
    return "unknown"


# ---------------------------------------------------------------------------
# 谱面元素
# ---------------------------------------------------------------------------

_NOTE_RE = re.compile(r"^(Normal|Critical)(TraceFlick|Trace|Flick|Tap)Note$")


def single_spec(archetype: str):
    """单点音符 -> dict；不是单点返回 None。Head/Tail 由调用方先排除。"""
    fake = archetype.startswith("Fake")
    name = archetype[4:] if fake else archetype
    if name == "DamageNote":
        return None
    m = _NOTE_RE.match(name)
    if not m:
        return None
    kind, act = m.group(1), m.group(2)
    return {
        "fake": fake,
        "critical": kind == "Critical",
        "trace": act in ("Trace", "TraceFlick"),
        "flick": act in ("Flick", "TraceFlick"),
    }


_HEAD_RE = re.compile(r"^(Fake)?(Normal|Critical)Head(Tap|Trace|Flick|TraceFlick)Note$")
_TAIL_RE = re.compile(r"^(Fake)?(Normal|Critical)Tail(Tap|Trace|Flick|TraceFlick|Release)Note$")
_HEAD_ALIASES = {"NormalSlideStartNote", "CriticalSlideStartNote"}
_TAIL_ALIASES = {
    "NormalSlideEndNote",
    "NormalSlideEndFlickNote",
    "CriticalSlideEndNote",
    "CriticalSlideEndFlickNote",
    "TraceSlideEndNote",
}
_TICK_ALIASES = {
    "NormalTickNote",
    "CriticalTickNote",
    "NormalSlideTickNote",
    "CriticalSlideTickNote",
    "NormalAttachedSlideTickNote",
    "CriticalAttachedSlideTickNote",
}
_HIDDEN_ALIASES = {
    "TransientHiddenTickNote",
    "AnchorNote",
    "HiddenSlideTickNote",
    "IgnoredSlideTickNote",
}
_CONNECTOR_ALIASES = {"Connector", "NormalSlideConnector", "CriticalSlideConnector"}


def is_head(archetype: str) -> bool:
    return archetype in _HEAD_ALIASES or bool(_HEAD_RE.match(archetype))


def is_tail(archetype: str) -> bool:
    return archetype in _TAIL_ALIASES or bool(_TAIL_RE.match(archetype))


def is_tick(archetype: str) -> bool:
    return archetype in _TICK_ALIASES


def is_hidden(archetype: str) -> bool:
    return archetype in _HIDDEN_ALIASES


def is_connector(archetype: str) -> bool:
    return archetype in _CONNECTOR_ALIASES


def _flick_type(direction) -> int | None:
    # Sonolus FlickDirection: 0 up, 1 up-left, 2 up-right, 3 down, 4 down-left, 5 down-right
    # PJSK 只有上/左/右，向下的一律降级成上。
    if direction is None:
        return None
    table = {0: 1, 1: 3, 2: 4, 3: 1, 4: 3, 5: 4}
    return table.get(int(direction), 1)


# ---------------------------------------------------------------------------
# 转换主体
# ---------------------------------------------------------------------------


class Converter:
    def __init__(self, data: dict):
        self.data = data
        self.entities = [Entity(e) for e in data.get("entities") or []]
        self.by_name = {e.name: e for e in self.entities if e.name}
        self.family = detect_family(self.entities)
        # (tick, lane, width, type, speedRatio) -> channel 1
        self.notes: list[tuple[int, int, int, int, float]] = []
        # -> channel 5
        self.dirs: list[tuple[int, int, int, int, float]] = []
        self.slides: list[list[tuple[int, int, int, int]]] = []  # [(tick, lane, width, celltype)]
        # 变速：组名 -> [(beat, timescale, skip, ease, hideNotes)]
        self.groups: dict[str, list[tuple[float, float, float, int, bool]]] = {}
        self.time_scale_groups = 0
        self.warnings: list[str] = []
        self.counts = {"single": 0, "slide": 0, "slide_points": 0, "dropped": 0}
        self._warned = set()

    # -- helpers ---------------------------------------------------------

    def warn(self, msg: str):
        if msg not in self._warned:
            self._warned.add(msg)
            self.warnings.append(msg)

    def tick(self, beat) -> int:
        return int(round(float(beat) * TICKS_PER_BEAT))

    def lane_width(self, e: Entity):
        lane = e.num("lane")
        size = e.num("size")
        if lane is None or size is None:
            return None
        sus_lane = int(math.floor(float(lane) - float(size) + 8))
        sus_width = int(math.ceil(float(size) * 2))
        if sus_lane < MIN_LANE or sus_lane > MAX_LANE:
            clamped = min(MAX_LANE, max(MIN_LANE, sus_lane))
            self.warn(f"lane 超出 12 轨（lane={lane} size={size}）已夹到 {clamped}")
            sus_lane = clamped
        if sus_width < MIN_WIDTH or sus_width > MAX_WIDTH:
            clamped = min(MAX_WIDTH, max(MIN_WIDTH, sus_width))
            self.warn(f"width 超出 1..15（size={size}）已夹到 {clamped}")
            sus_width = clamped
        return sus_lane, sus_width

    # -- build -----------------------------------------------------------

    def build(self):
        self._collect_time_scales()
        self._collect_bpm()
        self._collect_singles()
        self._collect_slides()

    # -- 变速（timescale，见 SONOLUS-COMPAT.md §10）--------------------------
    #
    # 每个 `#TIMESCALE_GROUP` 是一条独立的变速时间轴（`first` 指向第一个
    # `#TIMESCALE_CHANGE`，每个点用 `next` 串下去），音符用 `#TIMESCALE_GROUP`
    # 指向自己所属的组。折算成**每条音符自己的 speedRatio**（SUS cell 后面那个
    # `,倍率`），不写全局 `#TIL00`：TIL 是全局的，会把没挂组的音符一起改掉。
    def _collect_time_scales(self):
        non_trivial = 0
        for e in self.entities:
            # 两套名字都认：Next-SEKAI 用 `#TIMESCALE_GROUP` + `#TIMESCALE_*`
            # 字段，NextRUSH+ / Chart Cyanvas 用 `TimeScaleGroup` + `timeScale`。
            if e.archetype not in ("#TIMESCALE_GROUP", "TimeScaleGroup"):
                continue
            points = []
            ref = e.ref("first")
            guard = 0
            while ref and guard < 4096:
                guard += 1
                change = self.by_name.get(ref)
                if change is None or change.archetype not in ("#TIMESCALE_CHANGE", "TimeScaleChange"):
                    break
                beat = float(change.num("#BEAT", 0.0))
                scale = float(change.num("#TIMESCALE", change.num("timeScale", 1.0)))
                skip = float(change.num("#TIMESCALE_SKIP", change.num("timeScaleSkip", 0.0)))
                ease = int(change.num("#TIMESCALE_EASE", change.num("timeScaleEase", 0.0)))
                hide = bool(change.num("hideNotes", 0.0))
                if not math.isfinite(scale) or scale <= 0:
                    self.warn("timescale 值非法，已按 1 处理")
                    scale = 1.0
                points.append((beat, scale, skip, ease, hide))
                ref = change.ref("next")
            points.sort(key=lambda p: p[0])
            if any(abs(p[1] - 1.0) > 1e-4 for p in points):
                non_trivial += 1
            if any(abs(p[2]) > 1e-6 for p in points):
                self.warn("timescale skip（视觉跳跃）SUS 表达不了，已忽略")
            if any(p[4] for p in points):
                self.warn("timescale hideNotes 不支持，那些音符仍会显示")
            self.groups[e.name] = points
        if non_trivial > 1:
            self.warn(f"有 {non_trivial} 个变速组，按音符逐条近似")
        self.time_scale_groups = non_trivial

    def speed_of(self, e: Entity) -> float:
        """音符所属变速组在这一刻的速度倍率（没组 = 1.0）。"""
        group = e.ref("#TIMESCALE_GROUP") or e.ref("timeScaleGroup")
        points = self.groups.get(group) if group else None
        if not points:
            return 1.0
        beat = float(e.num("#BEAT", 0.0))
        index = -1
        for i, p in enumerate(points):
            if p[0] <= beat + 1e-9:
                index = i
            else:
                break
        if index < 0:
            return points[0][1]
        cur = points[index]
        if index + 1 >= len(points):
            return cur[1]
        nxt = points[index + 1]
        span = nxt[0] - cur[0]
        t = min(1.0, max(0.0, (beat - cur[0]) / span)) if span > 1e-9 else 1.0
        # ease 语义照引擎：0 NONE / 38 IN_STEP 段内保持本点；39 OUT_STEP 直接用
        # 下一个点；40/41 中点跳变；1..37 平滑档按线性近似。
        ease = cur[3]
        if ease in (0, 38):
            return cur[1]
        if ease == 39:
            return nxt[1]
        if ease in (40, 41):
            return cur[1] if t < 0.5 else nxt[1]
        return cur[1] + (nxt[1] - cur[1]) * t

    def _collect_bpm(self):
        bpms = []
        for e in self.entities:
            if e.archetype in ("#BPM_CHANGE", "BPMChange"):
                beat = e.num("#BEAT")
                bpm = e.num("#BPM")
                if beat is not None and bpm is not None and float(bpm) > 0:
                    bpms.append((float(beat), float(bpm)))
        bpms.sort(key=lambda x: x[0])
        if not bpms:
            self.warn("没有 #BPM_CHANGE，按 120 BPM 处理")
            bpms = [(0.0, 120.0)]
        # 同一拍去重，保留最后一个
        dedup = {}
        for beat, bpm in bpms:
            dedup[beat] = bpm
        self.bpms = sorted(dedup.items())

    def _collect_singles(self):
        for e in self.entities:
            if is_head(e.archetype) or is_tail(e.archetype):
                continue
            spec = single_spec(e.archetype)
            if spec is None:
                continue
            if spec["fake"]:
                self.counts["dropped"] += 1
                continue
            tick = e.num("#BEAT")
            geom = self.lane_width(e)
            if tick is None or geom is None:
                self.counts["dropped"] += 1
                self.warn(f"{e.archetype} 缺 #BEAT/lane/size，已丢弃")
                continue
            lane, width = geom
            tap_type = 5 if spec["trace"] else 1
            if spec["critical"]:
                tap_type += 1
            self.notes.append((self.tick(tick), lane, width, tap_type, self.speed_of(e)))
            # 注意：LevelData 的 direction 字段是**每个音符都有**（缺省 0），
            # 不能拿它判断是不是 flick —— 只有 archetype 带 Flick 的才是。
            if spec["flick"]:
                dir_type = _flick_type(e.num("direction"))
                if dir_type is not None:
                    self.dirs.append((self.tick(tick), lane, width, dir_type, 1.0))
            self.counts["single"] += 1

    def _collect_slides(self):
        # 1) 用 Connector 建 head -> tail 的有向边
        succ: dict[str, str] = {}
        for e in self.entities:
            if not is_connector(e.archetype):
                continue
            head = e.ref("head") or e.ref("start")
            tail = e.ref("tail")
            if head and tail:
                succ[head] = tail

        # 2) 从每个 head 走链
        used = set()
        for e in self.entities:
            if not is_head(e.archetype):
                continue
            if e.name in used:
                continue
            chain = [e]
            used.add(e.name)
            cur = e.name
            guard = 0
            while cur in succ:
                nxt = succ[cur]
                nxt_e = self.by_name.get(nxt)
                if nxt_e is None:
                    self.warn(f"Connector 指向不存在的实体 {nxt}")
                    break
                if nxt in used:
                    self.warn("slide 连接成环，已截断")
                    break
                chain.append(nxt_e)
                used.add(nxt)
                cur = nxt
                guard += 1
                if guard > 4096:
                    self.warn("slide 链过长，已截断")
                    break

            points = [p for p in chain if self._is_slide_point(p)]
            if len(points) < 2:
                self.counts["dropped"] += 1
                self.warn(f"slide 在 beat {chain[0].num('#BEAT')} 只有 {len(points)} 个点，已丢弃")
                continue
            self._emit_slide(points)
            self.counts["slide"] += 1
            self.counts["slide_points"] += len(points)

    def _is_slide_point(self, e: Entity) -> bool:
        return is_head(e.archetype) or is_tail(e.archetype) or is_tick(e.archetype) or is_hidden(e.archetype)

    def _emit_slide(self, points: list[Entity]):
        cells = []
        for idx, p in enumerate(points):
            beat = p.num("#BEAT")
            geom = self.lane_width(p)
            if beat is None or geom is None:
                self.warn(f"slide 点 {p.archetype} 缺 #BEAT/lane/size，已跳过")
                continue
            lane, width = geom
            tick = self.tick(beat)
            first, last = idx == 0, idx == len(points) - 1
            if first:
                cell = 1
            elif last:
                cell = 2
            elif is_hidden(p.archetype):
                cell = 5
            else:
                cell = 3
            cells.append((tick, lane, width, cell))

            # head / tail 的点击判定单独写进 tap 通道（和官方 SUS 一致）
            if first or last:
                self._emit_slide_endpoint_tap(p, tick, lane, width, first)

        if cells:
            self.slides.append(cells)

    def _emit_slide_endpoint_tap(self, p: Entity, tick: int, lane: int, width: int, first: bool):
        arch = p.archetype
        fake = arch.startswith("Fake")
        if fake:
            self.counts["dropped"] += 1
            return
        trace = "Trace" in arch
        critical = "Critical" in arch
        tap_type = 5 if trace else 1
        if critical:
            tap_type += 1
        # Release/Tap 的普通尾判不额外写 tap：官方 SUS 里 release 靠 slide type 2
        if first or trace or critical or "Flick" in arch:
            self.notes.append((tick, lane, width, tap_type, self.speed_of(p)))
        if "Flick" in arch:
            dir_type = _flick_type(p.num("direction"))
            if dir_type is not None:
                self.dirs.append((tick, lane, width, dir_type, 1.0))


# ---------------------------------------------------------------------------
# SUS 输出
# ---------------------------------------------------------------------------


def _b36(n: int) -> str:
    if n < 0:
        raise ValueError("negative base36")
    if n == 0:
        return "0"
    out = []
    while n:
        out.append(BASE36[n % 36])
        n //= 36
    return "".join(reversed(out))


def _fmt(value) -> str:
    """SUS 里的数字：整数不带小数点。"""
    f = float(value)
    if f == int(f):
        return str(int(f))
    return repr(f)


def _cell_lines(entries: list[tuple[int, str]]) -> dict[int, str]:
    """把 (tick, cell) 按小节打包成 SUS 数据串。"""
    by_measure: dict[int, list[tuple[int, str]]] = {}
    for tick, cell in entries:
        m, off = divmod(tick, MEASURE_TICKS)
        by_measure.setdefault(m, []).append((off, cell))

    out = {}
    for m, items in by_measure.items():
        g = MEASURE_TICKS
        for off, _ in items:
            g = math.gcd(off, g)
        count = MEASURE_TICKS // g
        cells = ["00"] * count
        for off, cell in items:
            idx = (off % MEASURE_TICKS) // g
            if cells[idx] == "00":
                cells[idx] = cell
        out[m] = "".join(cells)
    return out


def _assign_slide_channels(slides: list[list[tuple[int, int, int, int]]]) -> list[int]:
    """给每条 slide 分一个 '3' 通道号（单个 base36 位）。相邻不重叠的可以复用。"""
    free_at: list[int] = []  # 每个 channel 上一个 slide 的结束 tick
    result = []
    for cells in slides:
        start = cells[0][0]
        end = cells[-1][0]
        chosen = None
        for ch, last_end in enumerate(free_at):
            if last_end < start:
                chosen = ch
                free_at[ch] = end
                break
        if chosen is None:
            chosen = len(free_at)
            free_at.append(end)
        result.append(chosen)
    return result


def write_sus(conv: Converter, title: str, artist: str, designer: str,
              difficulty: int, level: str, wave_offset) -> str:
    lines: list[str] = []
    lines.append("This file was generated by CppSekai sonolus2sus (lossy, see SONOLUS-COMPAT.md)")
    lines.append("")
    lines.append(f'#TITLE "{title}"')
    lines.append(f'#ARTIST "{artist}"')
    lines.append(f'#DESIGNER "{designer}"')
    lines.append(f"#DIFFICULTY {difficulty}")
    lines.append(f"#PLAYLEVEL {level}")
    lines.append('#WAVE ""')
    lines.append(f"#WAVEOFFSET {_fmt(wave_offset or 0)}")
    lines.append(f'#REQUEST "ticks_per_beat {TICKS_PER_BEAT}"')
    lines.append("")
    lines.append(f"#00002: {BEATS_PER_MEASURE}")
    lines.append("")

    # BPM 定义与摆放
    bpm_ids: dict[float, str] = {}
    for _, bpm in conv.bpms:
        if bpm not in bpm_ids:
            bpm_ids[bpm] = _b36(len(bpm_ids) + 1).rjust(2, "0")
    for bpm, ident in bpm_ids.items():
        lines.append(f"#BPM{ident}: {_fmt(bpm)}")
    lines.append("")

    bpm_entries = []
    for beat, bpm in conv.bpms:
        bpm_entries.append((conv.tick(beat), bpm_ids[bpm]))
    for m, data in sorted(_cell_lines(bpm_entries).items()):
        if m > 999:
            conv.warn(f"BPM 在第 {m} 小节，超过 SUS 的 999 小节上限")
            continue
        lines.append(f"#{m:03d}08: {data}")
    lines.append("")

    return _assemble(conv, lines)


def _cell_text(cell_type: int, width: int, speed: float = 1.0) -> str:
    """SUS cell：`类型+宽度`，变速时追加 `,倍率`。

    ⚠ 倍率后面**必须跟一个空格**：核心读倍率时一直读到空白或逗号为止，而 cell
    是两字符紧挨着写的 —— `12,2` 后面紧跟下一格的 `00` 会被读成 200。
    通道 3（slide）上不写倍率：核心按 (tick,lane,width) 把倍率记在音符上，
    长条的子和中继都沿用它父节点（头）的值，往 slide cell 上写会让核心报
    "Invalid hold note"（实测）。
    """
    text = f"{cell_type}{_b36(width)}"
    if abs(speed - 1.0) > 1e-4:
        text += f",{speed:.4g} "
    return text


def _assemble(conv: Converter, lines: list[str]) -> str:
    # 按 (小节, 通道前缀 + lane [+ slide 通道]) 归组
    tap_entries: dict[tuple[int, str], list[tuple[int, str]]] = {}
    for tick, lane, width, tap_type, speed in conv.notes:
        m, _ = divmod(tick, MEASURE_TICKS)
        tap_entries.setdefault((m, f"1{_b36(lane)}"), []).append((tick, _cell_text(tap_type, width, speed)))

    dir_entries: dict[tuple[int, str], list[tuple[int, str]]] = {}
    for tick, lane, width, dir_type, speed in conv.dirs:
        m, off = divmod(tick, MEASURE_TICKS)
        dir_entries.setdefault((m, f"5{_b36(lane)}"), []).append((tick, _cell_text(dir_type, width, speed)))

    channels = _assign_slide_channels(conv.slides)
    slide_entries: dict[tuple[int, str], list[tuple[int, str]]] = {}
    for cells, ch in zip(conv.slides, channels):
        ch_digit = _b36(ch)
        for tick, lane, width, cell in cells:
            m, off = divmod(tick, MEASURE_TICKS)
            slide_entries.setdefault((m, f"3{_b36(lane)}{ch_digit}"), []).append((tick, f"{cell}{_b36(width)}"))

    merged: dict[int, list[str]] = {}
    for (m, info), entries in list(tap_entries.items()) + list(dir_entries.items()) + list(slide_entries.items()):
        data = _cell_lines(entries).get(m)
        if data:
            merged.setdefault(m, []).append(f"#{m:03d}{info}:{data}")

    for m in sorted(merged):
        if m > 999:
            conv.warn(f"音符在第 {m} 小节，超过 SUS 的 999 小节上限，后面的音符未写出")
            continue
        lines.extend(merged[m])
    lines.append("")
    return "\n".join(lines) + "\n"


# ---------------------------------------------------------------------------
# CLI
# ---------------------------------------------------------------------------


def main(argv=None) -> int:
    # Windows 控制台默认 cp936，警告里的中文会变乱码
    try:
        sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    except Exception:
        pass
    ap = argparse.ArgumentParser(description="Convert Sonolus LevelData (Next-SEKAI / NextRUSH+) to PJSK SUS.")
    ap.add_argument("input", help="level.json / .json.gz / .nsld / .scp / .nxsp / .oskp")
    ap.add_argument("-o", "--output", help="output .sus (default: alongside input)")
    ap.add_argument("--title", default="")
    ap.add_argument("--artist", default="")
    ap.add_argument("--designer", default="sonolus2sus")
    ap.add_argument("--difficulty", type=int, default=0, help="0..4 (easy..master)")
    ap.add_argument("--level", default="")
    ap.add_argument("--report", action="store_true", help="print statistics and warnings")
    args = ap.parse_args(argv)

    data = read_level_data(args.input)
    conv = Converter(data)
    conv.build()

    out = args.output or (args.input.rsplit(".", 1)[0] + ".sus")
    text = write_sus(
        conv, args.title, args.artist, args.designer, args.difficulty, args.level,
        data.get("bgmOffset", 0.0),
    )
    with open(out, "w", encoding="utf-8", newline="\n") as fh:
        fh.write(text)

    if args.report:
        print(f"family      : {conv.family}")
        print(f"entities    : {len(conv.entities)}")
        print(f"single      : {conv.counts['single']}")
        print(f"slides      : {conv.counts['slide']} ({conv.counts['slide_points']} points)")
        print(f"dropped     : {conv.counts['dropped']}")
        print(f"bpm changes : {len(conv.bpms)}")
        print(f"timescale   : {conv.time_scale_groups} group(s) -> per-note speedRatio")
        for w in conv.warnings:
            print(f"  warning: {w}")
    print(f"wrote {out} ({len(text)} chars)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
