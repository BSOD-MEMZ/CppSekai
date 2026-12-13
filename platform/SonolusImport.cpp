// CppSekai - Sonolus chart import. See SONOLUS-COMPAT.md for the spec notes and
// for the list of things this deliberately throws away.
//
// The conversion itself is a C++ port of .workbuddy/tools/sonolus2sus.py (the
// Python tool that was validated against a real chart on 2026-12-06). Keep the
// two in step when the mapping changes: the Python one is still the fastest way
// to inspect a level file from a terminal.
#include "platform/SonolusImport.hpp"

#include "path_utf8.hpp"
#include "platform/Inflate.hpp"
#include "platform/Log.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <numeric>
#include <set>
#include <stdexcept>
#include <string_view>
#include <unordered_map>

namespace platform::sonolus
{
namespace
{

namespace fs = std::filesystem;

constexpr int kTicksPerBeat = 480;
constexpr int kBeatsPerMeasure = 4;
constexpr int kMeasureTicks = kTicksPerBeat * kBeatsPerMeasure;
constexpr int kMinLane = 2;
constexpr int kMaxLane = 13;
constexpr int kMinWidth = 1;
constexpr int kMaxWidth = 15;
constexpr const char* kBase36 = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ";

// ---------------------------------------------------------------------------
// Bytes in / bytes out
// ---------------------------------------------------------------------------

bool readFileBytes(const fs::path& path, std::vector<std::uint8_t>& out, std::string& error)
{
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        error = "cannot open " + path_utf8::fromPath(path);
        return false;
    }
    file.seekg(0, std::ios::end);
    const std::streamoff size = file.tellg();
    if (size < 0) {
        error = "cannot size " + path_utf8::fromPath(path);
        return false;
    }
    file.seekg(0, std::ios::beg);
    out.resize(static_cast<std::size_t>(size));
    if (size > 0 && !file.read(reinterpret_cast<char*>(out.data()), size)) {
        error = "cannot read " + path_utf8::fromPath(path);
        return false;
    }
    return true;
}

std::string bytesToText(const std::vector<std::uint8_t>& bytes)
{
    std::size_t start = 0;
    // UTF-8 BOM: nlohmann rejects it, and so does every writer that emits one.
    if (bytes.size() >= 3 && bytes[0] == 0xEF && bytes[1] == 0xBB && bytes[2] == 0xBF) {
        start = 3;
    }
    return std::string(reinterpret_cast<const char*>(bytes.data()) + start, bytes.size() - start);
}

// ---------------------------------------------------------------------------
// zip (.scp / .nxsp / .oskp): central directory only - local headers may carry
// sizes in a data descriptor, the central directory never does.
// ---------------------------------------------------------------------------

struct ZipEntry
{
    std::string name;
    std::uint16_t method = 0;
    std::uint32_t compressedSize = 0;
    std::uint32_t uncompressedSize = 0;
    std::uint32_t localOffset = 0;
};

std::uint16_t le16(const std::uint8_t* p)
{
    return static_cast<std::uint16_t>(p[0]) | static_cast<std::uint16_t>(p[1] << 8);
}

std::uint32_t le32(const std::uint8_t* p)
{
    return static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8)
        | (static_cast<std::uint32_t>(p[2]) << 16) | (static_cast<std::uint32_t>(p[3]) << 24);
}

bool listZip(const std::vector<std::uint8_t>& raw, std::vector<ZipEntry>& entries, std::string& error)
{
    entries.clear();
    if (raw.size() < 22) {
        error = "zip: file too short";
        return false;
    }
    std::size_t eocd = std::string::npos;
    const std::size_t lowest = raw.size() > 66000 ? raw.size() - 66000 : 0;
    for (std::size_t i = raw.size() - 22 + 1; i-- > lowest;) {
        if (le32(&raw[i]) == 0x06054b50u) {
            eocd = i;
            break;
        }
    }
    if (eocd == std::string::npos) {
        error = "zip: no end-of-central-directory record";
        return false;
    }
    const std::uint16_t count = le16(&raw[eocd + 10]);
    const std::uint32_t cdOffset = le32(&raw[eocd + 16]);
    if (cdOffset >= raw.size()) {
        error = "zip: central directory out of range";
        return false;
    }
    std::size_t pos = cdOffset;
    for (std::uint16_t i = 0; i < count; ++i) {
        if (pos + 46 > raw.size() || le32(&raw[pos]) != 0x02014b50u) {
            error = "zip: bad central directory entry";
            return false;
        }
        ZipEntry entry;
        entry.method = le16(&raw[pos + 10]);
        entry.compressedSize = le32(&raw[pos + 20]);
        entry.uncompressedSize = le32(&raw[pos + 24]);
        const std::uint16_t nameLen = le16(&raw[pos + 28]);
        const std::uint16_t extraLen = le16(&raw[pos + 30]);
        const std::uint16_t commentLen = le16(&raw[pos + 32]);
        entry.localOffset = le32(&raw[pos + 42]);
        if (pos + 46 + nameLen > raw.size()) {
            error = "zip: truncated entry name";
            return false;
        }
        entry.name.assign(reinterpret_cast<const char*>(&raw[pos + 46]), nameLen);
        pos += 46u + nameLen + extraLen + commentLen;
        entries.push_back(std::move(entry));
    }
    return true;
}

bool readZipEntry(const std::vector<std::uint8_t>& raw, const ZipEntry& entry, std::vector<std::uint8_t>& out,
    std::string& error)
{
    out.clear();
    if (entry.localOffset + 30 > raw.size() || le32(&raw[entry.localOffset]) != 0x04034b50u) {
        error = "zip: bad local header for " + entry.name;
        return false;
    }
    const std::uint16_t nameLen = le16(&raw[entry.localOffset + 26]);
    const std::uint16_t extraLen = le16(&raw[entry.localOffset + 28]);
    const std::size_t dataStart = entry.localOffset + 30u + nameLen + extraLen;
    if (dataStart + entry.compressedSize > raw.size()) {
        error = "zip: truncated data for " + entry.name;
        return false;
    }
    if (entry.method == 0) {
        out.assign(raw.begin() + static_cast<std::ptrdiff_t>(dataStart),
            raw.begin() + static_cast<std::ptrdiff_t>(dataStart + entry.compressedSize));
        return true;
    }
    if (entry.method == 8) {
        std::string inflateError;
        if (!inflate::raw(&raw[dataStart], entry.compressedSize, out, inflateError)) {
            error = "zip: " + entry.name + ": " + inflateError;
            return false;
        }
        return true;
    }
    error = "zip: " + entry.name + ": unsupported compression method";
    return false;
}

// ---------------------------------------------------------------------------
// Number formatting. SUS cells are integers; #BPM / #WAVEOFFSET may be floats.
// Python's repr() prints the shortest string that round-trips, and the Python
// tool's output is the reference this port is diffed against, so match it.
// ---------------------------------------------------------------------------

std::string formatNumber(double value)
{
    if (std::isfinite(value) && value == std::floor(value) && std::fabs(value) < 1.0e15) {
        char buffer[32];
        std::snprintf(buffer, sizeof(buffer), "%lld", static_cast<long long>(value));
        return buffer;
    }
    char buffer[64];
    for (int precision = 1; precision <= 17; ++precision) {
        std::snprintf(buffer, sizeof(buffer), "%.*g", precision, value);
        if (std::strtod(buffer, nullptr) == value) {
            return buffer;
        }
    }
    std::snprintf(buffer, sizeof(buffer), "%.17g", value);
    return buffer;
}

// SUS 的 `,倍率`：短、稳定、不出现科学计数法（核心用 strtof 读）。
std::string formatSpeed(double value)
{
    char buffer[32];
    std::snprintf(buffer, sizeof(buffer), "%.4g", value);
    return buffer;
}

std::string base36(int value)
{
    if (value <= 0) {
        return "0";
    }
    std::string out;
    while (value > 0) {
        out.insert(out.begin(), kBase36[value % 36]);
        value /= 36;
    }
    return out;
}

// ---------------------------------------------------------------------------
// LevelData entity access
// ---------------------------------------------------------------------------

