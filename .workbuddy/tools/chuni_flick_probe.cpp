// 中二节奏手台「空键 Flick」的无头判定探针。
//
// 手台没有滑动方向，flickAny() 把一次空键按键翻译成"朝任意方向甩一下"。
// 这里直接喂打包好的 HitEvent，检查它挑的是不是时间上最近的那个 Flick、
// 左/右箭头能不能清、双押能不能连按两下清掉、窗口外是不是什么都不做。
//
// 编译（在仓库根目录）：
//   toolchain/zig014/zig-x86_64-windows-0.14.1/zig.exe c++ -std=c++20 -O2 \
//       -I. -Iplatform game/Judgement.cpp platform/Log.cpp \
//       .workbuddy/tools/chuni_flick_probe.cpp -o build/chuni_flick_probe.exe
// 运行：./build/chuni_flick_probe.exe
#include "game/Judgement.hpp"

#include <cmath>
#include <cstdio>
#include <vector>

namespace
{
int gFailures = 0;

void expect(bool ok, const char* what)
{
    if (ok)
    {
        std::printf("  ok   %s\n", what);
        return;
    }
    ++gFailures;
    std::printf("  FAIL %s\n", what);
}

bool near(float a, float b)
{
    return std::fabs(a - b) < 0.001f;
}
} // namespace

int main()
{
    // Packed HitEvent: time, center, width, kind, flags, endTime, volume.
    // kind 0 = tap, 2 = flick. flags bits 1-2 = FlickDir (0 up/default,
    // 2 left, 3 right).
    std::vector<float> events{
        1.00f, -5.5f, 1.0f, 0.0f, 0.0f, -1.0f, 1.0f, // tap, lane 0
        1.50f, 0.5f, 1.0f, 2.0f, 0.0f, -1.0f, 1.0f,  // up flick, lane 6
        2.00f, 5.5f, 1.0f, 2.0f, 4.0f, -1.0f, 1.0f,  // LEFT flick, lane 11
        3.00f, -3.5f, 1.0f, 2.0f, 0.0f, -1.0f, 1.0f, // two flicks, same time
        3.00f, 3.5f, 1.0f, 2.0f, 0.0f, -1.0f, 1.0f,
        4.00f, -5.5f, 1.0f, 2.0f, 0.0f, -1.0f, 1.0f, // isolated flick, lane 0
    };

    game::JudgementEngine judge;
    judge.load(events.data(), static_cast<int>(events.size() / 7));

    std::printf("[chuni] flickAny probe\n");

    game::Judge r = judge.flickAny(1.00f);
    expect(r == game::Judge::None, "a tap-only moment does not clear anything");

    r = judge.flickAny(1.50f);
    expect(r == game::Judge::Perfect, "on-time blank-key flick = PERFECT");
    expect(near(judge.stats().lastHitCenter, 0.5f), "it hit the flick, not the tap");
    expect(judge.stats().hitCount == 1, "one hit counted");

    r = judge.flickAny(2.00f);
    expect(r == game::Judge::Perfect, "a LEFT arrow flick also clears directionless");
    expect(near(judge.stats().lastHitCenter, 5.5f), "left flick was the one hit");

    // Same-time chord: one press each, left first, then right.
    r = judge.flickAny(3.00f);
    expect(r != game::Judge::None && near(judge.stats().lastHitCenter, -3.5f),
        "flick chord: first press hits the left note");
    r = judge.flickAny(3.00f);
    expect(r != game::Judge::None && near(judge.stats().lastHitCenter, 3.5f),
        "flick chord: second press hits the right note");
    r = judge.flickAny(3.00f);
    expect(r == game::Judge::None, "a third press has nothing left to hit");

    // Outside the (asymmetric) flick BAD window: nothing may be cleared.
    r = judge.flickAny(3.80f); // 200 ms early, window is 125 ms
    expect(r == game::Judge::None, "200 ms early -> None");
    r = judge.flickAny(4.20f); // 200 ms late, window is 141.7 ms
    expect(r == game::Judge::None, "200 ms late -> None");

    // Never a positive result when no flick is anywhere near.
    r = judge.flickAny(10.0f);
    expect(r == game::Judge::None, "empty field -> None");

    if (gFailures != 0)
    {
        std::printf("[chuni] %d failure(s)\n", gFailures);
        return 1;
    }
    std::printf("[chuni] all good\n");
    return 0;
}
