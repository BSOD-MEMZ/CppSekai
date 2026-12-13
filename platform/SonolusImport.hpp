// CppSekai - Sonolus chart import (SONOLUS-COMPAT.md).
//
// Turns the two chart formats the community actually uses into something the
// chart core already understands:
//
//   * Next-SEKAI / NextRUSH+ (Chart Cyanvas) Sonolus LevelData
//     `{bgmOffset, entities}` -> SUS text (lossy: see SONOLUS-COMPAT.md §5).
//   * OpenSekai / PJSK score-maker `score.json`
//     `{NoteList, MusicScoreEventDataList}` -> handed to the core verbatim
//     (`loadCustomScoreJsonTextPrecise`, core/native/src/custom_score_json.h).
//
// Everything here is offline file work: no network, no Sonolus server, and no
// engine emulation. Inputs may be a plain .json, a gzipped .nsld, a zip
// (.scp / .nxsp / .oskp) or an OpenSekai package directory (manifest.json +
// score.json + audio + jacket).
#pragma once

#include <string>
#include <vector>

namespace platform::sonolus
{

struct Chart
{
    // Exactly one of these is set - whichever the core should be fed.
    std::string susText;   // LevelData -> SUS
    std::string scoreJson; // score.json (PJSK score-maker format)

    std::string family; // "next-sekai" / "nextrush" / "opensekai" / "unknown"
    std::string title;
    std::string artist;
    std::string designer;
    std::string vocal;      // manifest "singer" (OpenSekai only)
    std::string difficulty; // "master" style, from the package ("" when absent)
    std::string level;      // play level as text ("" when absent)

    // The chart really uses #TIMESCALE_CHANGE with a value != 1, i.e. the one
    // lossy point a player can feel (scroll speed is constant here). Charts
    // that never change speed are not flagged just for being LevelData.
    bool hasTimeScale = false;

    // Sonolus `hideNotes` 的暗转区间（成对 tick，`[start, end)`）。这一段里音符
    // **不画**，但照常判定、照常算连击 —— 核心的 setHiddenNoteWindows() 吃它。
    std::vector<std::pair<int, int>> hiddenTickWindows;

    // Audio / jacket the package carried itself. For zips these are extracted
    // next to the archive (see the .imported note in the .cpp).
    std::string bgmPath;
    std::string coverPath;
    // The pack's 2D MV (manifest "videoFileName", or any .mp4 / .usm member).
    // Zips get it extracted next to the archive like audio / jacket; a package
    // directory keeps the file itself. Empty = the pack carries no MV. Song
    // select shows the green 2D badge and the play screen opens this file.
    std::string mvPath;
    // manifest hint: which member is the MV (applyManifest reads it; the
    // directory / zip readers pick it before falling back to extension).
    std::string videoFileName;
    double fillerSec = 0.0;

    // What the conversion had to throw away; also what P4 shows on screen.
    std::vector<std::string> warnings;
    bool lossy = false;

    int singleNotes = 0;
    int slides = 0;
    int slidePoints = 0;
    int dropped = 0;
    int bpmChanges = 0;
};

// Does this path look like something we should offer as a Sonolus chart?
// .nsld / .scp / .nxsp / .oskp / .zip anywhere (the zip container reader is
// shared: a plain .zip pack is the same container as .oskp/.scp, added
// 2026-12-13 so community packs named .zip import too); .json / .json.gz only
// when the caller decided the folder is a Sonolus folder (a stray .json is
// usually a sidecar).
bool isChartPath(const std::string& path);
bool isJsonPath(const std::string& path);

// Reads and converts one chart (file or package directory). Results are cached
// by path + size + mtime because the song select scan asks again on every F5.
// On failure `error` explains why and `out` is left untouched.
bool read(const std::string& path, Chart& out, std::string& error);

// Drops the cache (F5 / profile switch). Extracted audio files stay on disk.
void clearCache();

// One-line human summary for the log, e.g.
// "next-sekai, 1043 single / 71 slides (256 points), 1 bpm change, lossy".
std::string summary(const Chart& chart);

} // namespace platform::sonolus