struct Entity
{
    std::string archetype;
    std::string name;
    std::unordered_map<std::string, double> numbers;
    std::unordered_map<std::string, std::string> refs;

    double number(const char* key, double fallback = std::nan("")) const
    {
        const auto it = numbers.find(key);
        return it == numbers.end() ? fallback : it->second;
    }

    std::string ref(const char* key) const
    {
        const auto it = refs.find(key);
        return it == refs.end() ? std::string{} : it->second;
    }
};

// --- archetype classification (mirrors sonolus2sus.py §3) ------------------

enum class NoteAction
{
    Tap,
    Flick,
    Trace,
    TraceFlick,
};

bool actionFromWord(const std::string& word, NoteAction& action)
{
    if (word == "Tap") {
        action = NoteAction::Tap;
    } else if (word == "Flick") {
        action = NoteAction::Flick;
    } else if (word == "Trace") {
        action = NoteAction::Trace;
    } else if (word == "TraceFlick") {
        action = NoteAction::TraceFlick;
    } else {
        return false;
    }
    return true;
}

bool isTraceAction(NoteAction action)
{
    return action == NoteAction::Trace || action == NoteAction::TraceFlick;
}

bool isFlickAction(NoteAction action)
{
    return action == NoteAction::Flick || action == NoteAction::TraceFlick;
}

// `Fake(Normal|Critical)(Tap|Flick|Trace|TraceFlick)Note`
bool parseSingleArchetype(const std::string& archetype, bool& fake, bool& critical, NoteAction& action)
{
    std::string_view rest(archetype);
    fake = false;
    if (rest.substr(0, 4) == "Fake") {
        rest.remove_prefix(4);
        fake = true;
    }
    if (rest.substr(0, 6) == "Normal") {
        critical = false;
        rest.remove_prefix(6);
    } else if (rest.substr(0, 8) == "Critical") {
        critical = true;
        rest.remove_prefix(8);
    } else {
        return false;
    }
    if (rest == "DamageNote") {
        return false;
    }
    const std::size_t noteAt = rest.rfind("Note");
    if (noteAt == std::string_view::npos || noteAt + 4 != rest.size()) {
        return false;
    }
    return actionFromWord(std::string(rest.substr(0, noteAt)), action);
}

bool isHeadArchetype(const std::string& archetype)
{
    if (archetype == "NormalSlideStartNote" || archetype == "CriticalSlideStartNote") {
        return true;
    }
    std::string_view rest(archetype);
    if (rest.substr(0, 4) == "Fake") {
        rest.remove_prefix(4);
    }
    if (rest.substr(0, 6) == "Normal") {
        rest.remove_prefix(6);
    } else if (rest.substr(0, 8) == "Critical") {
        rest.remove_prefix(8);
    } else {
        return false;
    }
    if (rest.substr(0, 4) != "Head") {
        return false;
    }
    rest.remove_prefix(4);
    if (rest.size() < 5 || rest.substr(rest.size() - 4) != "Note") {
        return false;
    }
    NoteAction action{};
    return actionFromWord(std::string(rest.substr(0, rest.size() - 4)), action);
}

bool isTailArchetype(const std::string& archetype)
{
    static const std::set<std::string> kAliases{"NormalSlideEndNote", "NormalSlideEndFlickNote",
        "CriticalSlideEndNote", "CriticalSlideEndFlickNote", "TraceSlideEndNote"};
    if (kAliases.count(archetype) != 0) {
        return true;
    }
    std::string_view rest(archetype);
    if (rest.substr(0, 4) == "Fake") {
        rest.remove_prefix(4);
    }
    if (rest.substr(0, 6) == "Normal") {
        rest.remove_prefix(6);
    } else if (rest.substr(0, 8) == "Critical") {
        rest.remove_prefix(8);
    } else {
        return false;
    }
    if (rest.substr(0, 4) != "Tail") {
        return false;
    }
    rest.remove_prefix(4);
    if (rest.size() < 5 || rest.substr(rest.size() - 4) != "Note") {
        return false;
    }
    const std::string word(rest.substr(0, rest.size() - 4));
    if (word == "Release") {
        return true;
    }
    NoteAction action{};
    return actionFromWord(word, action);
}

bool isTickArchetype(const std::string& archetype)
{
    static const std::set<std::string> kAliases{"NormalTickNote", "CriticalTickNote", "NormalSlideTickNote",
        "CriticalSlideTickNote", "NormalAttachedSlideTickNote", "CriticalAttachedSlideTickNote"};
    return kAliases.count(archetype) != 0;
}

bool isHiddenArchetype(const std::string& archetype)
{
    static const std::set<std::string> kAliases{
        "TransientHiddenTickNote", "AnchorNote", "HiddenSlideTickNote", "IgnoredSlideTickNote"};
    return kAliases.count(archetype) != 0;
}

bool isConnectorArchetype(const std::string& archetype)
{
    return archetype == "Connector" || archetype == "NormalSlideConnector" || archetype == "CriticalSlideConnector";
}

// Sonolus FlickDirection: 0 up, 1 up-left, 2 up-right, 3 down, 4 down-left,
// 5 down-right. PJSK only has up/left/right; downwards degrades to up.
int flickTypeFromDirection(double direction)
{
    const int value = static_cast<int>(direction);
    switch (value) {
    case 1:
    case 4:
        return 3; // left
    case 2:
    case 5:
        return 4; // right
    default:
        return 1; // up
    }
}

// ---------------------------------------------------------------------------
// LevelData -> SUS
// ---------------------------------------------------------------------------

struct Cell
{
    int tick = 0;
    int lane = 0;
    int width = 1;
    int type = 1;
    // 变速：Sonolus timescale 组在这条音符时刻的滚动速度倍率。写进 SUS 的
    // cell 后面（`12,2`），核心的 getEffectiveSpeedRatio 直接吃它。
    double speed = 1.0;
};

// 一个 timescale 组里的一个变速点（SONOLUS-COMPAT.md §10）。
// 组由 `#TIMESCALE_GROUP.first` 指向第一个点、每个点的 `next` 指向下一个。
struct TimeScaleChange
{
    double beat = 0.0;
    double timescale = 1.0;
    double skip = 0.0; // 视觉跳跃（秒），SUS 表达不了
    int ease = 0;
    bool hideNotes = false;
};

struct TimeScaleGroup
{
    std::vector<TimeScaleChange> changes; // 按 beat 升序
    bool hasSkip = false;
    bool hidesNotes = false;

    // 这个组在某个 beat 上的速度倍率。`ease` 的语义照抄引擎
    // （sekai/lib/timescale_math.py speed_at）：
    //   0 NONE / 38 IN_STEP -> 段内保持本点的值（到下一个点才跳）
    //   39 OUT_STEP         -> 段内直接是下一个点的值
    //   40 IN_OUT_STEP / 41 OUT_IN_STEP -> 中点是跳变点
    //   1..37 平滑档        -> 这里按线性插值近似（引擎是按 ease 曲线积分，
    //                          两者在屏幕上的差别基本看不出来）
    double speedAt(double beat) const
    {
        if (changes.empty()) {
            return 1.0;
        }
        std::size_t index = 0;
        bool found = false;
        for (std::size_t i = 0; i < changes.size(); ++i) {
            if (changes[i].beat <= beat + 1.0e-9) {
                index = i;
                found = true;
            } else {
                break;
            }
        }
        if (!found) {
            return changes.front().timescale; // 第一个变速点之前
        }
        const TimeScaleChange& current = changes[index];
        if (index + 1 >= changes.size()) {
            return current.timescale;
        }
        const TimeScaleChange& next = changes[index + 1];
        const double span = next.beat - current.beat;
        const double t = span > 1e-9 ? std::clamp((beat - current.beat) / span, 0.0, 1.0) : 1.0;
        switch (current.ease) {
        case 0: // NONE：在点上就切成新值
        case 38: // IN_STEP：拉到下一个点才跳
            return current.timescale;
        case 39: // OUT_STEP：一开始就是下一个值
            return next.timescale;
        case 40:
        case 41:
            return t < 0.5 ? current.timescale : next.timescale;
        default:
            return current.timescale + (next.timescale - current.timescale) * t;
        }
    }
};

class LevelDataConverter
{
public:
    explicit LevelDataConverter(const nlohmann::json& root)
    {
        const auto entities = root.find("entities");
        if (entities == root.end() || !entities->is_array()) {
            throw std::runtime_error("not a Sonolus LevelData (missing 'entities')");
        }
        for (const auto& item : *entities) {
            Entity entity;
            if (!item.is_object()) {
                continue;
            }
            entity.archetype = item.value("archetype", std::string{});
            if (item.contains("name") && item["name"].is_string()) {
                entity.name = item["name"].get<std::string>();
            } else if (item.contains("ref") && item["ref"].is_string()) {
                entity.name = item["ref"].get<std::string>();
            }
            const auto data = item.find("data");
            if (data != item.end() && data->is_array()) {
                for (const auto& field : *data) {
                    if (!field.is_object()) {
                        continue;
                    }
                    const std::string key = field.value("name", std::string{});
                    if (key.empty()) {
                        continue;
                    }
                    if (field.contains("value") && field["value"].is_number()) {
                        entity.numbers[key] = field["value"].get<double>();
                    }
                    // 两个都收：真实数据里一个字段只会带 value 或 ref，但
                    // 手工改过的谱面两种都留过（value 是旧的 -1，ref 才是链），
                    // 只认一个会让变速链在第一个点断掉。
                    if (field.contains("ref") && field["ref"].is_string()) {
                        entity.refs[key] = field["ref"].get<std::string>();
                    }
                }
            }
            entities_.push_back(std::move(entity));
        }
        for (const Entity& entity : entities_) {
            if (!entity.name.empty() && byName_.find(entity.name) == byName_.end()) {
                byName_[entity.name] = &entity;
            }
        }
        family_ = detectFamily();
        for (const Entity& entity : entities_) {
            if (entity.archetype != "#TIMESCALE_CHANGE" && entity.archetype != "TimeScaleChange") {
                continue;
            }
            const double value = entity.number("#TIMESCALE", entity.number("timeScale", 1.0));
            if (std::isfinite(value) && std::fabs(value - 1.0) > 1.0e-4) {
                hasTimeScale_ = true;
            }
        }
        collectTimeScales();
    }

    void build()
    {
        collectBpm();
        collectSingles();
        collectSlides();
    }

    std::string writeSus(const std::string& title, const std::string& artist, const std::string& designer,
        int difficulty, const std::string& level, double waveOffset)
    {
        std::vector<std::string> lines;
        lines.emplace_back("This file was generated by CppSekai sonolus2sus (lossy, see SONOLUS-COMPAT.md)");
        lines.emplace_back();
        lines.push_back("#TITLE \"" + title + "\"");
        lines.push_back("#ARTIST \"" + artist + "\"");
        lines.push_back("#DESIGNER \"" + designer + "\"");
        lines.push_back("#DIFFICULTY " + std::to_string(difficulty));
        lines.push_back("#PLAYLEVEL " + level);
        lines.emplace_back("#WAVE \"\"");
        lines.push_back("#WAVEOFFSET " + formatNumber(waveOffset));
        lines.push_back("#REQUEST \"ticks_per_beat " + std::to_string(kTicksPerBeat) + "\"");
        lines.emplace_back();
        lines.push_back("#00002: " + std::to_string(kBeatsPerMeasure));
        lines.emplace_back();

        // BPM definitions (deduplicated by value, #BPM01.. in first-use order)
        std::vector<std::pair<double, std::string>> bpmIds;
        auto bpmId = [&](double value) -> std::string {
            for (const auto& item : bpmIds) {
                if (item.first == value) {
                    return item.second;
                }
            }
            std::string id = base36(static_cast<int>(bpmIds.size()) + 1);
            while (id.size() < 2) {
                id.insert(id.begin(), '0');
            }
            bpmIds.emplace_back(value, id);
            return id;
        };
        for (const auto& change : bpms_) {
            bpmId(change.second);
        }
        for (const auto& [value, id] : bpmIds) {
            lines.push_back("#BPM" + id + ": " + formatNumber(value));
        }
        lines.emplace_back();

        std::vector<std::pair<int, std::string>> bpmCells;
        for (const auto& change : bpms_) {
            bpmCells.emplace_back(tickOf(change.first), bpmId(change.second));
        }
        for (const auto& [measure, data] : cellLines(bpmCells)) {
            if (measure > 999) {
                warn("BPM 超过 SUS 的 999 小节上限");
                continue;
            }
            char header[16];
            std::snprintf(header, sizeof(header), "#%03d08: ", measure);
            lines.push_back(std::string(header) + data);
        }
        lines.emplace_back();

        assemble(lines);
        std::string text;
        for (const std::string& line : lines) {
            text += line;
            text += '\n';
        }
        return text;
    }

    const std::vector<std::string>& warnings() const { return warnings_; }
    const std::string& family() const { return family_; }
    // True when the chart actually changes its scroll speed. SUS cannot express
    // that, and it is the one lossy point a player can feel - P4 says so.
    bool hasTimeScale() const { return hasTimeScale_; }
    // 真正参与换算的变速组数（>0 表示这张谱有变速，且已经写进 speedRatio）。
    int timeScaleGroups() const { return timeScaleGroups_; }
    // `hideNotes` 的暗转区间（tick 对，[start, end)）。判定照常，只是不画。
    const std::vector<std::pair<int, int>>& hiddenWindows() const { return hiddenWindows_; }
    int singleNotes() const { return singleCount_; }
    int slides() const { return slideCount_; }
    int slidePoints() const { return slidePointCount_; }
    int dropped() const { return dropped_; }
    int bpmChanges() const { return static_cast<int>(bpms_.size()); }

private:
    // -- helpers ------------------------------------------------------------

    void warn(const std::string& message)
    {
        if (warned_.insert(message).second) {
            warnings_.push_back(message);
        }
    }

    int tickOf(double beat) const
    {
        return static_cast<int>(std::llround(beat * kTicksPerBeat));
    }

    std::string detectFamily() const
    {
        bool nextSekai = false;
        bool nextRush = false;
        for (const Entity& entity : entities_) {
            if (entity.numbers.count("#TIMESCALE_GROUP") != 0 || entity.archetype == "#TIMESCALE_CHANGE") {
                nextSekai = true;
            }
            if (entity.numbers.count("timeScaleGroup") != 0 || entity.archetype == "TimeScaleChange") {
                nextRush = true;
            }
        }
        if (nextSekai) {
            return "next-sekai";
        }
        if (nextRush) {
            return "nextrush";
        }
        return "unknown";
    }

    // Centre + half width (LevelData) -> SUS lane 2..13 + width 1..15.
    bool laneWidth(const Entity& entity, int& lane, int& width)
    {
        const double centre = entity.number("lane");
        const double halfWidth = entity.number("size");
        if (std::isnan(centre) || std::isnan(halfWidth)) {
            return false;
        }
        lane = static_cast<int>(std::floor(centre - halfWidth + 8.0));
        width = static_cast<int>(std::ceil(halfWidth * 2.0));
        if (lane < kMinLane || lane > kMaxLane) {
            const int clamped = std::clamp(lane, kMinLane, kMaxLane);
            warn("lane 超出 12 轨（lane=" + formatNumber(centre) + " size=" + formatNumber(halfWidth)
                + "）已夹到 " + std::to_string(clamped));
            lane = clamped;
        }
        if (width < kMinWidth || width > kMaxWidth) {
            const int clamped = std::clamp(width, kMinWidth, kMaxWidth);
            warn("width 超出 1..15（size=" + formatNumber(halfWidth) + "）已夹到 " + std::to_string(clamped));
            width = clamped;
        }
        return true;
    }

    // -- 变速（timescale）------------------------------------------------------
    //
    // 一张谱里每个 `#TIMESCALE_GROUP` 是一条独立的变速时间轴，音符用
    // `#TIMESCALE_GROUP` 指向自己所属的组。我们把它折算成**每条音符自己的
    // speedRatio**，而不是全局 `#TIL00`：
    //   * TIL 是全局的，而 timescale 是每组/每音符的 —— 只有一部分音符挂在变速组
    //     上来时，全局 TIL 会把其余音符也一起改掉；
    //   * 按音符写 ratio 在"速度恒定的那一段"里是精确的（引擎那边 距离 =
    //     速度 × 剩余时间，我们这边 noteDuration 直接除以 ratio，两者等价）；
    //     只有正好跨过变速点的音符会有偏差（引擎是分段积分），这点差异看不出来。
    void collectTimeScales()
    {
        int nonTrivialGroups = 0;
        for (const Entity& entity : entities_) {
            // 两套名字都认：Next-SEKAI 用 `#TIMESCALE_GROUP` + `#TIMESCALE_*`
            // 字段，NextRUSH+ / Chart Cyanvas 用 `TimeScaleGroup` + `timeScale`。
            if (entity.archetype != "#TIMESCALE_GROUP" && entity.archetype != "TimeScaleGroup") {
                continue;
            }
            TimeScaleGroup group;
            std::string ref = entity.ref("first");
            int guard = 0;
            while (!ref.empty() && guard++ < 4096) {
                const auto it = byName_.find(ref);
                if (it == byName_.end()
                    || (it->second->archetype != "#TIMESCALE_CHANGE" && it->second->archetype != "TimeScaleChange")) {
                    break;
                }
                const Entity& change = *it->second;
                TimeScaleChange point;
                point.beat = change.number("#BEAT", 0.0);
                point.timescale = change.number("#TIMESCALE", change.number("timeScale", 1.0));
                point.skip = change.number("#TIMESCALE_SKIP", change.number("timeScaleSkip", 0.0));
                point.ease = static_cast<int>(change.number("#TIMESCALE_EASE", change.number("timeScaleEase", 0.0)));
                point.hideNotes = change.number("hideNotes", 0.0) != 0.0;
                if (!std::isfinite(point.beat) || !std::isfinite(point.timescale) || point.timescale <= 0.0) {
                    warn("timescale 值非法（beat=" + formatNumber(point.beat) + "）已按 1 处理");
                    point.timescale = 1.0;
                }
                group.hasSkip = group.hasSkip || std::fabs(point.skip) > 1.0e-6;
                group.hidesNotes = group.hidesNotes || point.hideNotes;
                group.changes.push_back(point);
                ref = change.ref("next");
            }
            std::stable_sort(group.changes.begin(), group.changes.end(),
                [](const TimeScaleChange& a, const TimeScaleChange& b) { return a.beat < b.beat; });
            bool nonTrivial = false;
            for (const TimeScaleChange& point : group.changes) {
                nonTrivial = nonTrivial || std::fabs(point.timescale - 1.0) > 1.0e-4;
            }
            if (nonTrivial) {
                ++nonTrivialGroups;
            }
            if (group.hasSkip) {
                warn("timescale skip（视觉跳跃）SUS 表达不了，已忽略");
            }
            if (group.hidesNotes) {
                // hideNotes：这一段里音符不画，但**照常判定、照常算连击**（纯视觉）。
                // 本来只能忽略，现在交给核心的 setHiddenNoteWindows()：这里按
                // [本点的 beat, 下一点的 beat) 收集窗口，最末一段开到谱尾。
                for (std::size_t i = 0; i < group.changes.size(); ++i) {
                    if (!group.changes[i].hideNotes) {
                        continue;
                    }
                    const int startTick = tickOf(group.changes[i].beat);
                    const int endTick = i + 1 < group.changes.size()
                        ? tickOf(group.changes[i + 1].beat)
                        : std::numeric_limits<int>::max();
                    if (endTick > startTick) {
                        hiddenWindows_.emplace_back(startTick, endTick);
                    }
                }
            }
            groups_[entity.name] = std::move(group);
        }
        // 多组变速时每条音符各拿自己那组的速度，互不干扰 —— 但跨组共享同一段
        // 时间轴的"整体变速"效果（比如全谱 2 倍速）会被正确表达，见上面注释。
        if (nonTrivialGroups > 1) {
            warn("有 " + std::to_string(nonTrivialGroups) + " 个变速组，按音符逐条近似");
        }
        timeScaleGroups_ = nonTrivialGroups;
    }

    // 音符所属组在这一刻的速度倍率（没有组 = 1.0）。
    double speedOf(const Entity& entity) const
    {
        std::string group = entity.ref("#TIMESCALE_GROUP");
        if (group.empty()) {
            group = entity.ref("timeScaleGroup"); // NextRUSH+ / Cyanvas 的字段名
        }
        if (group.empty()) {
            return 1.0;
        }
        const auto it = groups_.find(group);
        if (it == groups_.end()) {
            return 1.0;
        }
        return it->second.speedAt(entity.number("#BEAT", 0.0));
    }

    // -- build --------------------------------------------------------------

    void collectBpm()
    {
        std::vector<std::pair<double, double>> found;
        for (const Entity& entity : entities_) {
            if (entity.archetype != "#BPM_CHANGE" && entity.archetype != "BPMChange") {
                continue;
            }
            const double beat = entity.number("#BEAT");
            const double bpm = entity.number("#BPM");
            if (std::isnan(beat) || std::isnan(bpm) || bpm <= 0.0) {
                continue;
            }
            found.emplace_back(beat, bpm);
        }
        std::stable_sort(found.begin(), found.end(),
            [](const std::pair<double, double>& a, const std::pair<double, double>& b) { return a.first < b.first; });
        if (found.empty()) {
            warn("没有 #BPM_CHANGE，按 120 BPM 处理");
            found.emplace_back(0.0, 120.0);
        }
        // Same beat twice: the last one wins (that is what the engine does).
        std::map<double, double> dedup;
        for (const auto& item : found) {
            dedup[item.first] = item.second;
        }
        bpms_.assign(dedup.begin(), dedup.end());
    }

    void collectSingles()
    {
        for (const Entity& entity : entities_) {
            if (isHeadArchetype(entity.archetype) || isTailArchetype(entity.archetype)) {
                continue;
            }
            bool fake = false;
            bool critical = false;
            NoteAction action{};
            if (!parseSingleArchetype(entity.archetype, fake, critical, action)) {
                continue;
            }
            if (fake) {
                ++dropped_;
                continue;
            }
            const double beat = entity.number("#BEAT");
            int lane = 0;
            int width = 0;
            if (std::isnan(beat) || !laneWidth(entity, lane, width)) {
                ++dropped_;
                warn(entity.archetype + " 缺 #BEAT/lane/size，已丢弃");
                continue;
            }
            int type = isTraceAction(action) ? 5 : 1;
            if (critical) {
                ++type;
            }
            const double speed = speedOf(entity);
            notes_.push_back(Cell{tickOf(beat), lane, width, type, speed});
            // The `direction` field exists on *every* note (default 0), so it
            // cannot be used to detect a flick - only the archetype says that.
            if (isFlickAction(action)) {
                dirs_.push_back(Cell{tickOf(beat), lane, width, flickTypeFromDirection(entity.number("direction", 0.0))});
            }
            ++singleCount_;
        }
    }

    void collectSlides()
    {
        // 1) Connector edges: head name -> tail name.
        std::unordered_map<std::string, std::string> succ;
        for (const Entity& entity : entities_) {
            if (!isConnectorArchetype(entity.archetype)) {
                continue;
            }
            std::string head = entity.ref("head");
            if (head.empty()) {
                head = entity.ref("start");
            }
            const std::string tail = entity.ref("tail");
            if (!head.empty() && !tail.empty()) {
                succ[head] = tail;
            }
        }

        // 2) Walk every head down its chain.
        std::set<std::string> used;
        for (const Entity& entity : entities_) {
            if (!isHeadArchetype(entity.archetype)) {
                continue;
            }
            if (entity.name.empty() || used.count(entity.name) != 0) {
                continue;
            }
            std::vector<const Entity*> chain{&entity};
            used.insert(entity.name);
            std::string current = entity.name;
            int guard = 0;
            while (true) {
                const auto it = succ.find(current);
                if (it == succ.end()) {
                    break;
                }
                const auto nextIt = byName_.find(it->second);
                if (nextIt == byName_.end()) {
                    warn("Connector 指向不存在的实体 " + it->second);
                    break;
                }
                if (used.count(it->second) != 0) {
                    warn("slide 连接成环，已截断");
                    break;
                }
                chain.push_back(nextIt->second);
                used.insert(it->second);
                current = it->second;
                if (++guard > 4096) {
                    warn("slide 链过长，已截断");
                    break;
                }
            }

            std::vector<const Entity*> points;
            for (const Entity* point : chain) {
                if (isHeadArchetype(point->archetype) || isTailArchetype(point->archetype)
                    || isTickArchetype(point->archetype) || isHiddenArchetype(point->archetype)) {
                    points.push_back(point);
                }
            }
            if (points.size() < 2) {
                ++dropped_;
                warn("slide 只有 " + std::to_string(points.size()) + " 个点，已丢弃");
                continue;
            }
            emitSlide(points);
            ++slideCount_;
            slidePointCount_ += static_cast<int>(points.size());
        }
    }

    void emitSlide(const std::vector<const Entity*>& points)
    {
        std::vector<Cell> cells;
        for (std::size_t index = 0; index < points.size(); ++index) {
            const Entity& point = *points[index];
            const double beat = point.number("#BEAT");
            int lane = 0;
            int width = 0;
            if (std::isnan(beat) || !laneWidth(point, lane, width)) {
                warn("slide 点 " + point.archetype + " 缺 #BEAT/lane/size，已跳过");
                continue;
            }
            const int tick = tickOf(beat);
            const bool first = index == 0;
            const bool last = index + 1 == points.size();
            int cell = 3;
            if (first) {
                cell = 1;
            } else if (last) {
                cell = 2;
            } else if (isHiddenArchetype(point.archetype)) {
                cell = 5;
            }
            // 变速倍率只写在**普通音符**（通道 1 / 5）上，通道 3 的 slide cell
            // 不写：核心按 (tick,lane,width) 把倍率记在音符上，长条的头/尾/
            // 中继都从自己那条 note 取值，而长条的**子节点**用的是父节点
            // （头）的倍率（getEffectiveSpeedRatio 看 parentID）。所以头那条
            // 通道 1 的点击已经足够，往 slide cell 上写反而会让核心的
            // hold 组装报 "Invalid hold note"（实测）。
            cells.push_back(Cell{tick, lane, width, cell});
            if (first || last) {
                emitSlideEndpointTap(point, tick, lane, width, first);
            }
        }
        if (!cells.empty()) {
            slides_.push_back(std::move(cells));
        }
    }

    void emitSlideEndpointTap(const Entity& point, int tick, int lane, int width, bool first)
    {
        const std::string& archetype = point.archetype;
        if (archetype.rfind("Fake", 0) == 0) {
            ++dropped_;
            return;
        }
        const bool trace = archetype.find("Trace") != std::string::npos;
        const bool critical = archetype.find("Critical") != std::string::npos;
        const bool flick = archetype.find("Flick") != std::string::npos;
        int type = trace ? 5 : 1;
        if (critical) {
            ++type;
        }
        // A plain release tail adds no tap: the slide's type 2 cell is the tail.
        if (first || trace || critical || flick) {
            notes_.push_back(Cell{tick, lane, width, type, speedOf(point)});
        }
        if (flick) {
            dirs_.push_back(Cell{tick, lane, width, flickTypeFromDirection(point.number("direction", 0.0))});
        }
    }

    // -- SUS text -----------------------------------------------------------

    // (tick, cell) list -> per-measure data strings. The cell count of a
    // measure is 1920 / gcd(offsets in that measure), the same subdivision the
    // official writer uses, so odd offsets survive.
    static std::map<int, std::string> cellLines(const std::vector<std::pair<int, std::string>>& entries)
    {
        std::map<int, std::vector<std::pair<int, std::string>>> byMeasure;
        for (const auto& entry : entries) {
            if (entry.first < 0) {
                continue;
            }
            const int measure = entry.first / kMeasureTicks;
            byMeasure[measure].emplace_back(entry.first % kMeasureTicks, entry.second);
        }
        std::map<int, std::string> out;
        for (auto& [measure, items] : byMeasure) {
            int step = kMeasureTicks;
            for (const auto& item : items) {
                step = std::gcd(step, item.first);
            }
            if (step <= 0) {
                step = kMeasureTicks;
            }
            const int count = kMeasureTicks / step;
            std::vector<std::string> cells(static_cast<std::size_t>(count), "00");
            for (const auto& item : items) {
                const int index = (item.first % kMeasureTicks) / step;
                if (index >= 0 && index < count && cells[static_cast<std::size_t>(index)] == "00") {
                    cells[static_cast<std::size_t>(index)] = item.second;
                }
            }
            std::string data;
            for (const std::string& cell : cells) {
                data += cell;
            }
            out[measure] = data;
        }
        return out;
    }

    static std::vector<int> assignSlideChannels(const std::vector<std::vector<Cell>>& slides)
    {
        std::vector<int> lastEnd;
        std::vector<int> result;
        result.reserve(slides.size());
        for (const auto& cells : slides) {
            const int start = cells.front().tick;
            const int end = cells.back().tick;
            int chosen = -1;
            for (std::size_t channel = 0; channel < lastEnd.size(); ++channel) {
                if (lastEnd[channel] < start) {
                    chosen = static_cast<int>(channel);
                    lastEnd[channel] = end;
                    break;
                }
            }
            if (chosen < 0) {
                chosen = static_cast<int>(lastEnd.size());
                lastEnd.push_back(end);
            }
            result.push_back(chosen);
        }
        return result;
    }

    void assemble(std::vector<std::string>& lines)
    {
        // (measure, "#mmm" + channel info) -> cells. The inner container keeps
        // insertion order (taps, then directions, then slides) because that is
        // the order the reference converter writes, and byte-identical output
        // is what the regression diff checks.
        using CellList = std::vector<std::pair<int, std::string>>;
        std::map<int, std::vector<std::pair<std::string, CellList>>> byMeasure;
        auto add = [&](int tick, const std::string& channel, const std::string& cell) {
            if (tick < 0) {
                return;
            }
            auto& channels = byMeasure[tick / kMeasureTicks];
            for (auto& item : channels) {
                if (item.first == channel) {
                    item.second.emplace_back(tick, cell);
                    return;
                }
            }
            channels.emplace_back(channel, CellList{{tick, cell}});
        };
        // 变速：SUS 的 cell 后面可以跟 `,倍率`（官方格式，核心的
        // getEffectiveSpeedRatio 读它）。倍率等于 1 时不写，输出和以前逐字节一致。
        //
        // ⚠ 倍率后面**必须跟一个空格**：核心读倍率时一直读到空白或逗号为止，
        // 而 cell 是 2 字符紧挨着写的 —— `12,2` 后面紧跟下一格的 `00` 会被当成
        // `200`（倍率 200），音符当场飞到屏幕外。官方谱里没有这种写法可参考
        // （0451/0577/0727 的逗号全在 #TIL00 里），所以这里按"空格分隔"写。
        const auto cellText = [](const Cell& cell) {
            std::string text = std::to_string(cell.type) + base36(cell.width);
            if (std::fabs(cell.speed - 1.0) > 1.0e-4) {
                text += ",";
                text += formatSpeed(cell.speed);
                text += ' ';
            }
            return text;
        };
        for (const Cell& note : notes_) {
            add(note.tick, "1" + base36(note.lane), cellText(note));
        }
        for (const Cell& dir : dirs_) {
            add(dir.tick, "5" + base36(dir.lane), cellText(dir));
        }
        const std::vector<int> channels = assignSlideChannels(slides_);
        for (std::size_t i = 0; i < slides_.size(); ++i) {
            // Each cell carries its own lane: a slide may travel across lanes,
            // and SUS writes the cell on the lane it actually occupies.
            for (const Cell& cell : slides_[i]) {
                add(cell.tick, "3" + base36(cell.lane) + base36(channels[i]), cellText(cell));
            }
        }
        for (auto& [measure, channelsMap] : byMeasure) {
            if (measure > 999) {
                warn("音符超过 SUS 的 999 小节上限，后面的音符未写出");
                continue;
            }
            for (const auto& [channel, cells] : channelsMap) {
                const auto data = cellLines(cells);
                const auto it = data.find(measure);
                if (it == data.end()) {
                    continue;
                }
                char header[16];
                std::snprintf(header, sizeof(header), "#%03d", measure);
                lines.push_back(std::string(header) + channel + ":" + it->second);
            }
        }
        lines.emplace_back();
    }

    std::vector<Entity> entities_;
    std::unordered_map<std::string, const Entity*> byName_;
    std::vector<std::pair<double, double>> bpms_; // (beat, bpm), sorted
    std::vector<Cell> notes_;
    std::vector<Cell> dirs_;
    std::vector<std::vector<Cell>> slides_;
    std::vector<std::string> warnings_;
    std::set<std::string> warned_;
    std::string family_ = "unknown";
    bool hasTimeScale_ = false;
    std::unordered_map<std::string, TimeScaleGroup> groups_;
    int timeScaleGroups_ = 0;
    // `hideNotes` 的暗转区间（tick 对，[start, end)）；判定不受影响。
    std::vector<std::pair<int, int>> hiddenWindows_;
    int singleCount_ = 0;
    int slideCount_ = 0;
    int slidePointCount_ = 0;
    int dropped_ = 0;
};

// ---------------------------------------------------------------------------
// OpenSekai / PJSK score.json: the core reads this format directly, so the only
// work here is metadata + making sure the file really is that format.
// ---------------------------------------------------------------------------

// Sonolus LevelData's `bgmOffset`: the BGM time that is chart time 0. Missing
// or non-numeric means 0.
double bgmOffsetOf(const nlohmann::json& root)
{
    if (!root.is_object()) {
        return 0.0;
    }
    const auto it = root.find("bgmOffset");
    return it != root.end() && it->is_number() ? it->get<double>() : 0.0;
}

bool looksLikeScoreJson(const nlohmann::json& root)
{
    if (!root.is_object()) {
        return false;
    }
    const auto notes = root.find("NoteList");
    if (notes == root.end() || !notes->is_array()) {
        return false;
    }
    // PJSK score-maker data always carries the event list too; requiring one of
    // the two keys keeps a random JSON from being offered as a chart.
    return root.contains("MusicScoreEventDataList") || root.contains("MusicScoreTicksMax")
        || root.contains("VersionCode") || root.contains("FullComboDataHash");
}

void applyManifest(const nlohmann::json& manifest, Chart& chart)
{
    auto text = [&](const char* key) -> std::string {
        const auto it = manifest.find(key);
        if (it == manifest.end() || !it->is_string()) {
            return {};
        }
        return it->get<std::string>();
    };
    chart.title = text("title");
    if (chart.title.empty()) {
        chart.title = text("scoreTitle");
    }
    chart.artist = text("composer");
    chart.designer = text("arranger");
    chart.vocal = text("singer");
    chart.videoFileName = text("videoFileName");
    chart.difficulty = text("musicDifficultyType");
    const auto level = manifest.find("playLevel");
    if (level != manifest.end() && level->is_number_integer()) {
        chart.level = std::to_string(level->get<int>());
    }
    const auto filler = manifest.find("fillerSec");
    if (filler != manifest.end() && filler->is_number()) {
        chart.fillerSec = filler->get<double>();
    }
}

// Extracts one zip member next to the archive. Extracted files are cached:
// the song select scan runs this again on every F5, and re-writing a 4 MB mp3
// each time is not free.
bool extractZipMember(const std::vector<std::uint8_t>& raw, const ZipEntry& entry, const fs::path& archivePath,
    std::string& outPath, std::string& error)
{
    const fs::path dir = archivePath.parent_path() / ".imported";
    const std::string memberName = fs::path(entry.name).filename().string();
    if (memberName.empty()) {
        error = "zip: member has no file name";
        return false;
    }
    const fs::path target = dir / (path_utf8::fromPath(archivePath.stem()) + "_" + memberName);
    std::error_code ec;
    fs::create_directories(dir, ec);
    if (!fs::exists(target, ec)) {
        std::vector<std::uint8_t> bytes;
        if (!readZipEntry(raw, entry, bytes, error)) {
            return false;
        }
        std::ofstream out(target, std::ios::binary);
        if (!out) {
            error = "cannot write " + path_utf8::fromPath(target);
            return false;
        }
        out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        if (!out) {
            error = "cannot write " + path_utf8::fromPath(target);
            return false;
        }
    }
    outPath = path_utf8::fromPath(target);
    return true;
}

bool hasExtension(const std::string& name, std::initializer_list<const char*> extensions)
{
    std::string lower = name;
    std::transform(lower.begin(), lower.end(), lower.begin(),
        [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    for (const char* extension : extensions) {
        const std::size_t length = std::strlen(extension);
        if (lower.size() >= length && lower.compare(lower.size() - length, length, extension) == 0) {
            return true;
        }
    }
    return false;
}

const std::vector<std::string>& audioExtensions()
{
    static const std::vector<std::string> extensions{".mp3", ".wav", ".ogg", ".flac", ".m4a"};
    return extensions;
}

const std::vector<std::string>& imageExtensions()
{
    static const std::vector<std::string> extensions{".png", ".jpg", ".jpeg"};
    return extensions;
}

bool isAudioMember(const std::string& name)
{
    for (const std::string& extension : audioExtensions()) {
        if (hasExtension(name, {extension.c_str()})) {
            return true;
        }
    }
    return false;
}

bool isImageMember(const std::string& name)
{
    for (const std::string& extension : imageExtensions()) {
        if (hasExtension(name, {extension.c_str()})) {
            return true;
        }
    }
    return false;
}

// The 2D MV a pack may carry (OpenSekai / atlas manifest "videoFileName").
// Only the two containers the game's VideoPlayer can actually open: ffmpeg-min
// has the mov demuxer + h264 decoder and the usm demuxer + mpeg1, nothing else
// (platform/VideoPlayer.hpp).
const std::vector<std::string>& videoExtensions()
{
    static const std::vector<std::string> extensions{".mp4", ".usm"};
    return extensions;
}

bool isVideoMember(const std::string& name)
{
    for (const std::string& extension : videoExtensions()) {
        if (hasExtension(name, {extension.c_str()})) {
            return true;
        }
    }
    return false;
}

// Preference order for the audio / jacket member of a package: the obvious
// names first, then anything with a matching extension.
int rankAudioMember(const std::string& name)
{
    const std::string lower = [&] {
        std::string value = name;
        std::transform(value.begin(), value.end(), value.begin(),
            [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return value;
    }();
    if (lower.find("bgm") != std::string::npos || lower.find("audio") != std::string::npos
        || lower.find("music") != std::string::npos || lower.find("song") != std::string::npos) {
        return 0;
    }
    return 1;
}

int rankImageMember(const std::string& name)
{
    const std::string lower = [&] {
        std::string value = name;
        std::transform(value.begin(), value.end(), value.begin(),
            [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return value;
    }();
    if (lower.find("cover") != std::string::npos || lower.find("jacket") != std::string::npos
        || lower.find("bg") != std::string::npos) {
        return 0;
    }
    return 1;
}

int rankVideoMember(const std::string& name)
{
    const std::string lower = [&] {
        std::string value = name;
        std::transform(value.begin(), value.end(), value.begin(),
            [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return value;
    }();
    if (lower.find("video") != std::string::npos || lower.find("mv") != std::string::npos) {
        return 0;
    }
    return 1;
}

// Difficulty / level from a file name like "song_master.json" or
// "song_expert.nsld" - the same convention the .sus side uses.
std::string difficultyFromStem(const std::string& stem)
{
    static const char* kNames[] = {"easy", "normal", "hard", "expert", "master", "append", "eternal"};
    std::string lower = stem;
    std::transform(lower.begin(), lower.end(), lower.begin(),
        [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    for (const char* name : kNames) {
        const std::size_t length = std::strlen(name);
        if (lower.size() >= length && lower.compare(lower.size() - length, length, name) == 0) {
            std::string result = name;
            std::transform(result.begin(), result.end(), result.begin(),
                [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
            return result;
        }
    }
    return {};
}

// ---------------------------------------------------------------------------
// Reading one chart from any of the accepted containers
// ---------------------------------------------------------------------------

bool parseLevelData(const nlohmann::json& root, double bgmOffset, Chart& chart, std::string& error)
{
    try {
        LevelDataConverter converter(root);
        converter.build();
        // bgmOffset is Sonolus' "BGM time that is chart time 0", which is
        // exactly what SUS #WAVEOFFSET means, so it travels in the header and
        // not as a second, independent audio start offset.
        chart.susText = converter.writeSus(chart.title, chart.artist,
            chart.designer.empty() ? "sonolus2sus" : chart.designer, 0, chart.level, bgmOffset);
        chart.family = converter.family();
        // 变速现在是**支持**的（折算成每条音符的 speedRatio），所以这个标记只
        // 用来在日志/摘要里说"这张谱有变速"，不再影响 P4 的降级提示。
        chart.hasTimeScale = converter.timeScaleGroups() > 0;
        chart.hiddenTickWindows = converter.hiddenWindows();
        chart.warnings = converter.warnings();
        chart.singleNotes = converter.singleNotes();
        chart.slides = converter.slides();
        chart.slidePoints = converter.slidePoints();
        chart.dropped = converter.dropped();
        chart.bpmChanges = converter.bpmChanges();
        // 曲线/装饰长条仍然丢掉（SONOLUS-COMPAT.md §5）；变速算进 speedRatio 了。
        chart.lossy = !chart.warnings.empty() || converter.family() != "unknown";
        return true;
    } catch (const std::exception& exception) {
        error = exception.what();
        return false;
    }
}

bool readFromDirectory(const fs::path& dir, Chart& chart, std::string& error)
{
    const fs::path manifestPath = dir / "manifest.json";
    const fs::path scorePath = dir / "score.json";
    std::error_code ec;
    if (!fs::exists(scorePath, ec)) {
        error = "no score.json in " + path_utf8::fromPath(dir);
        return false;
    }
    std::vector<std::uint8_t> scoreBytes;
    if (!readFileBytes(scorePath, scoreBytes, error)) {
        return false;
    }
    const std::string scoreText = bytesToText(scoreBytes);
    nlohmann::json score;
    try {
        score = nlohmann::json::parse(scoreText);
    } catch (const std::exception& exception) {
        error = std::string("score.json: ") + exception.what();
        return false;
    }
    if (!looksLikeScoreJson(score)) {
        error = "score.json is not PJSK score-maker data";
        return false;
    }
    chart.scoreJson = scoreText;
    chart.family = "opensekai";

    if (fs::exists(manifestPath, ec)) {
        std::vector<std::uint8_t> manifestBytes;
        std::string manifestError;
        if (readFileBytes(manifestPath, manifestBytes, manifestError)) {
            try {
                applyManifest(nlohmann::json::parse(bytesToText(manifestBytes)), chart);
            } catch (const std::exception&) {
                // A broken manifest only costs metadata; the chart still plays.
                chart.warnings.push_back("manifest.json 无法解析，元数据已忽略");
            }
        }
    }
    if (chart.title.empty()) {
        chart.title = path_utf8::fromPath(dir.filename());
    }

    // Audio / jacket next to the score, in manifest-name or extension order.
    auto pickFile = [&](const std::vector<std::string>& extensions, int (*rank)(const std::string&),
                        const std::string& preferred) -> std::string {
        if (!preferred.empty()) {
            const fs::path candidate = dir / preferred;
            if (fs::exists(candidate, ec)) {
                return path_utf8::fromPath(candidate);
            }
        }
        std::vector<fs::path> candidates;
        for (const auto& entry : fs::directory_iterator(dir, ec)) {
            if (!entry.is_regular_file(ec)) {
                continue;
            }
            const std::string name = path_utf8::fromPath(entry.path().filename());
            for (const std::string& extension : extensions) {
                if (hasExtension(name, {extension.c_str()})) {
                    candidates.push_back(entry.path());
                    break;
                }
            }
        }
        std::stable_sort(candidates.begin(), candidates.end(), [&](const fs::path& a, const fs::path& b) {
            return rank(path_utf8::fromPath(a.filename())) < rank(path_utf8::fromPath(b.filename()));
        });
        return candidates.empty() ? std::string{} : path_utf8::fromPath(candidates.front());
    };
    chart.bgmPath = pickFile(audioExtensions(), rankAudioMember, std::string{});
    chart.coverPath = pickFile(imageExtensions(), rankImageMember, std::string{});
    // 2D MV: the manifest's videoFileName first, then any .mp4 / .usm file.
    // A directory package carries the file itself - nothing to extract.
    if (!chart.videoFileName.empty()) {
        const fs::path candidate = dir / path_utf8::toPath(chart.videoFileName);
        if (fs::exists(candidate, ec)) {
            chart.mvPath = path_utf8::fromPath(candidate);
        }
    }
    if (chart.mvPath.empty()) {
        chart.mvPath = pickFile(videoExtensions(), rankVideoMember, std::string{});
    }
    return true;
}

bool readFromZip(const std::vector<std::uint8_t>& raw, const fs::path& path, Chart& chart, std::string& error)
{
    std::vector<ZipEntry> entries;
    if (!listZip(raw, entries, error)) {
        return false;
    }
    // OpenSekai package in a zip: manifest.json + score.json side by side.
    const ZipEntry* manifest = nullptr;
    const ZipEntry* score = nullptr;
    for (const ZipEntry& entry : entries) {
        const std::string base = fs::path(entry.name).filename().string();
        if (base == "manifest.json") {
            manifest = &entry;
        } else if (base == "score.json") {
            score = &entry;
        }
    }
    if (score != nullptr) {
        std::vector<std::uint8_t> bytes;
        if (!readZipEntry(raw, *score, bytes, error)) {
            return false;
        }
        const std::string text = bytesToText(bytes);
        nlohmann::json parsed;
        try {
            parsed = nlohmann::json::parse(text);
        } catch (const std::exception& exception) {
            error = std::string("score.json: ") + exception.what();
            return false;
        }
        if (!looksLikeScoreJson(parsed)) {
            error = "score.json is not PJSK score-maker data";
            return false;
        }
        chart.scoreJson = text;
        chart.family = "opensekai";
        if (manifest != nullptr) {
            std::vector<std::uint8_t> manifestBytes;
            std::string manifestError;
            if (readZipEntry(raw, *manifest, manifestBytes, manifestError)) {
                try {
                    applyManifest(nlohmann::json::parse(bytesToText(manifestBytes)), chart);
                } catch (const std::exception&) {
                    chart.warnings.push_back("manifest.json 无法解析，元数据已忽略");
                }
            }
        }
        const ZipEntry* audio = nullptr;
        const ZipEntry* cover = nullptr;
        const ZipEntry* video = nullptr;
        for (const ZipEntry& entry : entries) {
            if (entry.name.empty() || entry.name.back() == '/') {
                continue;
            }
            if (audio == nullptr && isAudioMember(entry.name)) {
                audio = &entry;
            }
            if (cover == nullptr && isImageMember(entry.name)) {
                cover = &entry;
            }
            if (video == nullptr && isVideoMember(entry.name)) {
                video = &entry;
            }
        }
        // The manifest names the MV member explicitly ("videoFileName"); it
        // wins over "the first .mp4 / .usm we find" when both exist.
        if (!chart.videoFileName.empty()) {
            for (const ZipEntry& entry : entries) {
                if (isVideoMember(entry.name)
                    && fs::path(entry.name).filename().string() == chart.videoFileName) {
                    video = &entry;
                    break;
                }
            }
        }
        if (audio != nullptr) {
            std::string extractError;
            if (!extractZipMember(raw, *audio, path, chart.bgmPath, extractError)) {
                chart.warnings.push_back("音频解包失败：" + extractError);
            }
        }
        if (cover != nullptr) {
            std::string extractError;
            if (!extractZipMember(raw, *cover, path, chart.coverPath, extractError)) {
                chart.warnings.push_back("曲绘解包失败：" + extractError);
            }
        }
        if (video != nullptr) {
            std::string extractError;
            if (!extractZipMember(raw, *video, path, chart.mvPath, extractError)) {
                chart.warnings.push_back("2D MV 解包失败：" + extractError);
            }
        }
        return true;
    }

    // Otherwise: a Sonolus level package. Prefer level.json / levelData.json,
    // then any .json / .nsld (the same order the Python tool uses).
    const ZipEntry* level = nullptr;
    int bestRank = 3;
    for (const ZipEntry& entry : entries) {
        if (entry.name.rfind("__MACOSX", 0) == 0) {
            continue;
        }
        const std::string lower = [&] {
            std::string value = entry.name;
            std::transform(value.begin(), value.end(), value.begin(),
                [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            return value;
        }();
        int rank = 3;
        if (lower.size() >= 10
            && (lower.compare(lower.size() - 10, 10, "level.json") == 0
                || lower.compare(lower.size() - 14, 14, "leveldata.json") == 0)) {
            rank = 0;
        } else if (hasExtension(lower, {".json", ".nsld"})) {
            rank = 1;
        }
        if (rank < bestRank) {
            bestRank = rank;
            level = &entry;
        }
    }
    if (level == nullptr) {
        error = "zip 里没有 LevelData（level.json）";
        return false;
    }
    std::vector<std::uint8_t> bytes;
    if (!readZipEntry(raw, *level, bytes, error)) {
        return false;
    }
    if (bytes.size() >= 2 && bytes[0] == 0x1F && bytes[1] == 0x8B) {
        std::vector<std::uint8_t> inflated;
        std::string gzipError;
        if (!inflate::gunzip(bytes.data(), bytes.size(), inflated, gzipError)) {
            error = gzipError;
            return false;
        }
        bytes = std::move(inflated);
    }
    nlohmann::json root;
    try {
        root = nlohmann::json::parse(bytesToText(bytes));
    } catch (const std::exception& exception) {
        error = std::string("level data: ") + exception.what();
        return false;
    }
    if (!root.is_object() || !root.contains("entities")) {
        error = "not a Sonolus LevelData (missing 'entities')";
        return false;
    }
    if (!parseLevelData(root, bgmOffsetOf(root), chart, error)) {
        return false;
    }
    // Audio / jacket / 2D MV that shipped inside the package, next to
    // level.json. A level pack has no manifest, so the MV is the first
    // .mp4 / .usm member there.
    const ZipEntry* audio = nullptr;
    const ZipEntry* cover = nullptr;
    const ZipEntry* video = nullptr;
    for (const ZipEntry& entry : entries) {
        if (entry.name.empty() || entry.name.back() == '/') {
            continue;
        }
        if (audio == nullptr && isAudioMember(entry.name)) {
            audio = &entry;
        }
        if (cover == nullptr && isImageMember(entry.name)) {
            cover = &entry;
        }
        if (video == nullptr && isVideoMember(entry.name)) {
            video = &entry;
        }
    }
    if (audio != nullptr) {
        std::string extractError;
        if (!extractZipMember(raw, *audio, path, chart.bgmPath, extractError)) {
            chart.warnings.push_back("音频解包失败：" + extractError);
        }
    }
    if (cover != nullptr) {
        std::string extractError;
        if (!extractZipMember(raw, *cover, path, chart.coverPath, extractError)) {
            chart.warnings.push_back("曲绘解包失败：" + extractError);
        }
    }
    if (video != nullptr) {
        std::string extractError;
        if (!extractZipMember(raw, *video, path, chart.mvPath, extractError)) {
            chart.warnings.push_back("2D MV 解包失败：" + extractError);
        }
    }
    return true;
}

// ---------------------------------------------------------------------------
// Cache: the scan calls read() for every chart, and startSession calls it again
// when the chart is picked. Keyed by path + size + mtime so a re-exported file
// is picked up without an explicit clear.
// ---------------------------------------------------------------------------

struct CacheEntry
{
    std::uintmax_t size = 0;
    fs::file_time_type mtime{};
    bool ok = false;
    Chart chart;
    std::string error;
};

std::unordered_map<std::string, CacheEntry>& cache()
{
    static std::unordered_map<std::string, CacheEntry> instance;
    return instance;
}

} // namespace

bool isChartPath(const std::string& path)
{
    return hasExtension(path, {".nsld", ".scp", ".nxsp", ".oskp", ".zip"});
}

bool isJsonPath(const std::string& path)
{
    return hasExtension(path, {".json", ".json.gz"});
}

bool read(const std::string& path, Chart& out, std::string& error)
{
    error.clear();
    const fs::path filePath = path_utf8::toPath(path);
    std::error_code ec;
    CacheEntry entry;
    const bool isDirectory = fs::is_directory(filePath, ec);
    if (!isDirectory) {
        const auto size = fs::file_size(filePath, ec);
        if (ec) {
            error = "cannot stat " + path;
            return false;
        }
        entry.size = size;
        entry.mtime = fs::last_write_time(filePath, ec);
    }
    const auto cached = cache().find(path);
    if (cached != cache().end() && cached->second.size == entry.size
        && cached->second.mtime == entry.mtime) {
        if (!cached->second.ok) {
            error = cached->second.error;
            return false;
        }
        out = cached->second.chart;
        return true;
    }

    Chart chart;
    std::string localError;
    bool ok = false;
    // Both containers end up as JSON text; LevelData is converted to SUS here,
    // a score.json is passed through for the core to read.
    auto parseJsonPayload = [&](const std::string& text) -> bool {
        nlohmann::json root;
        try {
            root = nlohmann::json::parse(text);
        } catch (const std::exception& exception) {
            localError = std::string("json: ") + exception.what();
            return false;
        }
        if (looksLikeScoreJson(root)) {
            chart.scoreJson = text;
            chart.family = "opensekai";
            return true;
        }
        if (root.is_object() && root.contains("entities")) {
            return parseLevelData(root, bgmOffsetOf(root), chart, localError);
        }
        localError = "not a Sonolus LevelData (missing 'entities')";
        return false;
    };
    if (isDirectory) {
        ok = readFromDirectory(filePath, chart, localError);
    } else {
        std::vector<std::uint8_t> raw;
        if (!readFileBytes(filePath, raw, localError)) {
            ok = false;
        } else if (raw.size() >= 4 && raw[0] == 'P' && raw[1] == 'K' && raw[2] == 0x03 && raw[3] == 0x04) {
            ok = readFromZip(raw, filePath, chart, localError);
        } else if (raw.size() >= 2 && raw[0] == 0x1F && raw[1] == 0x8B) {
            std::vector<std::uint8_t> inflated;
            if (!inflate::gunzip(raw.data(), raw.size(), inflated, localError)) {
                ok = false;
            } else {
                ok = parseJsonPayload(bytesToText(inflated));
            }
        } else {
            ok = parseJsonPayload(bytesToText(raw));
        }
    }

    if (ok) {
        // Difficulty from the file name is the only place a bare level file
        // carries it; a package's manifest wins when present.
        if (chart.difficulty.empty() && !isDirectory) {
            chart.difficulty = difficultyFromStem(path_utf8::fromPath(filePath.stem()));
        }
    }

    CacheEntry stored;
    stored.size = entry.size;
    stored.mtime = entry.mtime;
    stored.ok = ok;
    stored.chart = chart;
    stored.error = localError;
    cache()[path] = std::move(stored);

    if (!ok) {
        error = localError;
        return false;
    }
    out = std::move(chart);
    return true;
}

void clearCache()
{
    cache().clear();
}

std::string summary(const Chart& chart)
{
    std::string text = chart.family.empty() ? "unknown" : chart.family;
    if (!chart.scoreJson.empty()) {
        text += ", score.json (note list 由核心直读)";
    } else {
        text += ", " + std::to_string(chart.singleNotes) + " single / " + std::to_string(chart.slides) + " slides ("
            + std::to_string(chart.slidePoints) + " points), " + std::to_string(chart.bpmChanges) + " bpm change(s)";
    }
    if (!chart.mvPath.empty()) {
        text += ", 2D MV";
    }
    if (chart.hasTimeScale) {
        text += ", time-scale -> per-note speedRatio";
    }
    if (!chart.hiddenTickWindows.empty()) {
        text += ", " + std::to_string(chart.hiddenTickWindows.size()) + " hideNotes section(s)";
    }
    if (chart.dropped > 0) {
        text += ", " + std::to_string(chart.dropped) + " dropped";
    }
    if (chart.lossy) {
        text += ", lossy";
    }
    return text;
}

} // namespace platform::sonolus
