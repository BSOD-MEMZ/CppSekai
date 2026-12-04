// CppSekai chart downloader (chartdl) - a separate, standalone tool.
//
// Downloads charts / BGM / jackets for Project SEKAI songs from unipjsk into the
// game's charts\ folder, including every vocal version of a song, and writes the
// metadata sidecar (<id4>.json) the game reads.
//
// It shares nothing with the game: the UI is plain Win32 common controls
// (ListView + edit + progress bar), Chinese, no skin - a utility, not the game.
//
//   chartdl.exe                       # the GUI
//   chartdl.exe --list [filter]       # print the song table and exit
//   chartdl.exe --download 374,75 --diffs all --vocals all --out ..\charts
//   chartdl.exe --screenshot shot.png [--screenshot-time 1.5]
//
// HTTP comes from winhttp.dll loaded at runtime (the toolchain has no import
// library for it, same trick platform/SystemMedia.cpp uses for combase.dll).
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
// Unicode build: the ListView / button macros then resolve to their W variants
// (and IDC_ARROW & friends become wide resource pointers).
#define UNICODE
#define _UNICODE
#include <windows.h>
#include <windowsx.h> // GET_X_LPARAM / GET_Y_LPARAM (the splitter drags)

#include <commctrl.h>
#include <shellapi.h>
#include <shlobj.h>

#include "nlohmann/json.hpp"
#include "romaji_search.hpp"

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

// ---------------------------------------------------------------------------
// SDL pulls in the screen saver API through winmm; the toolchain has no import
// library for the three symbols (same stubs as the game's main.cpp).
// ---------------------------------------------------------------------------
extern "C" long ScreenSaverProc() { return 0; }
extern "C" long ScreenSaverConfigureDialog() { return 0; }
extern "C" long RegisterDialogClasses() { return 0; }

namespace fs = std::filesystem;

// ---------------------------------------------------------------------------
// Minimal WinHTTP wrapper
// ---------------------------------------------------------------------------
namespace http
{
constexpr unsigned long kSecure = 0x00800000; // WINHTTP_FLAG_SECURE
constexpr unsigned long kQueryContentLength = 2;
constexpr unsigned long kQueryFlagNumber = 0x20000000;

struct Api
{
    void* dll = nullptr;
    void* (*open)(const wchar_t*, unsigned long, const wchar_t*, const wchar_t*, unsigned long) = nullptr;
    void* (*connect)(void*, const wchar_t*, unsigned short, unsigned long) = nullptr;
    void* (*openRequest)(void*, const wchar_t*, const wchar_t*, const wchar_t*, const wchar_t*,
        const wchar_t**, unsigned long) = nullptr;
    int (*sendRequest)(void*, const wchar_t*, unsigned long, void*, unsigned long, unsigned long,
        unsigned long long) = nullptr;
    int (*receiveResponse)(void*, void*) = nullptr;
    int (*queryHeaders)(void*, unsigned long, const wchar_t*, void*, unsigned long*, unsigned long*) = nullptr;
    int (*queryDataAvailable)(void*, unsigned long*) = nullptr;
    int (*readData)(void*, void*, unsigned long, unsigned long*) = nullptr;
    int (*closeHandle)(void*) = nullptr;
    int (*setTimeouts)(void*, int, int, int, int) = nullptr;
    int (*setOption)(void*, unsigned long, void*, unsigned long) = nullptr;

    bool valid() const { return dll != nullptr && readData != nullptr && openRequest != nullptr; }
};

// GetProcAddress 还回来的永远是 FARPROC（一个笼统的 `long long (*)()`），每个 Win32
// 动态加载器都得把它重解释成真实签名。把它写成一行 inline cast 会触发
// -Wcast-function-type-mismatch；走 memcpy 则是把一个函数指针的位模式搬进另一个
// 同宽的函数指针 —— 没有类型谎言的语法形式，clang 也就没得警告。
// 所有查找都走这里，调用点保持声明式（见下面 api()）。
template <typename Fn>
Fn loadSymbol(HMODULE module, const char* name)
{
    FARPROC proc = GetProcAddress(module, name);
    Fn out = nullptr;
    static_assert(sizeof(out) == sizeof(proc), "function pointer width mismatch");
    std::memcpy(&out, &proc, sizeof(out));
    return out;
}

Api& api()
{
    static Api instance = [] {
        Api a;
        a.dll = reinterpret_cast<void*>(LoadLibraryW(L"winhttp.dll"));
        if (a.dll == nullptr) {
            return a;
        }
        const HMODULE dll = static_cast<HMODULE>(a.dll);
        a.open = loadSymbol<decltype(a.open)>(dll, "WinHttpOpen");
        a.connect = loadSymbol<decltype(a.connect)>(dll, "WinHttpConnect");
        a.openRequest = loadSymbol<decltype(a.openRequest)>(dll, "WinHttpOpenRequest");
        a.sendRequest = loadSymbol<decltype(a.sendRequest)>(dll, "WinHttpSendRequest");
        a.receiveResponse = loadSymbol<decltype(a.receiveResponse)>(dll, "WinHttpReceiveResponse");
        a.queryHeaders = loadSymbol<decltype(a.queryHeaders)>(dll, "WinHttpQueryHeaders");
        a.queryDataAvailable = loadSymbol<decltype(a.queryDataAvailable)>(dll, "WinHttpQueryDataAvailable");
        a.readData = loadSymbol<decltype(a.readData)>(dll, "WinHttpReadData");
        a.closeHandle = loadSymbol<decltype(a.closeHandle)>(dll, "WinHttpCloseHandle");
        a.setTimeouts = loadSymbol<decltype(a.setTimeouts)>(dll, "WinHttpSetTimeouts");
        a.setOption = loadSymbol<decltype(a.setOption)>(dll, "WinHttpSetOption");
        return a;
    }();
    return instance;
}

std::wstring widen(const std::string& text)
{
    if (text.empty()) {
        return {};
    }
    const int len = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), nullptr, 0);
    std::wstring out(static_cast<size_t>(len), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), out.data(), len);
    return out;
}

// Splits "https://host/path" into the pieces WinHTTP wants.
bool splitUrl(const std::string& url, std::wstring& host, std::wstring& object, bool& secure)
{
    const size_t scheme = url.find("://");
    if (scheme == std::string::npos) {
        return false;
    }
    secure = url.compare(0, scheme, "https") == 0;
    const size_t pathStart = url.find('/', scheme + 3);
    const std::string hostPart = pathStart == std::string::npos ? url.substr(scheme + 3)
                                                                : url.substr(scheme + 3, pathStart - scheme - 3);
    const std::string pathPart = pathStart == std::string::npos ? "/" : url.substr(pathStart);
    host = widen(hostPart);
    object = widen(pathPart);
    return !host.empty();
}

// Streaming GET. `onChunk(data, len, received, total)` returning false aborts.
// Writes nothing itself - the caller owns the file.
// One WinHTTP session per *worker thread*, plus its connection to the asset
// host, kept alive between files so the TCP + TLS handshake is paid once
// instead of once per file. That handshake was where the wall clock actually
// went on a chart pack (dozens of small .sus files, a jacket and an mp3 per
// song). Thread-local because a WinHTTP session must not be shared between
// threads. The handles are deliberately never closed: the pool lives exactly
// as long as the process does.
struct HttpSession
{
    void* session = nullptr;
    void* connection = nullptr;
    std::wstring host;
    unsigned short port = 0;
};

HttpSession& httpSession()
{
    static thread_local HttpSession instance;
    return instance;
}

// Throws the cached connection away so the next request dials again. Used when
// a pooled keep-alive socket turns out to have been closed by the server
// between two files.
void dropConnection()
{
    HttpSession& cached = httpSession();
    if (cached.connection != nullptr) {
        api().closeHandle(cached.connection);
        cached.connection = nullptr;
    }
    cached.host.clear();
    cached.port = 0;
}

bool get(const std::string& url, const std::function<bool(const char*, size_t, long long, long long)>& onChunk,
    std::string& error)
{
    Api& a = api();
    if (!a.valid()) {
        error = "winhttp.dll not available";
        return false;
    }
    std::wstring host;
    std::wstring object;
    bool secure = true;
    if (!splitUrl(url, host, object, secure)) {
        error = "bad url";
        return false;
    }
    const unsigned short port = secure ? 443 : 80;
    HttpSession& cached = httpSession();
    if (cached.session == nullptr) {
        cached.session = a.open(L"CppSekaiDownloader/1.0", 0, nullptr, nullptr, 0);
        if (cached.session == nullptr) {
            error = "WinHttpOpen failed";
            return false;
        }
        if (a.setTimeouts != nullptr) {
            a.setTimeouts(cached.session, 15000, 15000, 30000, 30000);
        }
        // Speed: the asset hosts sit behind Cloudflare, which speaks HTTP/2.
        // Multiplexing every request of a chart pack over one connection removes
        // the per-file round trips that dominated the wall clock. Decompression
        // then makes .sus / .json (text, often 10-70 KB each) travel gzipped -
        // exactly what a slow uplink notices first. Both options are newer than
        // Win7; a failure just means the old behaviour.
        if (a.setOption != nullptr) {
            unsigned long protocols = 0x1; // WINHTTP_PROTOCOL_FLAG_HTTP2
            a.setOption(cached.session, 133 /*WINHTTP_OPTION_ENABLE_HTTP_PROTOCOL*/,
                &protocols, sizeof(protocols));
            unsigned long decompression = 0x1 | 0x2; // gzip | deflate
            a.setOption(cached.session, 118 /*WINHTTP_OPTION_DECOMPRESSION*/,
                &decompression, sizeof(decompression));
        }
    }
    // Re-dial only when the host/port changes: every asset this program pulls
    // comes from the same one, so in practice the connection is dialled once
    // per thread and then reused for the whole queue.
    if (cached.connection == nullptr || cached.host != host || cached.port != port) {
        if (cached.connection != nullptr) {
            a.closeHandle(cached.connection);
            cached.connection = nullptr;
        }
        cached.connection = a.connect(cached.session, host.c_str(), port, 0);
        cached.host = host;
        cached.port = port;
    }
    void* connection = cached.connection;
    void* request = nullptr;
    if (connection != nullptr) {
        request = a.openRequest(connection, L"GET", object.c_str(), nullptr, nullptr, nullptr,
            secure ? kSecure : 0);
    }
    bool ok = false;
    if (request != nullptr && a.sendRequest(request, nullptr, 0, nullptr, 0, 0, 0) != 0
        && a.receiveResponse(request, nullptr) != 0) {
        unsigned long status = 0;
        unsigned long statusLen = sizeof(status);
        a.queryHeaders(request, 19 /*WINHTTP_QUERY_STATUS_CODE*/ | kQueryFlagNumber, nullptr, &status,
            &statusLen, nullptr);
        if (status != 200) {
            error = "HTTP " + std::to_string(status);
        } else {
            long long total = 0;
            unsigned long lengthLen = sizeof(total);
            unsigned long lengthValue = 0;
            if (a.queryHeaders(request, kQueryContentLength | kQueryFlagNumber, nullptr, &lengthValue,
                    &lengthLen, nullptr)
                != 0) {
                total = static_cast<long long>(lengthValue);
            }
            std::vector<char> buffer(128 * 1024);
            long long received = 0;
            ok = true;
            while (true) {
                unsigned long available = 0;
                if (a.queryDataAvailable(request, &available) == 0) {
                    ok = false;
                    error = "connection lost";
                    break;
                }
                if (available == 0) {
                    break; // end of response
                }
                const unsigned long want = std::min<unsigned long>(available, static_cast<unsigned long>(buffer.size()));
                unsigned long read = 0;
                if (a.readData(request, buffer.data(), want, &read) == 0 || read == 0) {
                    ok = false;
                    error = "read failed";
                    break;
                }
                received += static_cast<long long>(read);
                if (!onChunk(buffer.data(), read, received, total)) {
                    error = "cancelled";
                    ok = false;
                    break;
                }
            }
        }
    } else if (error.empty()) {
        error = "request failed";
    }
    if (request != nullptr) {
        a.closeHandle(request);
    }
    // session / connection stay in httpSession() - they are reused by the next
    // file on this thread, which is the whole point.
    return ok;
}
} // namespace http

// ---------------------------------------------------------------------------
// Text / path conversion. Everything the UI shows or compares is UTF-8, every
// path stays native (UTF-16).
//
// Text must NEVER be routed through std::filesystem::path to get UTF-8 out of
// it: path's narrow form on Windows is the *ANSI code page* (Shift-JIS / cp936
// on a Japanese or Chinese machine) and libc++ throws filesystem_error on any
// byte sequence that is not valid ANSI. That is what used to kill this tool
// when a kana was typed into the search box - the kana's UTF-8 is E3 81 82,
// whose first two bytes are a valid Shift-JIS char and whose third is a lone
// lead byte, so the conversion failed inside windowText() and the uncaught
// exception ended the process (0xc0000409 in ucrtbase, via std::terminate).
// ---------------------------------------------------------------------------
std::string toUtf8(const std::wstring& text)
{
    if (text.empty()) {
        return {};
    }
    const int length = static_cast<int>(text.size());
    const int size = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), length, nullptr, 0, nullptr, nullptr);
    std::string utf8(static_cast<std::size_t>(std::max(0, size)), '\0');
    if (size > 0) {
        WideCharToMultiByte(CP_UTF8, 0, text.c_str(), length, utf8.data(), size, nullptr, nullptr);
    }
    return utf8;
}

// Path as UTF-8 text, for logs and notes. path::string() would narrow through
// the ANSI code page instead, which throws on anything it cannot represent.
std::string pathText(const fs::path& path)
{
    return toUtf8(path.native());
}

// ---------------------------------------------------------------------------
// Song data (musics.json / music-vocals.json / music-levels.json)
// ---------------------------------------------------------------------------
struct VocalVersion
{
    int id = 0;
    std::string type;
    std::string caption;
    std::string asset;
    std::string singers;
};

struct Song
{
    int id = 0;
    std::string title;
    std::string kana;
    std::string lyricist;
    std::string composer;
    std::string arranger;
    std::string jacket; // assetbundleName, e.g. jacket_s_374
    double fillerSec = 0.0;
    std::array<int, 5> levels{0, 0, 0, 0, 0};
    // Whether `levels` came from the official table at all. A song the table
    // does not know about (a CN-only one before the table was refreshed, or a
    // brand new JP song) has all five entries at 0 - which reads as "this song
    // has no difficulty whatsoever" unless something records that the table
    // simply has no row for it. The detail panel uses this to keep the
    // difficulty boxes usable instead of greying all five out.
    bool levelsKnown = false;
    // 这首歌有哪些 2D MV 版本（来自 music-mv.json，见 .workbuddy/tools/gen_music_mv.py）。
    // original = live/2dmode/original_mv（原曲 MV）
    // sekai    = live/2dmode/sekai_mv（セカイ MV，游戏默认那版）
    bool mvOriginal = false;
    bool mvSekai = false;
    std::vector<VocalVersion> vocals;
};

const char* kDiffNames[5] = {"easy", "normal", "hard", "expert", "master"};

// The version the game itself would pick for a song (music-vocals' セカイver),
// used when a bulk download should not drag every alternate vocal along.
std::size_t defaultVocalIndex(const Song& song)
{
    for (std::size_t i = 0; i < song.vocals.size(); ++i) {
        if (song.vocals[i].type == "sekai") {
            return i;
        }
    }
    return 0;
}

std::vector<Song> gSongs;
// Community song aliases (music-aliases.json), small-cased alias -> song ids.
// The same table the game's song select reads; the list here searches by title
// only, so "tyw" / "梦开始的地方" need it to find Tell Your World.
// Exact match on purpose - the table is full of two-letter entries.
std::map<std::string, std::vector<int>> gAliasIndex;
// song id -> its aliases, built while the table is read. Note this is NOT the
// struct member of the same shape (that one feeds the alias panel and is only
// rebuilt when the window is created, i.e. never in `--list` runs) - the search
// has to work in both.
std::map<int, std::vector<std::string>> gAliasesById;

bool aliasContainsPartial(int musicId, const std::string& needleLower)
{
    const auto it = gAliasesById.find(musicId);
    if (it == gAliasesById.end()) {
        return false;
    }
    for (const std::string& alias : it->second) {
        if (alias.find(needleLower) != std::string::npos) {
            return true;
        }
    }
    return false;
}
std::string gDataError;
// How many rows in musics.json were dropped because their id was already taken.
// Reported on the log so a broken table is visible instead of silently "just
// working" (see loadData).
int gDuplicateIds = 0;

std::string id4(int id)
{
    char buf[8];
    std::snprintf(buf, sizeof(buf), "%04d", id);
    return buf;
}

// ASCII case fold, for the search box and the alias table.
//
// The search used to be a raw byte compare, so "hype" did not find
// "Hype Dive" - a Latin title was only findable with the exact capitalisation
// the master table happens to use. Folding both sides fixes it. Only ASCII is
// folded: kana and kanji have no case, and a full Unicode fold would need ICU.
std::string foldCase(const std::string& text)
{
    std::string out = text;
    for (char& ch : out) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return out;
}

std::string jacketStem(const std::string& assetbundleName, int id)
{
    // Official assetbundle is "jacket_s_374"; unipjsk serves the *3 digit* stem.
    if (assetbundleName.rfind("jacket_s_", 0) == 0) {
        return assetbundleName;
    }
    return "jacket_s_" + std::to_string(id);
}

bool fileExists(const fs::path& path)
{
    std::error_code ec;
    return fs::exists(path, ec) && fs::is_regular_file(path, ec);
}

// ---------------------------------------------------------------------------
// Paths
//
// The chart folder is *always* "charts" next to the executable - the game and
// this tool agree on that. It used to default to "..\charts" (the build/
// layout, where the exe sits one level below the repo root), which quietly
// downloads to the *parent of the game folder* in a packaged release: the zip
// unpacks to CppSekai-<date>\ and "..\charts" lands outside it.
// ---------------------------------------------------------------------------
fs::path exeDirectory()
{
    wchar_t buffer[MAX_PATH * 2] = {};
    const DWORD length = GetModuleFileNameW(nullptr, buffer,
        static_cast<DWORD>(sizeof(buffer) / sizeof(buffer[0])));
    if (length == 0) {
        return fs::current_path();
    }
    fs::path exe(buffer, buffer + length);
    return exe.parent_path();
}

fs::path defaultChartsDir()
{
    return exeDirectory() / "charts";
}

// ---------------------------------------------------------------------------
// Downloader settings (chartdl.json, next to the exe).
// ---------------------------------------------------------------------------
struct DlSettings
{
    int closeAction = 0; // 0 = 退出程序, 1 = 隐藏到托盘
    bool notifyOnDone = true; // 下载完成弹气球
    bool minimizeToTray = false; // 最小化时也收进托盘
    // 批量下载时是否把每首歌的**所有**演唱版本都拉下来。关着（默认）时，
    // 「下载内容」面板没点开过的歌只下默认版本（セカイver，没有就第一个），
    // 一首歌从 5~7 个 5 MB 的 mp3 降到 1 个 —— 这是"下载很慢"最实际的一刀。
    bool allVocals = false;
    int threads = 8; // 并发连接数
    std::string outDir;  // remembered output folder (empty = default)
};

fs::path settingsPath()
{
    return exeDirectory() / "chartdl.json";
}

void loadDlSettings(DlSettings& settings)
{
    std::ifstream file(settingsPath(), std::ios::binary);
    if (!file) {
        return;
    }
    try {
        const nlohmann::json doc = nlohmann::json::parse(file);
        if (!doc.is_object()) {
            return;
        }
        settings.closeAction = doc.value("closeAction", settings.closeAction);
        settings.notifyOnDone = doc.value("notifyOnDone", settings.notifyOnDone);
        settings.minimizeToTray = doc.value("minimizeToTray", settings.minimizeToTray);
        settings.allVocals = doc.value("allVocals", settings.allVocals);
        settings.threads = doc.value("threads", settings.threads);
        settings.outDir = doc.value("outDir", settings.outDir);
    } catch (...) {
        // malformed: keep the defaults
    }
    settings.closeAction = std::clamp(settings.closeAction, 0, 1);
    settings.threads = std::clamp(settings.threads, 2, 16);
}

void saveDlSettings(const DlSettings& settings)
{
    nlohmann::json doc;
    doc["closeAction"] = settings.closeAction;
    doc["notifyOnDone"] = settings.notifyOnDone;
    doc["minimizeToTray"] = settings.minimizeToTray;
    doc["allVocals"] = settings.allVocals;
    doc["threads"] = settings.threads;
    doc["outDir"] = settings.outDir;
    std::ofstream file(settingsPath(), std::ios::binary);
    if (file) {
        file << doc.dump(2) << std::endl;
    }
}

// Reads one of the JSON tables from next to the exe / repo root.
bool readJson(const std::string& fileName, nlohmann::json& out)
{
    for (const fs::path& candidate : {fs::path(fileName), fs::path("..") / fileName,
             fs::path("../..") / fileName}) {
        std::ifstream file(candidate, std::ios::binary);
        if (!file) {
            continue;
        }
        try {
            out = nlohmann::json::parse(file);
            return true;
        } catch (const std::exception& e) {
            gDataError = std::string(fileName) + ": " + e.what();
            return false;
        }
    }
    gDataError = fileName + " not found (run it from the repo or drop it next to the exe)";
    return false;
}

void loadData()
{
    // Called once from main() (for --list / --download) and again by the GUI,
    // so it has to be idempotent: without the reset the song table doubled on
    // every call (715 -> 1430) and everything keyed off its index - the
    // "already downloaded" scan included - was done twice over.
    gSongs.clear();
    gDuplicateIds = 0;
    gDataError.clear();
    nlohmann::json musics;
    if (!readJson("musics.json", musics) || !musics.is_array()) {
        return;
    }
    // One id = one row. Every file name the downloader builds comes from the id
    // ("0374_normal.sus"), so a duplicated id would list the same song twice and
    // point two jobs at the same path. The upstream tables have shipped one id
    // twice, so the later copy is dropped here - and counted, so the log says it
    // instead of hiding the problem.
    std::set<int> seenIds;
    for (const auto& row : musics) {
        if (!row.is_object()) {
            continue;
        }
        Song song;
        song.id = row.value("id", 0);
        song.title = row.value("title", std::string{});
        song.kana = row.value("pronunciation", std::string{});
        song.lyricist = row.value("lyricist", std::string{});
        song.composer = row.value("composer", std::string{});
        song.arranger = row.value("arranger", std::string{});
        song.jacket = row.value("assetbundleName", std::string{});
        song.fillerSec = row.value("fillerSec", 0.0);
        if (song.id > 0 && !song.title.empty()) {
            if (!seenIds.insert(song.id).second) {
                ++gDuplicateIds;
                continue;
            }
            gSongs.push_back(std::move(song));
        }
    }

    nlohmann::json vocals;
    if (readJson("music-vocals.json", vocals) && vocals.is_object()) {
        std::map<int, size_t> byId;
        for (size_t i = 0; i < gSongs.size(); ++i) {
            byId[gSongs[i].id] = i;
        }
        for (auto it = vocals.begin(); it != vocals.end(); ++it) {
            const auto found = byId.find(std::atoi(it.key().c_str()));
            if (found == byId.end() || !it.value().is_array()) {
                continue;
            }
            for (const auto& row : it.value()) {
                VocalVersion version;
                version.id = row.value("id", 0);
                version.type = row.value("type", std::string{});
                version.caption = row.value("caption", std::string{});
                version.asset = row.value("asset", std::string{});
                if (row.contains("singers") && row["singers"].is_array()) {
                    for (const auto& singer : row["singers"]) {
                        if (!singer.is_string()) {
                            continue;
                        }
                        if (!version.singers.empty()) {
                            version.singers += "、";
                        }
                        version.singers += singer.get<std::string>();
                    }
                }
                if (!version.asset.empty()) {
                    gSongs[found->second].vocals.push_back(std::move(version));
                }
            }
        }
    }

    // Community song aliases (music-aliases.json, next to the tables above).
    // Same export the game reads - .workbuddy/tools/fetch_music_aliases.py.
    gAliasIndex.clear();
    gAliasesById.clear();
    nlohmann::json aliases;
    if (readJson("music-aliases.json", aliases) && aliases.is_object()) {
        for (auto it = aliases.begin(); it != aliases.end(); ++it) {
            const int musicId = std::atoi(it.key().c_str());
            if (musicId <= 0 || !it.value().is_array()) {
                continue;
            }
            for (const auto& row : it.value()) {
                if (!row.is_string()) {
                    continue;
                }
                std::string alias = foldCase(row.get<std::string>());
                if (alias.empty()) {
                    continue;
                }
                std::vector<int>& ids = gAliasIndex[alias];
                if (std::find(ids.begin(), ids.end(), musicId) == ids.end()) {
                    ids.push_back(musicId);
                }
                gAliasesById[musicId].push_back(alias);
            }
        }
    }

    nlohmann::json levels;
    if (readJson("music-levels.json", levels) && levels.is_object()) {
        std::map<int, size_t> byId;
        for (size_t i = 0; i < gSongs.size(); ++i) {
            byId[gSongs[i].id] = i;
        }
        for (auto it = levels.begin(); it != levels.end(); ++it) {
            const auto found = byId.find(std::atoi(it.key().c_str()));
            if (found == byId.end() || !it.value().is_array()) {
                continue;
            }
            const auto& arr = it.value();
            bool anyLevel = false;
            for (size_t d = 0; d < arr.size() && d < 5; ++d) {
                if (arr[d].is_number()) {
                    gSongs[found->second].levels[d] = arr[d].get<int>();
                    anyLevel = anyLevel || arr[d].get<int>() > 0;
                }
            }
            // An all-zero row is not knowledge, it is a placeholder: leave the
            // song marked unknown so the detail panel keeps every difficulty
            // on offer (see Song::levelsKnown).
            gSongs[found->second].levelsKnown = anyLevel;
        }
    }

    // 2D MV 可用性：{"0036": ["original","sekai"], ...}
    nlohmann::json mvs;
    if (readJson("music-mv.json", mvs) && mvs.is_object()) {
        std::map<int, size_t> byId;
        for (size_t i = 0; i < gSongs.size(); ++i) {
            byId[gSongs[i].id] = i;
        }
        for (auto it = mvs.begin(); it != mvs.end(); ++it) {
            const auto found = byId.find(std::atoi(it.key().c_str()));
            if (found == byId.end() || !it.value().is_array()) {
                continue;
            }
            for (const auto& kind : it.value()) {
                if (!kind.is_string()) {
                    continue;
                }
                const std::string k = kind.get<std::string>();
                if (k == "original") {
                    gSongs[found->second].mvOriginal = true;
                } else if (k == "sekai") {
                    gSongs[found->second].mvSekai = true;
                }
            }
        }
    }
}

// ---------------------------------------------------------------------------
// Download jobs
// ---------------------------------------------------------------------------
enum class JobState
{
    Waiting,
    Active,
    Done,
    Failed,
    Skipped,
};

struct Job
{
    std::string url;
    fs::path path;
    // Tried when `url` answers 404, writing to `fallbackPath`. Only the 2D MV
    // jobs use it (`.mp4` -> `.usm`, see mvUrl): the mirror changed container
    // format, and a song that was only ever published as .usm should still be
    // downloadable instead of showing a bare 404.
    std::string fallbackUrl;
    fs::path fallbackPath;
    JobState state = JobState::Waiting;
    long long bytes = 0;
    long long total = 0;
    std::string note;
};

// Everything worth keeping also goes to chartdl.log: the GUI has no console
// attached when it is started from Explorer, so stdout is a black hole there
// (the game solves the same problem the same way).
std::ofstream& logFile()
{
    static std::ofstream file("chartdl.log", std::ios::out | std::ios::trunc);
    return file;
}

void note(const std::string& text)
{
    std::printf("%s\n", text.c_str());
    std::fflush(stdout);
    logFile() << text << '\n';
    logFile().flush();
}

std::mutex gJobMutex;
std::vector<Job> gJobs;
std::atomic<bool> gCancel{false};
std::atomic<bool> gRunning{false};
// How many workers are still alive. gRunning may only drop to false when the
// last one leaves: with a pool of threads the first one to run out of work
// would otherwise report the queue as finished while its siblings are still
// downloading (and the UI would stop updating the progress).
std::atomic<int> gActiveWorkers{0};
// How many files are fetched at once. A chart pack is dozens of small .sus
// files plus a few MB of audio, so the per-file cost is dominated by TLS / TTFB
// rather than bandwidth - parallel connections are what moves the wall clock.
// The asset hosts are behind Cloudflare; 4 was visibly under-using a normal
// home connection, so the default is 8 and the settings window can pick
// 4 / 8 / 12 / 16 (some links / CDNs rate-limit very high fan-out).
std::atomic<int> gDownloadThreads{8};
// Wall clock (GetTickCount64 seconds) when the current queue started, and the
// smoothed remaining-time estimate built from it. gEtaSec is UI-thread only.
std::atomic<double> gQueueStartSec{-1.0};
double gEtaSec = -1.0;
std::vector<std::string> gLog;
std::mutex gLogMutex;

void logLine(const std::string& text)
{
    std::lock_guard<std::mutex> lock(gLogMutex);
    gLog.push_back(text);
    note(text);
}

// Files the game looks for, per song. `wantAudio` controls the BGM variants.
fs::path chartPath(const fs::path& dir, int id, const char* diff)
{
    return dir / (id4(id) + "_" + diff + ".sus");
}

fs::path audioPath(const fs::path& dir, const VocalVersion& version, int id)
{
    if (!version.asset.empty()) {
        return dir / (version.asset + ".mp3");
    }
    return dir / (id4(id) + ".mp3");
}

fs::path jacketPath(const fs::path& dir, const Song& song)
{
    return dir / (id4(song.id) + ".png");
}

// MV 统一放 <charts>/mv/<id4><ext>，演奏那边两种扩展名都认（见 main.cpp 的
// mv 打开处）。镜像在 2026-12-03 起把 2D MV 从 .usm 换成了 .mp4，所以新下载
// 落 .mp4；.usm 仍然接受，老库里的文件不用重下。
fs::path mvPath(const fs::path& dir, const Song& song, bool sekai, const char* ext = ".mp4")
{
    // 镜像上两版同名，本地必须分开：原曲 <id4>.<ext> / セカイ <id4>_sekai.<ext>。
    // 播放器优先读前者，没有才回退后者。
    return dir / "mv" / (id4(song.id) + (sekai ? "_sekai" : "") + ext);
}

// The sidecar. Named here rather than inline in writeSidecar so the two places
// that have to agree on it - writing it and deleting it - cannot drift apart.
fs::path sidecarPath(const fs::path& dir, int id)
{
    return dir / (id4(id) + ".json");
}

// ---------------------------------------------------------------------------
// Where the files come from
//
// Three sources, picked by id:
//   * id <  10000 - the Japanese server table. **谱面**走 Sekai Viewer 的 JP 镜像
//     （`storage.sekai.best/sekai-jp-assets`），音频 / 曲绘仍走 unipjsk。
//   * id >= 10000 - CN-only songs (11001+). unipjsk does not carry them (every
//     path 404s), but Sekai Viewer mirrors the CN asset bundle on S3, and the
//     layout there differs: vocal assets are named vs_/se_/an_ instead of
//     vocal_s_/sekai_/another_, jackets use the 5-digit "jacket_s_11017".
//     两边的谱面都是 `<id4>_01/<diff>.txt`。
// The id is a reliable discriminator - the JP table tops out at 804.
//
// 2026-12-04：**unipjsk 的 `/startapp/music/music_score/` 整个目录开始一律 403**
// （任何文件名、任何 UA 都一样；同一台机器上的 jacket / mp3 还是 200，所以不是 IP
// 或 UA 被封，是这个目录不再公开）。表现就是 chartdl 一片
// `[fail] 0138_master.sus HTTP 403`、成功 0。换成 sekai.best 的 JP 镜像后
// 内容逐字节相同（`0138_01/master.txt` 79390 B = 本地 `0138_master.sus` 79390 B）。
// 老地址留着当兜底：镜像偶尔会缺一首刚上的歌，而 unipjsk 哪天恢复了也还能用。
// ---------------------------------------------------------------------------
constexpr int kCnIdMin = 10000;
constexpr const char* kCnAssetBase = "https://storage.sekai.best/sekai-cn-assets";
constexpr const char* kJpAssetBase = "https://storage.sekai.best/sekai-jp-assets";

std::string chartUrl(const Song& song, const char* diff)
{
    const char* base = song.id >= kCnIdMin ? kCnAssetBase : kJpAssetBase;
    return std::string(base) + "/music/music_score/" + id4(song.id) + "_01/" + diff + ".txt";
}

// 老的 unipjsk 谱面地址（现在 403，只当兜底；CN 歌它没有）。
std::string chartUrlLegacy(const Song& song, const char* diff)
{
    if (song.id >= kCnIdMin) {
        return {};
    }
    return "https://assets.unipjsk.com/startapp/music/music_score/" + id4(song.id) + "_01/" + diff;
}

std::string audioUrl(const VocalVersion& version, int id)
{
    const std::string asset = version.asset.empty() ? id4(id) + "_01" : version.asset;
    if (id >= kCnIdMin) {
        return std::string(kCnAssetBase) + "/music/long/" + asset + "/" + asset + ".mp3";
    }
    return "https://assets.unipjsk.com/ondemand/music/long/" + asset + "/" + asset + ".mp3";
}

// 两个版本的 2D MV 在镜像上是两个目录，文件同名，所以本地也必须分开存。
//
// 2026-12-03 起镜像把 2D MV 从 Sofdec2 `.usm` 转成了 H.264 `.mp4`（同一目录、
// 同样 576x328 / 24fps，只是换了容器和编码）。先请求 `.mp4`，404 再回退 `.usm`：
// 镜像仍留着的旧文件、以及手上有老备份的人都能继续用。
std::string mvUrl(const Song& song, bool sekai, const char* ext)
{
    const char* sub = sekai ? "sekai_mv" : "original_mv";
    return std::string("https://storage.exmeaning.com/sekai-jp-assets/live/2dmode/") + sub
        + "/" + id4(song.id) + "/" + id4(song.id) + ext;
}

std::string jacketUrl(const Song& song)
{
    const std::string stem = jacketStem(song.jacket, song.id);
    if (song.id >= kCnIdMin) {
        return std::string(kCnAssetBase) + "/music/jacket/" + stem + "/" + stem + ".png";
    }
    return "https://assets.unipjsk.com/startapp/music/jacket/" + stem + "/" + stem + ".png";
}

// ---------------------------------------------------------------------------
// What is already on disk.
//
// Every file name this tool produces is derived from the song id
// ("0374_normal.sus", "se_0374_01.mp3", "0374.png"), i.e. pure ASCII, so the
// scan compares native (UTF-16) file names against widened ASCII expectations -
// never through fs::path's narrow side, which is the ANSI code page.
// ---------------------------------------------------------------------------
struct SongFiles
{
    bool chart[5] = {false, false, false, false, false};
    bool jacket = false;
    // 已下载的 2D MV：mv/<id4>.mp4|.usm（原曲）/ mv/<id4>_sekai.mp4|.usm（セカイ）
    bool mvOriginal = false;
    bool mvSekai = false;
    bool sidecar = false;
    std::vector<bool> vocal; // one entry per Song::vocals

    int haveCharts = 0;
    int wantCharts = 0; // difficulties the song actually has (level > 0)
    // Every difficulty the song has, plus the jacket and the metadata sidecar.
    // Vocal versions are deliberately *not* part of this: unipjsk is missing
    // some of them for good, and a song that can never be called "done" would
    // leave its row tickable forever.
    bool complete = false;
    bool any = false;
};

std::vector<SongFiles> scanDownloaded(const std::vector<Song>& songs, const fs::path& dir)
{
    std::vector<SongFiles> out(songs.size());
    std::set<std::wstring> present;
    {
        std::error_code ec;
        for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
            std::error_code kindEc;
            if (!it->is_regular_file(kindEc)) {
                continue; // the ".part" of a run in flight is not a download yet
            }
            std::wstring name = it->path().filename().native();
            if (name.size() > 5 && name.compare(name.size() - 5, 5, L".part") == 0) {
                continue;
            }
            present.insert(std::move(name));
        }
    }
    auto has = [&](const std::string& name) { return present.count(http::widen(name)) != 0; };

    // MV 在 mv/ 子目录里，顶层那次扫描看不到，单独再扫一遍。
    std::set<std::wstring> mvPresent;
    {
        std::error_code ec;
        for (fs::directory_iterator it(dir / "mv", ec), end; !ec && it != end; it.increment(ec)) {
            std::error_code kindEc;
            if (!it->is_regular_file(kindEc)) {
                continue;
            }
            mvPresent.insert(it->path().filename().native());
        }
    }
    auto mvHas = [&](const std::string& name) { return mvPresent.count(http::widen(name)) != 0; };

    for (std::size_t i = 0; i < songs.size(); ++i) {
        const Song& song = songs[i];
        SongFiles files;
        files.vocal.assign(song.vocals.size(), false);
        for (int d = 0; d < 5; ++d) {
            files.chart[d] = has((id4(song.id) + "_" + kDiffNames[d] + ".sus"));
            files.haveCharts += files.chart[d] ? 1 : 0;
            files.wantCharts += song.levels[static_cast<std::size_t>(d)] > 0 ? 1 : 0;
        }
        files.jacket = has(id4(song.id) + ".png");
        // Both containers count as "the MV is here": .mp4 is what the mirror
        // serves now, .usm is what older downloads left behind.
        files.mvOriginal = mvHas(id4(song.id) + ".mp4") || mvHas(id4(song.id) + ".usm");
        files.mvSekai = mvHas(id4(song.id) + "_sekai.mp4") || mvHas(id4(song.id) + "_sekai.usm");
        files.sidecar = has(id4(song.id) + ".json");
        for (std::size_t v = 0; v < song.vocals.size(); ++v) {
            const std::string asset = song.vocals[v].asset.empty() ? id4(song.id) + "_01"
                                                                   : song.vocals[v].asset;
            files.vocal[v] = has(asset + ".mp3");
        }
        const int wantCharts = files.wantCharts > 0 ? files.wantCharts : 5;
        files.complete = files.haveCharts >= wantCharts && files.jacket && files.sidecar;
        files.any = files.haveCharts > 0 || files.jacket || files.sidecar
            || files.mvOriginal || files.mvSekai
            || std::any_of(files.vocal.begin(), files.vocal.end(), [](bool v) { return v; });
        out[i] = std::move(files);
    }
    return out;
}

// Sidecar the game reads next to the chart (<id4>.json).
void writeSidecar(const fs::path& dir, const Song& song, const std::vector<VocalVersion>& vocals)
{
    nlohmann::json doc;
    doc["title"] = song.title;
    doc["artist"] = song.composer.empty() ? song.lyricist : song.composer;
    if (!song.lyricist.empty()) {
        doc["lyricist"] = song.lyricist;
    }
    if (!song.composer.empty()) {
        doc["composer"] = song.composer;
    }
    if (!song.arranger.empty()) {
        doc["arranger"] = song.arranger;
    }
    // The game derives the singers from the chosen version when it has the
    // vocal table; this keeps the file useful on its own too (first version).
    if (!vocals.empty() && !vocals.front().singers.empty()) {
        doc["vocal"] = vocals.front().singers;
    }
    if (song.fillerSec > 0.0) {
        doc["fillerSec"] = song.fillerSec;
    }
    std::ofstream out(sidecarPath(dir, song.id), std::ios::binary);
    if (out) {
        out << doc.dump(2) << std::endl;
    }
}

struct Request
{
    bool diffs[5] = {true, true, true, true, true};
    std::vector<size_t> vocalIndexes; // indexes into Song::vocals
    bool jacket = true;
    bool sidecar = true;
    // 2D MV：位掩码。0 = 不下，1 = 原曲 MV，2 = セカイ MV，3 = 两个都要。
    // 单首 10~40 MB，而且只有 358 首有（music-mv.json）。
    int mv = 0;
};

// Builds jobs for one song. Existing files become Skipped jobs (shown as such in
// the UI) unless `force`.
void queueSong(const Song& song, const Request& request, const fs::path& dir, bool force)
{
    std::error_code ec;
    fs::create_directories(dir, ec);
    auto add = [&](const std::string& url, const fs::path& path,
                   const std::string& fallbackUrl = {}, const fs::path& fallbackPath = {}) {
        std::lock_guard<std::mutex> lock(gJobMutex);
        // One file, one job. A path can legitimately be asked for twice - the
        // 下载内容 panel can hand out the same vocal index twice (see the guard
        // in updateDetailPanel, which is what keeps the duplicated row from ever
        // being created), and two entries of a vocal table can share an asset -
        // and a second job would just re-fetch what the first one is already
        // writing to the same .part.
        for (const Job& existing : gJobs) {
            if (existing.path == path) {
                return;
            }
        }
        Job job;
        job.url = url;
        job.path = path;
        job.fallbackUrl = fallbackUrl;
        job.fallbackPath = fallbackPath;
        if (!force && fileExists(path)) {
            job.state = JobState::Skipped;
            job.note = "already there";
        }
        gJobs.push_back(std::move(job));
    };

    for (int d = 0; d < 5; ++d) {
        // The detail panel may still have all five ticked, but the master table
        // says this song only has three: queueing the other two only produces
        // 404s (and a retry each, since a 404 is a final answer but still costs
        // a request). Unknown levels keep all five - a CN-only song with no row
        // in music-levels.json must not silently lose its charts.
        if (request.diffs[d] && (!song.levelsKnown || song.levels[static_cast<std::size_t>(d)] > 0)) {
            // 镜像优先、unipjsk 兜底。同一个本地文件名，两个 URL 只是来源不同。
            add(chartUrl(song, kDiffNames[d]), chartPath(dir, song.id, kDiffNames[d]),
                chartUrlLegacy(song, kDiffNames[d]), chartPath(dir, song.id, kDiffNames[d]));
        }
    }
    for (const size_t index : request.vocalIndexes) {
        if (index < song.vocals.size()) {
            add(audioUrl(song.vocals[index], song.id), audioPath(dir, song.vocals[index], song.id));
        }
    }
    if (request.jacket) {
        add(jacketUrl(song), jacketPath(dir, song));
    }
    if ((request.mv & 1) != 0 && song.mvOriginal) {
        fs::create_directories(dir / "mv", ec);
        add(mvUrl(song, false, ".mp4"), mvPath(dir, song, false, ".mp4"),
            mvUrl(song, false, ".usm"), mvPath(dir, song, false, ".usm"));
    }
    if ((request.mv & 2) != 0 && song.mvSekai) {
        fs::create_directories(dir / "mv", ec);
        add(mvUrl(song, true, ".mp4"), mvPath(dir, song, true, ".mp4"),
            mvUrl(song, true, ".usm"), mvPath(dir, song, true, ".usm"));
    }
    if (request.sidecar) {
        writeSidecar(dir, song, [&] {
            std::vector<VocalVersion> picked;
            for (const size_t index : request.vocalIndexes) {
                if (index < song.vocals.size()) {
                    picked.push_back(song.vocals[index]);
                }
            }
            return picked;
        }());
    }
}

void worker()
{
    while (true) {
        size_t index = gJobs.size();
        {
            std::lock_guard<std::mutex> lock(gJobMutex);
            for (size_t i = 0; i < gJobs.size(); ++i) {
                if (gJobs[i].state == JobState::Waiting) {
                    index = i;
                    gJobs[i].state = JobState::Active;
                    break;
                }
            }
        }
        if (index == gJobs.size()) {
            break;
        }
        if (gCancel.load()) {
            std::lock_guard<std::mutex> lock(gJobMutex);
            gJobs[index].state = JobState::Failed;
            gJobs[index].note = "cancelled";
            continue;
        }
        // Copy the addresses: the UI thread can still push_back into gJobs,
        // which would invalidate any reference held here.
        const std::string url = gJobs[index].url;
        const fs::path path = gJobs[index].path;
        const std::string fallbackUrl = gJobs[index].fallbackUrl;
        const fs::path fallbackPath = gJobs[index].fallbackPath;
        // The 2D MV job asks for .mp4 and falls back to .usm when that 404s,
        // so the file actually written (and its .part) has to be decided here
        // rather than up front.
        std::string targetUrl = url;
        fs::path targetPath = path;
        auto partPathFor = [](const fs::path& p) { return fs::path(p.native() + L".part"); };
        std::error_code ec;
        fs::create_directories(targetPath.parent_path(), ec);
        fs::path partPath = partPathFor(targetPath);
        std::ofstream out(partPath, std::ios::binary);
        if (!out) {
            std::lock_guard<std::mutex> lock(gJobMutex);
            gJobs[index].state = JobState::Failed;
            gJobs[index].note = "cannot write " + pathText(partPath);
            continue;
        }
        std::string error;
        bool ok = false;
        // Two attempts, because a pooled keep-alive connection can have been
        // closed by the server between two files - we hand WinHTTP a socket that
        // is already gone and get a request/read failure back. The retry drops
        // the cached connection and starts the file over; the .part is truncated
        // first so no half-written bytes survive into the fresh attempt.
        const auto fetch = [&]() {
            for (int attempt = 0; attempt < 2 && !ok; ++attempt) {
                if (attempt > 0) {
                    http::dropConnection();
                    out.close();
                    out.open(partPath, std::ios::binary | std::ios::trunc);
                    if (!out) {
                        break;
                    }
                    {
                        std::lock_guard<std::mutex> lock(gJobMutex);
                        gJobs[index].bytes = 0;
                        gJobs[index].total = 0;
                    }
                    error.clear();
                }
                ok = http::get(targetUrl,
                    [&](const char* data, size_t len, long long received, long long total) {
                        out.write(data, static_cast<std::streamsize>(len));
                        // Make progress visible on disk: a file that is still
                        // in the ofstream buffer reads 0 bytes while a slow
                        // transfer crawls, which looks like a hang.
                        if (received == static_cast<long long>(len)
                            || received % (256 * 1024) < static_cast<long long>(len)) {
                            out.flush();
                        }
                        std::lock_guard<std::mutex> lock(gJobMutex);
                        gJobs[index].bytes = received;
                        gJobs[index].total = total;
                        return !gCancel.load();
                    },
                    error);
                // An HTTP status is a final answer (404 = this song has no such
                // file), not a dead socket - do not retry it.
                if (!ok && error.rfind("HTTP ", 0) == 0) {
                    break;
                }
            }
        };
        fetch();
        // 服务器给了 HTTP 状态就说明这个 URL 是死路，别重试，换 job 里那条备用
        // URL：404 = 这个镜像没有那个容器（2D MV 2026-12-03 从 .usm 换成 .mp4），
        // 403 = 这个目录不再公开（unipjsk 的 music_score，2026-12-04 起）。
        // 两个都只有"另一个 URL 也拿不到"才算失败。
        if (!ok && !fallbackUrl.empty() && error.rfind("HTTP ", 0) == 0) {
            out.close();
            std::error_code removeEc;
            fs::remove(partPath, removeEc);
            targetUrl = fallbackUrl;
            targetPath = fallbackPath;
            partPath = partPathFor(targetPath);
            {
                // The queue row shows the path the job writes; it is the .usm
                // one now, not the .mp4 the job started with.
                std::lock_guard<std::mutex> lock(gJobMutex);
                gJobs[index].path = targetPath;
            }
            fs::create_directories(targetPath.parent_path(), removeEc);
            out.open(partPath, std::ios::binary | std::ios::trunc);
            if (out) {
                {
                    std::lock_guard<std::mutex> lock(gJobMutex);
                    gJobs[index].bytes = 0;
                    gJobs[index].total = 0;
                }
                error.clear();
                fetch();
            }
        }
        out.close();
        {
            std::lock_guard<std::mutex> lock(gJobMutex);
            if (ok && !gCancel.load()) {
                gJobs[index].state = JobState::Done;
            } else {
                gJobs[index].state = JobState::Failed;
                gJobs[index].note = error.empty() ? "download failed" : error;
            }
        }
        if (ok && !gCancel.load()) {
            std::error_code renameEc;
            fs::remove(targetPath, renameEc);
            fs::rename(partPath, targetPath, renameEc);
            logLine("[ok]   " + pathText(targetPath.filename()));
        } else {
            std::error_code removeEc;
            fs::remove(partPath, removeEc);
            logLine("[fail] " + pathText(targetPath.filename()) + "  " + error);
        }
    }
    // Only the last worker to leave may declare the queue finished: with a pool
    // of threads the first one to run out of work would otherwise flip gRunning
    // while its siblings are still downloading, and the UI would stop updating
    // the bar and call it "全部完成" early.
    if (gActiveWorkers.fetch_sub(1) <= 1) {
        gRunning.store(false);
        logLine("[done] queue finished");
    }
}

// How many files are fetched at once (see gDownloadThreads).
int downloadThreads()
{
    return std::clamp(gDownloadThreads.load(), 2, 16);
}

void startWorker()
{
    if (gRunning.exchange(true)) {
        return;
    }
    gCancel.store(false);
    const int threads = downloadThreads();
    gActiveWorkers.store(threads);
    for (int i = 0; i < threads; ++i) {
        std::thread(worker).detach();
    }
}

std::string humanBytes(long long bytes)
{
    if (bytes < 1024) {
        return std::to_string(bytes) + " B";
    }
    if (bytes < 1024 * 1024) {
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%.0f KB", static_cast<double>(bytes) / 1024.0);
        return buf;
    }
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.1f MB", static_cast<double>(bytes) / (1024.0 * 1024.0));
    return buf;
}

double nowSeconds()
{
    return static_cast<double>(GetTickCount64()) / 1000.0;
}

// "1 分 23 秒" / "45 秒". The ETA is a rough number by nature, so it is spelled
// out rather than formatted as a clock.
std::string formatEta(double seconds)
{
    if (seconds < 1.0) {
        return "不到 1 秒";
    }
    const int total = static_cast<int>(seconds + 0.5);
    char buf[32];
    if (total >= 60) {
        std::snprintf(buf, sizeof(buf), "%d 分 %d 秒", total / 60, total % 60);
    } else {
        std::snprintf(buf, sizeof(buf), "%d 秒", total);
    }
    return buf;
}

// ---------------------------------------------------------------------------
// CLI
// ---------------------------------------------------------------------------
void printUsage()
{
    std::printf(
        "chartdl - CppSekai chart downloader\n"
        "\n"
        "  chartdl.exe                          GUI\n"
        "  chartdl.exe --list [filter]          print the song table\n"
        "  chartdl.exe --download <ids>         ids: 374 or 374,75,127\n"
        "              [--diffs all|easy,normal,hard,expert,master]\n"
        "              [--vocals all|0,1,2]      indexes into the song's version list\n"
        "              [--out <dir>]             default: charts next to the exe\n"
        "              [--no-jacket] [--no-sidecar] [--mv] [--force]\n"
        "  chartdl.exe --screenshot <png> [--screenshot-time <sec>]\n"
        "              [--dpi <96|120|144|192>]   force the layout scale (default:\n"
        "                                          the system DPI)\n"
        "              [--open-settings]         also open the settings window\n"
        "                                          (headless layout check)\n"
        "              [--select <row>]          select a song row first (headless\n"
        "                                          check for the right-hand panel)\n"
        "              [--delete-selected]       press 删除文件 on that row, with no\n"
        "                                          confirmation box (deletes for real,\n"
        "                                          so point --out at a scratch dir)\n"
        "\n"
        "Source: assets.unipjsk.com for the Japanese songs; the CN-only ones\n"
        "        (id 11001+, e.g. Hype Dive) come from the sekai-cn-assets bucket\n"
        "        at storage.sekai.best - see the URL helpers for the layout.\n");
}

int runJobQueue(std::string& error)
{
    if (gJobs.empty()) {
        error = "nothing to download";
        return 1;
    }
    gRunning.store(true);
    gQueueStartSec.store(nowSeconds());
    const int threads = downloadThreads();
    gActiveWorkers.store(threads);
    {
        std::vector<std::thread> pool;
        pool.reserve(threads);
        for (int i = 0; i < threads; ++i) {
            pool.emplace_back(worker);
        }
        for (std::thread& thread : pool) {
            thread.join();
        }
    }
    size_t done = 0;
    size_t failed = 0;
    size_t skipped = 0;
    for (const Job& job : gJobs) {
        done += job.state == JobState::Done ? 1 : 0;
        failed += job.state == JobState::Failed ? 1 : 0;
        skipped += job.state == JobState::Skipped ? 1 : 0;
    }
    std::printf("downloaded %zu, skipped %zu, failed %zu\n", done, skipped, failed);
    return failed == 0 ? 0 : 1;
}

// ---------------------------------------------------------------------------
// Win32 UI
//
// Plain common controls on purpose: a ListView with checkboxes, an edit box, a
// progress bar and a log. Nothing is skinned, nothing is drawn by hand, and the
// text is Chinese - it is a small utility, not the game.
// ---------------------------------------------------------------------------
namespace
{
    // widen() lives in namespace http above.
    using http::widen;

    constexpr int kIdSearch = 1000;
    constexpr int kIdOutDir = 1001;
    constexpr int kIdBrowse = 1002;
    constexpr int kIdOpenDir = 1003;
    constexpr int kIdQueue = 1004;
    constexpr int kIdCancel = 1005;
    constexpr int kIdCheckAll = 1006;
    constexpr int kIdList = 1007;
    constexpr int kIdProgress = 1008;
    constexpr int kIdStatus = 1009;
    constexpr int kIdLog = 1010;
    constexpr int kIdDetailGroup = 1011;
    constexpr int kIdDetailTitle = 1012;
    constexpr int kIdJacket = 1013;
    constexpr int kIdSidecar = 1014;
    constexpr int kIdSettings = 1015;
    constexpr int kIdMv = 1021;
    constexpr int kIdTrayIcon = 1016;
    constexpr int kIdAliasGroup = 1017;
    constexpr int kIdAliasList = 1018;
    // The scroll container inside the 下载内容 group box (see
    // layoutDetailRows). 1019 leaves a gap for future controls.
    constexpr int kIdDetailBody = 1019;
    // Deletes the selected song's local files. Lives in the top button row with
    // the other song-selection actions (下载勾选的歌曲 / 全选 / 取消).
    constexpr int kIdDelete = 1020;
    constexpr int kIdDiffBase = 1100;  // 1100..1104 = EASY..MASTER
    constexpr int kIdVocalBase = 1120; // 1120.. = one per vocal version

    // Settings window controls.
    constexpr int kIdSetCloseExit = 1200;
    constexpr int kIdSetCloseTray = 1201;
    constexpr int kIdSetNotify = 1202;
    constexpr int kIdSetMinTray = 1203;
    constexpr int kIdSetOk = 1204;
    constexpr int kIdSetCancel = 1205;
    constexpr int kIdSetAllVocals = 1206;
    constexpr int kIdSetThreads = 1207;

    // Tray callback + the balloon the worker thread asks for. The tray icon
    // never calls back with the parent disabled, so WM_APP + 1 is free.
    constexpr UINT kTrayCallback = WM_APP + 1;
    constexpr int kTrayShow = 1300;
    constexpr int kTrayExit = 1301;

    HWND gList = nullptr;
    HWND gOutDirLabel = nullptr;
    HWND gSearchLabel = nullptr;
    HWND gSearch = nullptr;
    HWND gOutDirEdit = nullptr;
    HWND gQueueButton = nullptr;
    HWND gCancelButton = nullptr;
    HWND gDeleteButton = nullptr;
    HWND gProgress = nullptr;
    HWND gStatus = nullptr;
    HWND gLogList = nullptr;
    HWND gDetailTitle = nullptr;
    // Alias panel: it mirrors the song selected in the main list on the left -
    // one row per alias, empty when nothing is selected. Keyed by song id so
    // switching songs is just a lookup; the index itself is "alias -> ids" and
    // would have to be walked otherwise.
    std::map<int, std::vector<std::string>> gAliasBySong;
    // What the alias list is currently showing. Rebuilt on every selection
    // change; the virtual list re-reads it through LVN_GETDISPINFO.
    std::vector<std::string> gAliasRows;
    HWND gAliasList = nullptr;
    HWND gJacketCheck = nullptr;
    HWND gMvCombo = nullptr;
    // 0 = 不含 MV，1 = 原曲，2 = セカイ，3 = 两个（正好是 Request::mv 的位掩码）
    int gMvChoice = 0;
    HWND gSidecarCheck = nullptr;
    HWND gSettingsButton = nullptr;
    HWND gDiffChecks[5] = {};
    std::vector<HWND> gVocalChecks;
    HFONT gFont = nullptr;

    // What of each song is already in the output folder (parallel to gSongs).
    std::vector<SongFiles> gFiles;
    // Set while rebuildList / rebuild-with-revert is poking the check states,
    // so LVN_ITEMCHANGED does not fight it (and does not recurse).
    bool gSyncingChecks = false;

    // Splitter positions, in real pixels. -1 = not laid out yet, so the first
    // WM_SIZE picks the default and later ones keep whatever the user dragged.
    // gListWidth = the song table's own width, gBottomHeight = the height of
    // the log/progress strip along the bottom, gDetailHeight = how much of the
    // right-hand panel the 下载内容 group takes (the alias list is the rest).
    int gListWidth = -1;
    int gBottomHeight = -1;
    int gDetailHeight = -1;
    int gDragSplitter = 0; // 0 = none, 1 = list/detail, 2 = top/bottom, 3 = detail/alias
    int gDragOrigin = 0;
    int gDragStart = 0;

    // Tallest 下载内容 content the window can give the panel, and what the
    // current song actually needs. Both in real pixels; -1 = not measured yet.
    //
    // The panel is a group box that stacks a variable number of checkboxes (5
    // difficulties + however many vocal versions the song has + 2 extras), and
    // a song with six vocal versions needs ~375px. Those rows used to be
    // children of the main window and simply ran off the bottom of the panel
    // and painted on top of the alias panel underneath it.
    //
    // gDetailMaxHeight is the cap layoutChildren() computes from the current
    // split; gDetailWantedHeight is what the rows measured. When the latter is
    // larger the panel has grown as far as it may and the body scrolls instead.
    int gDetailMaxHeight = -1;
    int gDetailWantedHeight = -1;
    int gDetailScroll = 0;
    // The "（没有演唱版本数据）" placeholder, destroyed with the rest on the next
    // selection - it is rebuilt by layoutDetailRows, not cached up front.
    HWND gDetailEmptyNote = nullptr;
    // The 下载内容 group box, kept so its wheel messages can be forwarded to the
    // main window (see detailGroupProc). gDetailBody is the scroll container
    // inside it that actually clips the scrolling rows.
    HWND gDetailGroup = nullptr;
    HWND gDetailBody = nullptr;
    WNDPROC gDetailGroupOldProc = nullptr;
    WNDPROC gDetailBodyOldProc = nullptr;

    DlSettings gDlSettings;
    HWND gSettingsWindow = nullptr;
    bool gTrayAdded = false;
    // Turns true once a run has been observed running, so the "queue finished"
    // edge fires exactly once - on the transition running -> idle.
    bool gSawRunning = false;
    // 2026-09-21: gNeedClearTicks / gPendingBalloon / gPendingMutex 三个声明在这里躺了很久，
    // 全文件零引用（-Wall 查出来的）。前两个是一个没做完的托盘气泡功能，那个 mutex 更是
    // 从来没上过锁 —— 留着它只会让人以为气球字符串是线程安全的。已删。

    // -----------------------------------------------------------------------
    // DPI. chartdl declares DPI awareness (see chartdl.manifest), which means
    // Windows no longer renders the window at 96 DPI and stretches the result -
    // it hands us a real-pixel client area instead, and everything here has to
    // lay itself out in those pixels. Every hard-coded size in the layout goes
    // through dp(), so the window keeps its proportions at any scale.
    // `--dpi <n>` overrides the value (headless checks: it is the only way to
    // see a 150% layout on a 100% machine).
    int gDpi = 96;
    int gDpiOverride = 0;

    int dp(int value)
    {
        return MulDiv(value, gDpi, 96);
    }

    // The system DPI - which is exactly what the manifest's "true" (system aware)
    // promises. A per-monitor process would have to ask the window instead.
    int systemDpi()
    {
        HDC screen = GetDC(nullptr);
        if (screen == nullptr) {
            return 96;
        }
        const int dpi = GetDeviceCaps(screen, LOGPIXELSY);
        ReleaseDC(nullptr, screen);
        return dpi > 0 ? dpi : 96;
    }

    // SetWindowPos with every argument passed through dp().
    void place(HWND child, int x, int y, int w, int h)
    {
        SetWindowPos(child, nullptr, dp(x), dp(y), dp(w), dp(h), SWP_NOZORDER);
    }

    // Asks GDI for a font, but CreateFontW never fails - it substitutes silently
    // when the family is missing. So ask the font we got back what it actually is
    // (GetTextFaceW) and keep looking when it is not the one we asked for.
    HFONT createUiFont(int pointSize)
    {
        static const wchar_t* kFaces[] = {
            L"Microsoft YaHei UI", // Win8+, the "msyh" family (modern default)
            L"Microsoft YaHei",    // Win7 name for the same face
            L"Segoe UI",           // latin-only fallback, still much newer than MS Shell Dlg
            L"Tahoma",
        };
        HDC screen = GetDC(nullptr);
        if (screen == nullptr) {
            return reinterpret_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));
        }
        const int height = -MulDiv(pointSize, gDpi, 72);
        for (const wchar_t* face : kFaces) {
            HFONT font = CreateFontW(height, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, face);
            if (font == nullptr) {
                continue;
            }
            HGDIOBJ previous = SelectObject(screen, font);
            wchar_t actual[LF_FACESIZE] = {};
            GetTextFaceW(screen, LF_FACESIZE, actual);
            SelectObject(screen, previous);
            if (_wcsicmp(actual, face) == 0) {
                ReleaseDC(nullptr, screen);
                return font;
            }
            DeleteObject(font); // substituted: not the family we asked for
        }
        ReleaseDC(nullptr, screen);
        return reinterpret_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));
    }

    // -----------------------------------------------------------------------
    // List columns. The five difficulties get one column each (instead of the old
    // packed "E24 N30 H32 X36 M38" cell) so the header can be clicked to sort by
    // level - which is the whole point of splitting them.
    // -----------------------------------------------------------------------
    constexpr int kColId = 0;
    constexpr int kColTitle = 1;
    constexpr int kColKana = 2;
    constexpr int kColDiffFirst = 3; // EASY .. MASTER, in kDiffNames order
    constexpr int kColVersions = kColDiffFirst + 5;
    constexpr int kColState = kColVersions + 1; // 已下载 / 部分 / 空
    constexpr int kColumnCount = kColState + 1;

    const wchar_t* const kColumnTitles[kColumnCount] = {
        L"ID", L"曲名", L"读音", L"EASY", L"NORMAL", L"HARD", L"EXPERT", L"MASTER", L"演唱版本",
        L"已下载"};
    // Widths in 96-DPI units; dp() scales them on the way into the header. They
    // add up to a bit under the default table width on purpose - the five
    // difficulty columns plus 已下载 otherwise push the last one out of sight.
    const int kColumnWidths[kColumnCount] = {64, 190, 120, 50, 58, 50, 60, 60, 66, 58};

    // Click a header to sort by that column; click it again to flip. Starts on
    // the id, which is the order of the upstream table.
    int gSortColumn = kColId;
    bool gSortAscending = true;

    std::vector<int> gRowSong;   // list row -> gSongs index (after filtering)
    int gDetailSong = -1;        // song the right panel describes
    std::size_t gLogShown = 0;   // log lines already appended to the listbox

    // Output directory in the native Windows form (UTF-16). Keeping it narrow
    // would mean converting it back with fs::path(), which uses the ANSI code
    // page and mangles (or rejects) any non-ASCII character.
    std::wstring gOutDir;

    // Raw text of a control (UTF-16), no conversion at all.
    std::wstring windowTextW(HWND control)
    {
        const int length = GetWindowTextLengthW(control);
        std::wstring buffer(static_cast<std::size_t>(std::max(0, length)) + 1, L'\0');
        GetWindowTextW(control, buffer.data(), length + 1);
        buffer.resize(static_cast<std::size_t>(std::max(0, length)));
        return buffer;
    }

    // Same, as UTF-8: what the user typed, compared against the UTF-8 song data.
    std::string windowText(HWND control)
    {
        return toUtf8(windowTextW(control));
    }

    void setStatus(const std::string& text)
    {
        SetWindowTextW(gStatus, widen(text).c_str());
    }

    void appendLog(const std::string& text)
    {
        if (gLogList == nullptr) {
            return;
        }
        std::wstring wide = widen(text);
        // Drop the leading header when the engine sends one.
        for (wchar_t& ch : wide) {
            if (ch == L'\r' || ch == L'\n') {
                ch = L' ';
            }
        }
        const int index = static_cast<int>(
            SendMessageW(gLogList, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(wide.c_str())));
        SendMessageW(gLogList, LB_SETTOPINDEX, static_cast<WPARAM>(index), 0);
    }

    bool matchesFilter(const Song& song, const std::string& filter)
    {
        if (filter.empty()) {
            return true;
        }
        // Fold the query once and compare folded-to-folded: "hype" has to find
        // "Hype Dive". Kana and kanji have no case, so they pass through
        // unchanged and their compares stay exact.
        const std::string needle = foldCase(filter);
        if (std::to_string(song.id).find(filter) != std::string::npos) {
            return true;
        }
        if (foldCase(song.title).find(needle) != std::string::npos
            || song.kana.find(filter) != std::string::npos) {
            return true;
        }
        // Community alias: exact match, plus a plain substring match so that
        // "smile" finds スマイル*シンフォニー (its aliases are "smile symphony"
        // and friends). The table is user data - a fragment is a fine thing to
        // type, so no length floor.
        {
            const auto hit = gAliasIndex.find(needle);
            if (hit != gAliasIndex.end()
                && std::find(hit->second.begin(), hit->second.end(), song.id) != hit->second.end()) {
                return true;
            }
            if (aliasContainsPartial(song.id, needle)) {
                return true;
            }
        }
        // Romaji fallback, for a player with no Japanese IME: "gurume" finds
        // 「いますぐ輪廻」. The official reading is all kana, so folding the
        // query to kana is enough - see romaji_search.hpp.
        const std::string kana = romaji::toKana(needle);
        return !kana.empty() && kana != needle && song.kana.find(kana) != std::string::npos;
    }

    // Fills the list from gSongs, keeping the current search filter and the
    // check state of the songs that stay visible.
    // Marks the column the list is sorted by with the header's own sort arrow
    // (HDF_SORTUP/DOWN, needs comctl32 v6 - chartdl.manifest asks for it). No text
    // marker: the arrow is the native affordance and keeps the titles readable.
    //
    // Written straight to the header control: the ListView keeps its own copy of
    // the column text and (under v6) does not push a later LVM_SETCOLUMN through
    // to the header, so going that way leaves the visible header unchanged.
    void updateHeaderSortMarks()
    {
        HWND header = ListView_GetHeader(gList);
        if (header == nullptr) {
            return;
        }
        for (int i = 0; i < kColumnCount; ++i) {
            HDITEMW item{};
            item.mask = HDI_FORMAT;
            if (Header_GetItem(header, i, &item) == FALSE) {
                continue;
            }
            item.fmt &= ~(HDF_SORTUP | HDF_SORTDOWN);
            if (i == gSortColumn) {
                item.fmt |= gSortAscending ? HDF_SORTUP : HDF_SORTDOWN;
            }
            Header_SetItem(header, i, &item);
        }
    }

    // Defined below songIsDone's own body; rebuildList needs it to decide which
    // rows may still be ticked (and it depends on gMvChoice, not just on what is
    // on disk - a song whose charts are all there but whose MV is not must stay
    // tickable when the MV dropdown asks for that version).
    bool songIsDone(int songIndex);

    void rebuildList(const std::string& filter)
    {
        // Remember what was ticked.
        std::map<int, bool> checked;
        const int rows = static_cast<int>(gRowSong.size());
        for (int row = 0; row < rows; ++row) {
            const bool isChecked =
                ListView_GetCheckState(gList, row) != 0;
            checked[gRowSong[static_cast<std::size_t>(row)]] = isChecked;
        }

        gSyncingChecks = true;
        SendMessageW(gList, WM_SETREDRAW, FALSE, 0);
        ListView_DeleteAllItems(gList);
        gRowSong.clear();

        // Which songs to show, in the order the header asks for.
        std::vector<int> order;
        order.reserve(gSongs.size());
        {
            // Second guard on top of loadData's: whatever ended up in gSongs, one
            // id gets exactly one row here.
            std::set<int> listedIds;
            for (std::size_t i = 0; i < gSongs.size(); ++i) {
                const Song& song = gSongs[i];
                if (!matchesFilter(song, filter)) {
                    continue;
                }
                if (!listedIds.insert(song.id).second) {
                    continue;
                }
                order.push_back(static_cast<int>(i));
            }
        }
        const auto& songs = gSongs;
        std::stable_sort(order.begin(), order.end(), [&](int a, int b) {
            const Song& lhs = songs[static_cast<std::size_t>(a)];
            const Song& rhs = songs[static_cast<std::size_t>(b)];
            int cmp = 0;
            switch (gSortColumn) {
                case kColTitle:
                    // Sort by the official reading, not by the title's UTF-8
                    // bytes. A byte order puts kanji in Unicode codepoint order,
                    // which is neither pinyin nor romaji and reads as random; the
                    // reading is all kana, so this becomes a proper 五十音 sort
                    // (hiragana is laid out in that order in Unicode). Titles
                    // with no reading fall back to themselves.
                    cmp = (lhs.kana.empty() ? lhs.title : lhs.kana)
                              .compare(rhs.kana.empty() ? rhs.title : rhs.kana);
                    break;
                case kColKana:
                    cmp = lhs.kana.compare(rhs.kana);
                    break;
                case kColVersions:
                    cmp = static_cast<int>(lhs.vocals.size()) - static_cast<int>(rhs.vocals.size());
                    break;
                case kColId:
                    cmp = lhs.id - rhs.id;
                    break;
                case kColState: {
                    // Fully downloaded songs last (they have nothing left to
                    // fetch), untouched ones first.
                    auto rank = [](const SongFiles& f) { return f.complete ? 2 : (f.any ? 1 : 0); };
                    cmp = rank(gFiles[static_cast<std::size_t>(a)]) - rank(gFiles[static_cast<std::size_t>(b)]);
                    break;
                }
                default: {
                    // The five difficulty columns; a missing level (-1 / 0) sorts
                    // to the bottom either way, which keeps the songs that have
                    // this difficulty on top.
                    const int d = std::clamp(gSortColumn - kColDiffFirst, 0, 4);
                    const int lv = lhs.levels[static_cast<std::size_t>(d)];
                    const int rv = rhs.levels[static_cast<std::size_t>(d)];
                    const bool lvSet = lv > 0;
                    const bool rvSet = rv > 0;
                    if (lvSet != rvSet) {
                        cmp = lvSet ? -1 : 1;
                    } else {
                        cmp = lv - rv;
                    }
                    break;
                }
            }
            if (cmp == 0) {
                cmp = lhs.id - rhs.id; // stable tiebreak: the upstream order
            }
            return gSortAscending ? cmp < 0 : cmp > 0;
        });

        for (const int index : order) {
            const Song& song = gSongs[static_cast<std::size_t>(index)];
            wchar_t id[16];
            std::swprintf(id, 16, L"%04d", song.id);
            LVITEMW item{};
            item.mask = LVIF_TEXT;
            item.iItem = static_cast<int>(gRowSong.size());
            item.pszText = id;
            const int row = static_cast<int>(SendMessageW(gList, LVM_INSERTITEMW, 0,
                reinterpret_cast<LPARAM>(&item)));
            auto setColumn = [&](int column, const std::wstring& text) {
                ListView_SetItemText(gList, row, column, const_cast<wchar_t*>(text.c_str()));
            };
            setColumn(kColTitle, widen(song.title));
            setColumn(kColKana, widen(song.kana));
            for (int d = 0; d < 5; ++d) {
                const int level = song.levels[static_cast<std::size_t>(d)];
                setColumn(kColDiffFirst + d, widen(level > 0 ? std::to_string(level) : std::string("-")));
            }
            setColumn(kColVersions, widen(std::to_string(song.vocals.size()) + " 版本"));
            const SongFiles& files = gFiles[static_cast<std::size_t>(index)];
            // The state column follows songIsDone(), not files.complete: with
            // the MV dropdown set to a version that is not on disk yet, the song
            // is *not* done even though every chart/jacket/sidecar is there -
            // it used to read 已下载 here while the tick was refused, which is
            // exactly the "already complete, can't fetch the MV" report.
            if (songIsDone(index)) {
                setColumn(kColState, L"已下载");
            } else if (files.complete) {
                setColumn(kColState, L"缺 MV");
            } else if (files.any) {
                setColumn(kColState, L"部分");
            }
            // A song with nothing left to fetch cannot be queued again: its tick
            // is forced off here and reverted in LVN_ITEMCHANGED.
            const auto state = checked.find(index);
            const bool wantChecked = !songIsDone(index) && state != checked.end() && state->second;
            ListView_SetCheckState(gList, row, wantChecked ? TRUE : FALSE);
            gRowSong.push_back(index);
        }
        SendMessageW(gList, WM_SETREDRAW, TRUE, 0);
        gSyncingChecks = false;
        InvalidateRect(gList, nullptr, TRUE);
        // The header is a child window of the list and does not come back on its
        // own after WM_SETREDRAW - without this the sort marker stays invisible
        // until something else happens to repaint it.
        if (HWND header = ListView_GetHeader(gList)) {
            RedrawWindow(header, nullptr, nullptr,
                RDW_INVALIDATE | RDW_UPDATENOW | RDW_ALLCHILDREN | RDW_FRAME);
        }
    }

    void updateDetailPanel(int songIndex);
    void layoutDetailRows(int songIndex, int scrollPx);
    bool detailScrollable();
    int detailBodySpace();
    int detailFooterHeight();
    int detailMaxScroll();
    bool scrollDetail(int delta);
    void updateDeleteButton();
    void deleteSelectedSongFiles();

    // -----------------------------------------------------------------------
    // Local (already downloaded) state
    // -----------------------------------------------------------------------
    void refreshDownloadedState()
    {
        gFiles = scanDownloaded(gSongs, fs::path(gOutDir));
        std::size_t complete = 0;
        std::size_t partial = 0;
        for (const SongFiles& files : gFiles) {
            complete += files.complete ? 1 : 0;
            partial += (!files.complete && files.any) ? 1 : 0;
        }
        // Assertion hook for headless runs: "N complete, M partial" is what the
        // 已下载 column and the per-entry disabling are driven by.
        note("[scan] " + std::to_string(complete) + " complete, " + std::to_string(partial)
            + " partial, " + std::to_string(gFiles.size()) + " songs; dir="
            + pathText(fs::path(gOutDir)));
        // Whether the selected song can be deleted changed with the scan (a run
        // that just finished makes its 删除 button live).
        updateDeleteButton();
    }

    bool songIsDone(int songIndex)
    {
        if (songIndex < 0 || songIndex >= static_cast<int>(gFiles.size())) {
            return false;
        }
        const std::size_t i = static_cast<std::size_t>(songIndex);
        const SongFiles& f = gFiles[i];
        if (!f.complete) {
            return false;
        }
        // 「已下载完整」原来只看谱面+曲绘+sidecar，勾了 MV 也照拦 —— 见
        // 2026-11-15 的 bug 报告。现在把当前 MV 选择也算进来：选了哪个版本却
        // 没下，就不算完成（否则补不下 MV）。
        if (i < gSongs.size()) {
            const Song& song = gSongs[i];
            if ((gMvChoice & 1) != 0 && song.mvOriginal && !f.mvOriginal) {
                return false;
            }
            if ((gMvChoice & 2) != 0 && song.mvSekai && !f.mvSekai) {
                return false;
            }
        }
        return true;
    }

    // The 删除 button is only meaningful for a selected song that actually has
    // something on disk; it is greyed out otherwise (before the first selection
    // included, where there is nothing to delete at all).
    void updateDeleteButton()
    {
        const bool haveFiles = gDetailSong >= 0
            && gDetailSong < static_cast<int>(gFiles.size())
            && gFiles[static_cast<std::size_t>(gDetailSong)].any;
        EnableWindow(gDeleteButton, haveFiles ? TRUE : FALSE);
    }

    // Puts the selection back on a song after a rebuildList(), which drops it
    // (the list is deleted and refilled from scratch). Without this the panel
    // and the list disagree: the rows stay on screen, the list shows no
    // selection at all.
    void selectSongRow(int songIndex)
    {
        for (int row = 0; row < static_cast<int>(gRowSong.size()); ++row) {
            if (gRowSong[static_cast<std::size_t>(row)] == songIndex) {
                ListView_SetItemState(gList, row, LVIS_SELECTED | LVIS_FOCUSED,
                    LVIS_SELECTED | LVIS_FOCUSED);
                ListView_EnsureVisible(gList, row, FALSE);
                return;
            }
        }
    }

    // Deletes everything the downloader wrote for the selected song: the five
    // charts, one mp3 per vocal version, the jacket and the sidecar. The names
    // come from the very helpers queueSong() builds its job paths with, so this
    // cannot miss a file a download put there, and cannot take a file that
    // belongs to another song (each name starts with the 4-digit id).
    //
    // Two vocal versions can share an asset - the second pass over the same
    // path finds nothing and is skipped.
    void deleteSelectedSongFiles()
    {
        if (gDetailSong < 0 || gDetailSong >= static_cast<int>(gSongs.size())) {
            return;
        }
        const Song& song = gSongs[static_cast<std::size_t>(gDetailSong)];
        const fs::path dir(gOutDir);
        std::vector<fs::path> targets;
        targets.reserve(9 + song.vocals.size());
        for (int d = 0; d < 5; ++d) {
            targets.push_back(chartPath(dir, song.id, kDiffNames[d]));
        }
        for (const VocalVersion& version : song.vocals) {
            targets.push_back(audioPath(dir, version, song.id));
        }
        targets.push_back(jacketPath(dir, song));
        targets.push_back(sidecarPath(dir, song.id));
        // 2D MV (mv/<id4>[_sekai].mp4 or .usm) is part of this song too.
        // Left behind, a stale MV made the next download of the same song claim
        // the MV was already there, so a delete has to take it as well - both
        // containers, because the mirror switched .usm -> .mp4.
        targets.push_back(mvPath(dir, song, false, ".mp4"));
        targets.push_back(mvPath(dir, song, false, ".usm"));
        targets.push_back(mvPath(dir, song, true, ".mp4"));
        targets.push_back(mvPath(dir, song, true, ".usm"));

        std::size_t removed = 0;
        long long freed = 0;
        std::vector<std::string> failures;
        for (const fs::path& path : targets) {
            std::error_code ec;
            if (!fs::is_regular_file(path, ec)) {
                continue;
            }
            std::error_code sizeEc;
            const std::uintmax_t size = fs::file_size(path, sizeEc);
            std::error_code removeEc;
            if (!fs::remove(path, removeEc)) {
                failures.push_back(path.filename().string() + "  " + removeEc.message());
                continue;
            }
            ++removed;
            freed += sizeEc ? 0 : static_cast<long long>(size);
        }
        // A leftover ".part" from a run that was killed is invisible to the scan
        // - the song already reads as "not downloaded" without it - but it is
        // still this song's litter, so it goes too. A live job holds its .part
        // open, and the remove() simply fails there rather than pulling a file
        // out from under the worker.
        std::size_t partial = 0;
        for (const fs::path& path : targets) {
            const fs::path part(path.native() + L".part");
            std::error_code ec;
            if (fs::is_regular_file(part, ec) && fs::remove(part, ec)) {
                ++partial;
            }
        }

        // Log + status line are the assertion hooks of the headless check
        // (--delete-selected): both have to say the same number.
        logLine("[delete] " + song.title + " (" + id4(song.id) + "): "
            + std::to_string(removed) + " file(s) removed, " + std::to_string(partial)
            + " partial, " + std::to_string(failures.size()) + " failed, " + humanBytes(freed));
        for (const std::string& failure : failures) {
            logLine("[delete]   failed: " + failure);
        }
        std::string summary = "已删除 " + std::to_string(removed) + " 个文件（"
            + humanBytes(freed) + "）";
        if (!failures.empty()) {
            summary += "，失败 " + std::to_string(failures.size()) + " 个（可能被占用）";
        }
        setStatus(summary);

        // Everything that shows "what is on disk" has to be recomputed: the
        // 已下载 column, the per-row tick forcing, the detail panel's own rows.
        refreshDownloadedState();
        rebuildList(windowText(gSearch));
        selectSongRow(gDetailSong);
        updateDetailPanel(gDetailSong);
        updateDeleteButton();
    }

    void clearAllTicks()
    {
        gSyncingChecks = true;
        const int rows = ListView_GetItemCount(gList);
        for (int row = 0; row < rows; ++row) {
            ListView_SetCheckState(gList, row, FALSE);
        }
        gSyncingChecks = false;
    }

    // -----------------------------------------------------------------------
    // Splitter geometry.
    // Three panes: the song table on the left, the download-content panel on
    // the right, the log/progress strip at the bottom. The gaps between them
    // are the parent window's own client area, so a drag on one arrives here
    // (a control would swallow it).
    // -----------------------------------------------------------------------
    // Flips the alias index into the "song id -> aliases" lookup the panel
    // reads from. The index itself is "alias -> ids" because that is what the
    // search wants; this is the one place it gets turned around. Called after
    // every loadData().
    void rebuildAliasRows()
    {
        gAliasBySong.clear();
        for (const auto& entry : gAliasIndex) {
            for (const int id : entry.second) {
                gAliasBySong[id].push_back(entry.first);
            }
        }
    }

    // Points the alias list at one song - the one selected in the main list.
    // 0 or a song without aliases empties it, which is what an unselected main
    // list shows.
    void showAliasesFor(int songId)
    {
        gAliasRows.clear();
        if (songId > 0) {
            const auto it = gAliasBySong.find(songId);
            if (it != gAliasBySong.end()) {
                gAliasRows = it->second;
            }
        }
        if (gAliasList != nullptr) {
            ListView_SetItemCountEx(gAliasList, static_cast<int>(gAliasRows.size()),
                LVSICF_NOSCROLL | LVSICF_NOINVALIDATEALL);
            InvalidateRect(gAliasList, nullptr, TRUE);
        }
    }

    int splitterThickness()
    {
        return dp(8);
    }

    // Where the two bars sit for a given client size. Kept next to the pixel
    // layout so a change to one cannot silently desync the other.
    //
    // The bars are not painted: the gaps stay plain background and the only
    // affordance is the standard resize cursor (WM_SETCURSOR). Drawn grips
    // looked like yet another control in a dialog that is mostly controls.
    void splitterRects(HWND hwnd, RECT& vertical, RECT& horizontal, RECT& detailAlias)
    {
        RECT client{};
        GetClientRect(hwnd, &client);
        const int margin = dp(10);
        const int band = splitterThickness();
        const int topY = dp(68);
        const int topHeight = client.bottom - topY - band - gBottomHeight - margin;
        vertical = {margin + gListWidth, topY, margin + gListWidth + band,
            std::max(topY, topY + topHeight)};
        const int barY = topY + std::max(0, topHeight);
        horizontal = {margin, barY, client.right - margin, barY + band};
        // The bar between 下载内容 and 别名 lives inside the right panel only,
        // so it runs from the panel's left edge to its right edge.
        const int panelX = margin + gListWidth + band;
        const int panelW = std::max(dp(120),
            static_cast<int>(client.right - panelX - margin));
        const int aliasBarY = topY + std::max(0, gDetailHeight);
        detailAlias = {panelX, aliasBarY, panelX + panelW, aliasBarY + band};
    }

    // 0 = nowhere, 1 = list/detail (vertical bar), 2 = top/bottom (horizontal),
    // 3 = 下载内容/别名 (horizontal bar inside the right panel).
    int hitSplitter(HWND hwnd, int x, int y)
    {
        if (gListWidth < 0 || gBottomHeight < 0 || gDetailHeight < 0) {
            return 0; // not laid out yet
        }
        RECT vertical{};
        RECT horizontal{};
        RECT detailAlias{};
        splitterRects(hwnd, vertical, horizontal, detailAlias);
        const auto inside = [&](const RECT& r) {
            return x >= r.left && x < r.right && y >= r.top && y < r.bottom;
        };
        if (inside(vertical)) {
            return 1;
        }
        if (inside(horizontal)) {
            return 2;
        }
        return inside(detailAlias) ? 3 : 0;
    }

    void layoutChildren(HWND hwnd, int width, int height)
    {
        // Minimizing sends WM_SIZE(SIZE_MINIMIZED) with a collapsed client, and
        // the two dragged widths below are clamped against the *current* client
        // size and written back into the same globals. So that one 0x0 pass
        // pins them to their floors - a 200px song list and a 90px log strip -
        // and they stay there when the window comes back: minimize, restore,
        // and the two columns have "resized themselves". A real resize cannot
        // do this (WM_GETMINMAXINFO keeps the window at 860x560 or more), so a
        // collapsed client - or an iconic window, which is the same state by a
        // more reliable test - means "don't touch the layout".
        if (IsIconic(hwnd) || width <= 0 || height <= 0) {
            return;
        }
        // The numbers below are 96-DPI units; dp() turns them into real
        // pixels, and the widths that mix in the client size use SetWindowPos
        // directly (that size is not a design unit).
        const int margin = dp(10);
        const int band = splitterThickness();
        const int topY = dp(68);
        const int minList = dp(200);
        const int minPanel = dp(220);

        if (gListWidth < 0) {
            gListWidth = width - margin * 3 - dp(330);
        }
        gListWidth = std::clamp(gListWidth, minList,
            std::max(minList, width - margin * 2 - band - minPanel));
        if (gBottomHeight < 0) {
            gBottomHeight = dp(188);
        }
        gBottomHeight = std::clamp(gBottomHeight, dp(90),
            std::max(dp(90), height - topY - band - dp(140)));

        const int topHeight = std::max(dp(80), height - topY - band - gBottomHeight - margin);
        const int listX = margin;
        const int panelX = listX + gListWidth + band;
        const int panelW = std::max(dp(120), width - panelX - margin);

        // The right panel is split in two: 下载内容 on top, 别名 below, with the
        // same draggable bar the other two seams use. -1 on the first layout
        // means "give the detail panel 55%"; after that the user's drag wins.
        //
        // 别名 is the flexible side: it is a flat list of aliases that scrolls
        // on its own, so shrinking it costs nothing. 下载内容 is not - its rows
        // are real controls stacked top-down, and a song with six vocal
        // versions needs ~375px while the tallest (13 versions) needs ~545px.
        // The panel therefore grows to fit its content down to aliasFloor,
        // which is the *single* floor the cap and the clamp below both use.
        // (Two different floors meant the tighter clamp won and cut the cap
        // short, so the panel could never reach it.)
        //
        // The floor is deliberately small: the download content is the point of
        // this window, so the alias list yields to it. 72px still fits the
        // group box's title, its list border and two rows, and the list scrolls
        // for the rest - which is enough for it to stay usable while the panel
        // above fits a six-version song (the common worst case) without
        // scrolling. A taller floor would push that case into the scroll path.
        const int aliasFloor = dp(72);
        const int detailMin = dp(120);
        const int detailCap = std::max(detailMin, topHeight - band - aliasFloor);
        // What the current song needs, measured by updateDetailPanel(); -1
        // before the first selection, which is the same as "no opinion".
        const int detailNeed = gDetailWantedHeight;
        if (gDetailHeight < 0) {
            gDetailHeight = std::max(detailMin, topHeight * 55 / 100);
        }
        if (detailNeed > 0) {
            // Never grow past what leaves 别名 its floor.
            gDetailHeight = std::max(gDetailHeight, std::min(detailNeed, detailCap));
        }
        gDetailHeight = std::clamp(gDetailHeight, detailMin, detailCap);
        // Publish the cap so updateDetailPanel() knows whether the rows fit or
        // have to scroll, and can skip re-laying out entirely when they do.
        // gDetailHeight is the *group box* height; its usable client area is a
        // border thinner, and the rows are measured in that space.
        gDetailMaxHeight = detailCap;
        const int aliasY = topY + gDetailHeight + band;
        const int aliasH = std::max(dp(40), topHeight - gDetailHeight - band);

        SetWindowPos(GetDlgItem(hwnd, kIdDetailGroup), nullptr, panelX, topY, panelW,
            gDetailHeight, SWP_NOZORDER);
        SetWindowPos(GetDlgItem(hwnd, kIdAliasGroup), nullptr, panelX, aliasY, panelW, aliasH,
            SWP_NOZORDER);
        SetWindowPos(gAliasList, nullptr, panelX + dp(10), aliasY + dp(22),
            std::max(dp(40), panelW - dp(20)), std::max(dp(20), aliasH - dp(32)), SWP_NOZORDER);
        // The single column has to be widened by hand: a ListView never grows
        // its own columns when the control is resized.
        ListView_SetColumnWidth(gAliasList, 0, std::max(dp(60), panelW - dp(36)));
        SetWindowPos(gList, nullptr, listX, topY, gListWidth, topHeight, SWP_NOZORDER);

        place(gOutDirLabel, margin, 15, 62, 20);
        SetWindowPos(gOutDirEdit, nullptr, dp(76), dp(12), width - dp(76) - dp(228), dp(24),
            SWP_NOZORDER);
        SetWindowPos(GetDlgItem(hwnd, kIdBrowse), nullptr, width - dp(216), dp(12), dp(90), dp(24),
            SWP_NOZORDER);
        SetWindowPos(GetDlgItem(hwnd, kIdOpenDir), nullptr, width - dp(120), dp(12), dp(110), dp(24),
            SWP_NOZORDER);
        place(gSearchLabel, margin, 45, 62, 20);
        place(gSearch, 76, 42, 240, 24);
        place(gQueueButton, 330, 42, 150, 24);
        place(GetDlgItem(hwnd, kIdCheckAll), 488, 42, 120, 24);
        place(gCancelButton, 616, 42, 80, 24);
        place(gDeleteButton, 704, 42, 80, 24);
        // The settings button rides on the right end of the second row, so the
        // search/queue group stays put while the window grows. 删除 is the last
        // fixed button of that group, which is what sets the window's minimum
        // width (see WM_GETMINMAXINFO): it ends at dp(784) and 设置… needs its
        // dp(110) from dp(792) on.
        SetWindowPos(gSettingsButton, nullptr, width - dp(120), dp(42), dp(110), dp(24), SWP_NOZORDER);
        SetWindowPos(gMvCombo, nullptr, width - dp(120) - dp(150), dp(42), dp(140), dp(200), SWP_NOZORDER);

        const int progressY = topY + topHeight + band + dp(4);
        SetWindowPos(gProgress, nullptr, margin, progressY, width - margin * 2, dp(20), SWP_NOZORDER);
        SetWindowPos(gStatus, nullptr, margin, progressY + dp(24), width - margin * 2, dp(18),
            SWP_NOZORDER);
        SetWindowPos(gLogList, nullptr, margin, progressY + dp(46), width - margin * 2,
            std::max(dp(24), height - progressY - dp(56)), SWP_NOZORDER);

        // The rows live inside the group box, so they are positioned in its
        // client space - by layoutDetailRows, not here. Re-running it is what
        // makes a splitter drag re-fit them (and re-clamp the scroll offset,
        // since a taller panel may no longer need to scroll at all).
        //
        // Unconditionally, including before anything is selected: the empty
        // state ("（在左边选一首歌）" plus the two pinned rows) is laid out here
        // too, and that is the *only* pass it ever gets - nothing calls
        // updateDetailPanel() at startup, so a guard on "a song is selected"
        // left the panel blank instead of showing the prompt.
        gDetailScroll = std::min(gDetailScroll, detailMaxScroll());
        layoutDetailRows(gDetailSong, gDetailScroll);
    }

    // -----------------------------------------------------------------------
    // Tray icon + balloon
    // -----------------------------------------------------------------------
    HICON appIcon()
    {
        const HINSTANCE instance = GetModuleHandleW(nullptr);
        HICON icon = reinterpret_cast<HICON>(
            LoadImageW(instance, MAKEINTRESOURCEW(1), IMAGE_ICON, 0, 0,
                LR_DEFAULTSIZE | LR_SHARED));
        if (icon == nullptr) {
            icon = LoadIconW(nullptr, IDI_APPLICATION);
        }
        return icon;
    }

    void addTrayIcon(HWND hwnd)
    {
        if (gTrayAdded) {
            return;
        }
        NOTIFYICONDATAW data{};
        data.cbSize = sizeof(data);
        data.hWnd = hwnd;
        data.uID = kIdTrayIcon;
        data.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
        data.uCallbackMessage = kTrayCallback;
        data.hIcon = appIcon();
        wcsncpy_s(data.szTip, L"CppSekai 谱面下载器", _TRUNCATE);
        gTrayAdded = Shell_NotifyIconW(NIM_ADD, &data) != FALSE;
    }

    void removeTrayIcon(HWND hwnd)
    {
        if (!gTrayAdded) {
            return;
        }
        NOTIFYICONDATAW data{};
        data.cbSize = sizeof(data);
        data.hWnd = hwnd;
        data.uID = kIdTrayIcon;
        Shell_NotifyIconW(NIM_DELETE, &data);
        gTrayAdded = false;
    }

    void showBalloon(HWND hwnd, const wchar_t* title, const std::wstring& text)
    {
        addTrayIcon(hwnd); // a balloon has nowhere to come from without an icon
        NOTIFYICONDATAW data{};
        data.cbSize = sizeof(data);
        data.hWnd = hwnd;
        data.uID = kIdTrayIcon;
        data.uFlags = NIF_INFO;
        data.dwInfoFlags = NIIF_INFO;
        wcsncpy_s(data.szInfoTitle, title, _TRUNCATE);
        wcsncpy_s(data.szInfo, text.c_str(), _TRUNCATE);
        Shell_NotifyIconW(NIM_MODIFY, &data);
    }

    void showMainWindow(HWND hwnd)
    {
        ShowWindow(hwnd, SW_SHOW);
        ShowWindow(hwnd, SW_RESTORE);
        SetForegroundWindow(hwnd);
    }

    // -----------------------------------------------------------------------
    // Settings window (a real top-level child window, made modal by disabling
    // the parent - the common controls have no dialog template lying around).
    // -----------------------------------------------------------------------
    HWND gSetCloseExit = nullptr;
    HWND gSetCloseTray = nullptr;
    HWND gSetNotify = nullptr;
    HWND gSetMinTray = nullptr;
    HWND gSetAllVocals = nullptr;
    HWND gSetThreads = nullptr;
    HFONT gSetFont = nullptr;

    LRESULT CALLBACK settingsProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
    {
        switch (message) {
            case WM_CREATE: {
                auto create = [&](const wchar_t* cls, const wchar_t* text, DWORD style, int id,
                                  int x, int y, int w, int h) {
                    HWND control = CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | style, x, y, w,
                        h, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), nullptr, nullptr);
                    SendMessageW(control, WM_SETFONT,
                        reinterpret_cast<WPARAM>(gSetFont != nullptr ? gSetFont : gFont), TRUE);
                    return control;
                };
                const int left = dp(20);
                const int width = dp(400);
                // Explicit bands, because a chain of += is what put the second
                // group box on top of the first one.
                const int group1Y = dp(16);
                const int group1H = dp(92);
                const int group2Y = group1Y + group1H + dp(12);
                const int group2H = dp(126);
                // The credits band. Everything this program downloads comes off
                // third-party mirrors, so say who they are instead of leaving
                // the source buried in CHARTS.md only.
                const int group3Y = group2Y + group2H + dp(12);
                const int group3H = dp(118);
                const int buttonY = group3Y + group3H + dp(16);
                create(L"BUTTON", L"关闭窗口时", BS_GROUPBOX, -1, left, group1Y, width, group1H);
                gSetCloseExit = create(L"BUTTON", L"退出程序", BS_AUTORADIOBUTTON | WS_GROUP,
                    kIdSetCloseExit, left + dp(14), group1Y + dp(22), width - dp(28), dp(22));
                gSetCloseTray = create(L"BUTTON", L"隐藏到托盘", BS_AUTORADIOBUTTON,
                    kIdSetCloseTray, left + dp(14), group1Y + dp(46), width - dp(28), dp(22));
                create(L"BUTTON", L"下载与提醒", BS_GROUPBOX, -1, left, group2Y, width, group2H);
                gSetNotify = create(L"BUTTON", L"下载完成后弹出气泡提醒", BS_AUTOCHECKBOX, kIdSetNotify,
                    left + dp(14), group2Y + dp(22), width - dp(28), dp(22));
                gSetMinTray = create(L"BUTTON", L"最小化时收进托盘", BS_AUTOCHECKBOX, kIdSetMinTray,
                    left + dp(14), group2Y + dp(46), width - dp(28), dp(22));
                gSetAllVocals = create(L"BUTTON", L"批量下载全部演唱版本（速度较慢）",
                    BS_AUTOCHECKBOX, kIdSetAllVocals, left + dp(14), group2Y + dp(70),
                    width - dp(28), dp(22));
                create(L"STATIC", L"并发连接数", SS_LEFT, -1, left + dp(14),
                    group2Y + dp(98), dp(90), dp(20));
                gSetThreads = create(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL, kIdSetThreads,
                    left + dp(108), group2Y + dp(94), dp(90), dp(200));
                ComboBox_AddString(gSetThreads, L"4");
                ComboBox_AddString(gSetThreads, L"8");
                ComboBox_AddString(gSetThreads, L"12");
                ComboBox_AddString(gSetThreads, L"16");

                // ---- 数据来源与致谢 -------------------------------------------
                // chartdl 本身不运营任何资源，谱面/BGM/曲绘和 2D MV 全部来自
                // 下面这几个第三方镜像。名字和地址写全，方便自己去核对/找源。
                const int creditRowH = dp(21);
                auto credit = [&](int row, const wchar_t* text) {
                    return create(L"STATIC", text, SS_LEFT, -1, left + dp(14),
                        group3Y + dp(24) + row * creditRowH, width - dp(28), dp(20));
                };
                create(L"BUTTON", L"数据来源与致谢", BS_GROUPBOX, -1, left, group3Y, width, group3H);
                credit(0, L"谱面 / BGM / 曲绘：unipjsk（assets.unipjsk.com）");
                credit(1, L"国服独占曲目：sekai.best（storage.sekai.best）");
                credit(2, L"2D MV（.mp4 / .usm）：exmeaning（storage.exmeaning.com）");
                credit(3, L"感谢以上镜像站，以及 sekai-world 的 master 镜像。");

                create(L"BUTTON", L"确定", BS_DEFPUSHBUTTON, kIdSetOk, dp(20), buttonY, dp(120), dp(30));
                create(L"BUTTON", L"取消", BS_PUSHBUTTON, kIdSetCancel, dp(152), buttonY, dp(120), dp(30));
                // Size the *window* so the client area matches the layout above:
                // the caller only guessed a size, and with a caption in the way
                // the bottom buttons would be off-screen.
                RECT want{0, 0, dp(460), buttonY + dp(30) + dp(16)};
                const DWORD style = static_cast<DWORD>(GetWindowLongPtrW(hwnd, GWL_STYLE));
                AdjustWindowRectEx(&want, style, FALSE,
                    static_cast<DWORD>(GetWindowLongPtrW(hwnd, GWL_EXSTYLE)));
                SetWindowPos(hwnd, nullptr, 0, 0, want.right - want.left, want.bottom - want.top,
                    SWP_NOMOVE | SWP_NOZORDER);

                SendMessageW(gSetCloseExit, BM_SETCHECK,
                    gDlSettings.closeAction == 0 ? BST_CHECKED : BST_UNCHECKED, 0);
                SendMessageW(gSetCloseTray, BM_SETCHECK,
                    gDlSettings.closeAction == 1 ? BST_CHECKED : BST_UNCHECKED, 0);
                SendMessageW(gSetNotify, BM_SETCHECK, gDlSettings.notifyOnDone ? BST_CHECKED : BST_UNCHECKED, 0);
                SendMessageW(gSetMinTray, BM_SETCHECK, gDlSettings.minimizeToTray ? BST_CHECKED : BST_UNCHECKED, 0);
                SendMessageW(gSetAllVocals, BM_SETCHECK, gDlSettings.allVocals ? BST_CHECKED : BST_UNCHECKED, 0);
                {
                    static const int kThreadOptions[4] = {4, 8, 12, 16};
                    int pick = 1;
                    for (int i = 0; i < 4; ++i) {
                        if (gDlSettings.threads >= kThreadOptions[i]) {
                            pick = i;
                        }
                    }
                    ComboBox_SetCurSel(gSetThreads, pick);
                }
                return 0;
            }
            case WM_COMMAND: {
                const int id = LOWORD(wParam);
                if (id == kIdSetOk) {
                    gDlSettings.closeAction =
                        SendMessageW(gSetCloseTray, BM_GETCHECK, 0, 0) == BST_CHECKED ? 1 : 0;
                    gDlSettings.notifyOnDone =
                        SendMessageW(gSetNotify, BM_GETCHECK, 0, 0) == BST_CHECKED;
                    gDlSettings.minimizeToTray =
                        SendMessageW(gSetMinTray, BM_GETCHECK, 0, 0) == BST_CHECKED;
                    gDlSettings.allVocals =
                        SendMessageW(gSetAllVocals, BM_GETCHECK, 0, 0) == BST_CHECKED;
                    {
                        static const int kThreadOptions[4] = {4, 8, 12, 16};
                        const int pick = std::clamp(ComboBox_GetCurSel(gSetThreads), 0, 3);
                        gDlSettings.threads = kThreadOptions[pick];
                        gDownloadThreads.store(gDlSettings.threads);
                    }
                    gDlSettings.outDir = pathText(fs::path(gOutDir));
                    saveDlSettings(gDlSettings);
                    logLine("[cfg] close=" + std::string(gDlSettings.closeAction == 1 ? "tray" : "exit")
                        + " notify=" + (gDlSettings.notifyOnDone ? "on" : "off")
                        + " minTray=" + (gDlSettings.minimizeToTray ? "on" : "off")
                        + " allVocals=" + (gDlSettings.allVocals ? "on" : "off")
                        + " threads=" + std::to_string(gDlSettings.threads));
                    DestroyWindow(hwnd);
                    return 0;
                }
                if (id == kIdSetCancel || id == IDCANCEL) {
                    DestroyWindow(hwnd);
                    return 0;
                }
                return 0;
            }
            case WM_CLOSE:
                DestroyWindow(hwnd);
                return 0;
            case WM_DESTROY:
                // The settings window is a *top-level* window that merely has an
                // owner (the main window, passed to CreateWindowExW), and
                // GetParent() returns NULL for those - it only reports a parent
                // for child windows, and for WS_POPUP owners. That is why
                // closing this dialog used to leave the main window disabled for
                // good: the re-enable below never ran, and every later click on
                // the app only produced the system beep. GetWindow(GW_OWNER) is
                // the call that finds it.
                // (Measured 2026-09-19 with exactly this style + owner:
                //  GetParent -> 0x0, GetWindow(GW_OWNER) -> the main window.)
                if (HWND owner = GetWindow(hwnd, GW_OWNER)) {
                    EnableWindow(owner, TRUE);
                    SetForegroundWindow(owner);
                }
                gSettingsWindow = nullptr;
                gSetCloseExit = gSetCloseTray = gSetNotify = gSetMinTray = nullptr;
                return 0;
            default:
                break;
        }
        return DefWindowProcW(hwnd, message, wParam, lParam);
    }

    void openSettingsWindow(HWND parent)
    {
        if (gSettingsWindow != nullptr) {
            showMainWindow(gSettingsWindow);
            return;
        }
        gSetFont = gFont;
        RECT parentRect{};
        GetWindowRect(parent, &parentRect);
        const int width = dp(380);
        // Only a first guess - WM_CREATE re-sizes the window so its *client*
        // area matches the layout (see settingsProc).
        const int height = dp(16) + dp(92) + dp(12) + dp(76) + dp(20) + dp(30) + dp(20);
        gSettingsWindow = CreateWindowExW(WS_EX_DLGMODALFRAME, L"CppSekaiChartDlSettings",
            L"下载器设置", WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
            parentRect.left + dp(80), parentRect.top + dp(80), width, height, parent, nullptr,
            GetModuleHandleW(nullptr), nullptr);
        if (gSettingsWindow == nullptr) {
            return;
        }
        EnableWindow(parent, FALSE);
        ShowWindow(gSettingsWindow, SW_SHOW);
        SetForegroundWindow(gSettingsWindow);
    }

    void updateDetailPanel(int songIndex);
    void layoutDetailRows(int songIndex, int scrollPx);
    bool detailScrollable();
    int detailBodySpace();
    int detailFooterHeight();
    int detailMaxScroll();
    bool scrollDetail(int delta);

    // A group box is a plain static control: it does not handle WM_MOUSEWHEEL,
    // and the rows inside the panel are its children (of this box, or of the
    // body container inside it), so a wheel over the 下载内容 panel lands here
    // rather than on the main window. Forwarding it into the scroll helper is
    // what makes the panel scrollable with the wheel. Installed on both the box
    // and the body because the pointer is usually over a row, whose parent is
    // the body.
    LRESULT CALLBACK detailGroupProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
    {
        if (message == WM_MOUSEWHEEL && detailScrollable()) {
            const int delta = GET_WHEEL_DELTA_WPARAM(wParam);
            if (scrollDetail(delta > 0 ? -dp(48) : dp(48))) {
                // Windows the rows were laid out in - the box owns the pinned
                // footer, the body the scrolling rows.
                InvalidateRect(gDetailGroup, nullptr, FALSE);
                InvalidateRect(gDetailBody, nullptr, FALSE);
            }
            return 0;
        }
        WNDPROC old = hwnd == gDetailBody ? gDetailBodyOldProc : gDetailGroupOldProc;
        return CallWindowProcW(old, hwnd, message, wParam, lParam);
    }

    LRESULT CALLBACK windowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
    {
        switch (message) {
            case WM_CREATE: {
                gDpi = gDpiOverride > 0 ? gDpiOverride : systemDpi();
                // "Microsoft YaHei UI" (msyh) when the system has it, and 10pt
                // instead of the 9pt MS Shell Dlg that DEFAULT_GUI_FONT hands out.
                gFont = createUiFont(10);
                auto create = [&](const wchar_t* cls, const wchar_t* text, DWORD style, int id) {
                    HWND control = CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 10, 10,
                        hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), nullptr, nullptr);
                    SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(gFont), TRUE);
                    return control;
                };

                gOutDirLabel = create(L"STATIC", L"输出目录", SS_LEFT, -1);
                gOutDirEdit = create(L"EDIT", L"", WS_BORDER | ES_AUTOHSCROLL, kIdOutDir);
                create(L"BUTTON", L"浏览…", BS_PUSHBUTTON, kIdBrowse);
                create(L"BUTTON", L"打开目录", BS_PUSHBUTTON, kIdOpenDir);

                gSearchLabel = create(L"STATIC", L"搜索", SS_LEFT, -1);
                gSearch = create(L"EDIT", L"", WS_BORDER | ES_AUTOHSCROLL, kIdSearch);
                gQueueButton = create(L"BUTTON", L"下载勾选的歌曲", BS_PUSHBUTTON | BS_DEFPUSHBUTTON, kIdQueue);
                create(L"BUTTON", L"全选 / 全不选", BS_PUSHBUTTON, kIdCheckAll);
                gCancelButton = create(L"BUTTON", L"取消", BS_PUSHBUTTON, kIdCancel);
                // Deletes the selected song's files. Starts disabled: nothing is
                // selected yet (see updateDeleteButton).
                gDeleteButton = create(L"BUTTON", L"删除文件", BS_PUSHBUTTON, kIdDelete);
                EnableWindow(gDeleteButton, FALSE);
                // 2D MV 的勾选框放工具栏而不是「下载内容」面板：面板里全是
                // 难度/演唱版本/pinned 行，再塞一行会和会滚动的列表重叠。
                // 原曲 MV / セカイ MV 是两套资源（镜像上 original_mv / sekai_mv 两个目录），
                // 很多歌只有其中一套、也有 358 首之外根本没 MV —— 所以这里是个下拉，
                // 只有真的勾了对应版本才入队（queueSong 里按 Song::mvOriginal/mvSekai 判）。
                gMvCombo = create(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL, kIdMv);
                ComboBox_AddString(gMvCombo, L"无MV");
                ComboBox_AddString(gMvCombo, L"原曲MV");
                ComboBox_AddString(gMvCombo, L"2DMV");
                ComboBox_AddString(gMvCombo, L"全部MV");
                ComboBox_SetCurSel(gMvCombo, 0);
                gSettingsButton = create(L"BUTTON", L"设置…", BS_PUSHBUTTON, kIdSettings);

                gList = CreateWindowExW(WS_EX_CLIENTEDGE, WC_LISTVIEWW, L"",
                    WS_CHILD | WS_VISIBLE | LVS_REPORT | LVS_SHOWSELALWAYS,
                    0, 0, 10, 10, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdList)), nullptr, nullptr);
                SendMessageW(gList, WM_SETFONT, reinterpret_cast<WPARAM>(gFont), TRUE);
                ListView_SetExtendedListViewStyle(gList,
                    LVS_EX_FULLROWSELECT | LVS_EX_CHECKBOXES | LVS_EX_DOUBLEBUFFER);
                for (int i = 0; i < kColumnCount; ++i) {
                    LVCOLUMNW column{};
                    column.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM;
                    column.pszText = const_cast<wchar_t*>(kColumnTitles[i]);
                    column.cx = dp(kColumnWidths[i]);
                    column.iSubItem = i;
                    ListView_InsertColumn(gList, i, &column);
                }
                updateHeaderSortMarks();

                // 下载内容 layout: the group box holds the title and the two
                // pinned footer boxes, while all the scrolling rows go into
                // gDetailBody - a plain child window that clips them on every
                // side. A group box alone does not (see layoutDetailRows).
                gDetailGroup = create(L"BUTTON", L"下载内容", BS_GROUPBOX, kIdDetailGroup);
                // Wheel over the panel's rows must reach the scroll helper, and
                // a static does not forward it (see detailGroupProc).
                gDetailGroupOldProc = reinterpret_cast<WNDPROC>(
                    SetWindowLongPtrW(gDetailGroup, GWLP_WNDPROC,
                        reinterpret_cast<LONG_PTR>(detailGroupProc)));
                // 曲绘 / 元数据 are pinned to the panel's bottom edge, so they
                // are children of the group box rather than of the scroll
                // container - a fixed row cannot be scrolled out of view. The
                // song title is pinned the same way and for the same reason:
                // rows scroll *underneath* it, and only the container's top edge
                // clips them, so the title has to live outside that container.
                //
                // Everything below is created *hidden*, and shows up in the
                // first layoutDetailRows() pass. A control created visible sits
                // at its 0,0 / 10x10 creation rect until something moves it -
                // here that is the group box's top-left corner, and those pixels
                // stay painted in the window surface (nothing invalidates that
                // region with an erase), leaving a ghost checkbox under the
                // "下载内容" caption. Only controls that are positioned as they
                // are created (the container itself) may start visible.
                const auto createInBox = [&](const wchar_t* cls, const wchar_t* text, DWORD style,
                                             int id) {
                    HWND control = CreateWindowExW(0, cls, text,
                        WS_CHILD | WS_CLIPSIBLINGS | style, 0, 0, 10, 10, gDetailGroup,
                        reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), nullptr, nullptr);
                    SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(gFont), TRUE);
                    return control;
                };
                gDetailTitle = createInBox(L"STATIC", L"（在左边选一首歌）", SS_LEFT, kIdDetailTitle);
                gDetailBody = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE,
                    0, 0, 10, 10, gDetailGroup,
                    reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdDetailBody)), nullptr, nullptr);
                SendMessageW(gDetailBody, WM_SETFONT, reinterpret_cast<WPARAM>(gFont), TRUE);
                gDetailBodyOldProc = reinterpret_cast<WNDPROC>(
                    SetWindowLongPtrW(gDetailBody, GWLP_WNDPROC,
                        reinterpret_cast<LONG_PTR>(detailGroupProc)));
                const HWND detailBody = gDetailBody;
                const auto createInGroup = [&](const wchar_t* cls, const wchar_t* text, DWORD style,
                                               int id) {
                    HWND control = CreateWindowExW(0, cls, text,
                        WS_CHILD | WS_CLIPSIBLINGS | style, 0, 0, 10, 10, detailBody,
                        reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), nullptr, nullptr);
                    SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(gFont), TRUE);
                    return control;
                };
                for (int d = 0; d < 5; ++d) {
                    gDiffChecks[d] = createInGroup(L"BUTTON", widen(kDiffNames[d]).c_str(),
                        BS_AUTOCHECKBOX, kIdDiffBase + d);
                    SendMessageW(gDiffChecks[d], BM_SETCHECK, BST_CHECKED, 0);
                }
                // 曲绘 / 元数据: pinned rows, so group-box children (see above).
                gJacketCheck = createInBox(L"BUTTON", L"曲绘", BS_AUTOCHECKBOX, kIdJacket);
                gSidecarCheck = createInBox(L"BUTTON", L"元数据 (sidecar json)", BS_AUTOCHECKBOX,
                    kIdSidecar);
                SendMessageW(gJacketCheck, BM_SETCHECK, BST_CHECKED, 0);
                SendMessageW(gSidecarCheck, BM_SETCHECK, BST_CHECKED, 0);

                // Alias panel: mirrors whatever song is selected in the main
                // list on the left - one row per alias, empty when nothing is
                // picked there. Read-only; the group box is created first so it
                // stays behind the list.
                create(L"BUTTON", L"别名", BS_GROUPBOX, kIdAliasGroup);
                gAliasList = CreateWindowExW(WS_EX_CLIENTEDGE, WC_LISTVIEWW, L"",
                    WS_CHILD | WS_VISIBLE | LVS_REPORT | LVS_SINGLESEL | LVS_OWNERDATA
                        | LVS_SHOWSELALWAYS | LVS_NOSORTHEADER | LVS_NOCOLUMNHEADER,
                    0, 0, 10, 10, hwnd,
                    reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdAliasList)), nullptr,
                    nullptr);
                SendMessageW(gAliasList, WM_SETFONT, reinterpret_cast<WPARAM>(gFont), TRUE);
                ListView_SetExtendedListViewStyle(gAliasList,
                    LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
                {
                    LVCOLUMNW column{};
                    column.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM;
                    column.pszText = const_cast<wchar_t*>(L"别名");
                    column.cx = dp(300);
                    column.iSubItem = 0;
                    ListView_InsertColumn(gAliasList, 0, &column);
                }

                gProgress = CreateWindowExW(0, PROGRESS_CLASSW, L"", WS_CHILD | WS_VISIBLE, 0, 0, 10, 10,
                    hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdProgress)), nullptr, nullptr);
                SendMessageW(gProgress, PBM_SETRANGE, 0, MAKELPARAM(0, 1000));
                gStatus = create(L"STATIC", L"就绪", SS_LEFT, kIdStatus);
                gLogList = CreateWindowExW(WS_EX_CLIENTEDGE, L"LISTBOX", L"",
                    WS_CHILD | WS_VISIBLE | WS_VSCROLL | LBS_NOINTEGRALHEIGHT | LBS_DISABLENOSCROLL, 0, 0, 10, 10,
                    hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdLog)), nullptr, nullptr);
                SendMessageW(gLogList, WM_SETFONT, reinterpret_cast<WPARAM>(gFont), TRUE);

                SetWindowTextW(gOutDirEdit, gOutDir.c_str());
                SetTimer(hwnd, 1, 150, nullptr);
                return 0;
            }
            case WM_SIZE: {
                layoutChildren(hwnd, LOWORD(lParam), HIWORD(lParam));
                return 0;
            }
            case WM_GETMINMAXINFO: {
                auto* info = reinterpret_cast<MINMAXINFO*>(lParam);
                // The second button row (搜索 / 下载勾选的歌曲 / 全选 / 取消 / 删除文件)
                // ends at dp(784), and 设置… is anchored dp(120) from the right
                // edge, so the client has to be dp(902) wide for them not to
                // overlap - dp(930) of window, frame included.
                info->ptMinTrackSize = {dp(930), dp(560)};
                return 0;
            }
            case WM_SETCURSOR: {
                if (LOWORD(lParam) == HTCLIENT) {
                    POINT point{};
                    GetCursorPos(&point);
                    ScreenToClient(hwnd, &point);
                    const int which = hitSplitter(hwnd, point.x, point.y);
                    if (which != 0) {
                        SetCursor(LoadCursorW(nullptr, which == 1 ? IDC_SIZEWE : IDC_SIZENS));
                        return TRUE;
                    }
                }
                break;
            }
            case WM_LBUTTONDOWN: {
                const int x = GET_X_LPARAM(lParam);
                const int y = GET_Y_LPARAM(lParam);
                const int which = hitSplitter(hwnd, x, y);
                if (which != 0) {
                    gDragSplitter = which;
                    gDragOrigin = which == 1 ? x : y;
                    gDragStart = which == 1 ? gListWidth
                                            : (which == 2 ? gBottomHeight : gDetailHeight);
                    SetCapture(hwnd);
                    return 0;
                }
                break;
            }
            case WM_MOUSEMOVE:
                if (gDragSplitter != 0) {
                    RECT client{};
                    GetClientRect(hwnd, &client);
                    const int deltaY = GET_Y_LPARAM(lParam) - gDragOrigin;
                    if (gDragSplitter == 1) {
                        gListWidth = gDragStart + GET_X_LPARAM(lParam) - gDragOrigin;
                    } else if (gDragSplitter == 2) {
                        // Dragging the bar down makes the bottom strip shorter.
                        gBottomHeight = gDragStart - deltaY;
                    } else {
                        // 下载内容 / 别名: dragging down grows the panel above it.
                        gDetailHeight = gDragStart + deltaY;
                    }
                    layoutChildren(hwnd, client.right, client.bottom);
                    return 0;
                }
                break;
            case WM_LBUTTONUP:
                if (gDragSplitter != 0) {
                    gDragSplitter = 0;
                    ReleaseCapture();
                    return 0;
                }
                break;
            case kTrayCallback: {
                const UINT event = LOWORD(lParam);
                if (event == WM_LBUTTONUP || event == WM_LBUTTONDBLCLK) {
                    showMainWindow(hwnd);
                    return 0;
                }
                if (event == WM_RBUTTONUP) {
                    POINT point{};
                    GetCursorPos(&point);
                    HMENU menu = CreatePopupMenu();
                    AppendMenuW(menu, MF_STRING, kTrayShow, L"显示主窗口");
                    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
                    AppendMenuW(menu, MF_STRING, kTrayExit, L"退出");
                    SetForegroundWindow(hwnd);
                    const int command = static_cast<int>(TrackPopupMenu(menu,
                        TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON, point.x, point.y, 0, hwnd, nullptr));
                    DestroyMenu(menu);
                    if (command == kTrayShow) {
                        showMainWindow(hwnd);
                    } else if (command == kTrayExit) {
                        DestroyWindow(hwnd);
                    }
                    return 0;
                }
                return 0;
            }
            case WM_SYSCOMMAND:
                // "Minimize into the tray" is opt-in - without it the normal
                // minimize (taskbar button, no tray icon) is kept.
                if ((wParam & 0xFFF0) == SC_MINIMIZE && gDlSettings.minimizeToTray) {
                    ShowWindow(hwnd, SW_HIDE);
                    return 0;
                }
                break;
            case WM_CLOSE:
                if (gDlSettings.closeAction == 1) {
                    // Hide, keep downloading: the worker thread is detached and
                    // the timer keeps pumping while the window is invisible.
                    addTrayIcon(hwnd);
                    if (gTrayAdded) {
                        ShowWindow(hwnd, SW_HIDE);
                        showBalloon(hwnd, L"CppSekai 谱面下载器仍在运行",
                            L"双击托盘图标可恢复窗口。");
                        return 0;
                    }
                    // No icon appeared, so there would be no way back: exit
                    // instead of leaving an unreachable process behind.
                    logLine("[cfg] tray icon unavailable, closing for real");
                }
                DestroyWindow(hwnd);
                return 0;
            case WM_COMMAND: {
                const int id = LOWORD(wParam);
                if (id == kIdBrowse) {
                    BROWSEINFOW browse{};
                    browse.hwndOwner = hwnd;
                    browse.lpszTitle = L"选择谱面输出目录";
                    browse.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
                    LPITEMIDLIST item = SHBrowseForFolderW(&browse);
                    if (item != nullptr) {
                        wchar_t path[MAX_PATH] = {};
                        if (SHGetPathFromIDListW(item, path)) {
                            gOutDir.assign(path);
                            SetWindowTextW(gOutDirEdit, path);
                            refreshDownloadedState();
                            rebuildList(windowText(gSearch));
                            gDlSettings.outDir = pathText(fs::path(gOutDir));
                            saveDlSettings(gDlSettings);
                        }
                        CoTaskMemFree(item);
                    }
                    return 0;
                }
                if (id == kIdOpenDir) {
                    ShellExecuteW(hwnd, L"open", gOutDir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                    return 0;
                }
                if (id == kIdSettings) {
                    openSettingsWindow(hwnd);
                    return 0;
                }
                if (id == kIdCheckAll) {
                    const bool anyUnchecked = [&] {
                        const int rows = ListView_GetItemCount(gList);
                        for (int row = 0; row < rows; ++row) {
                            // Songs that are already on disk stay unticked.
                            if (songIsDone(gRowSong[static_cast<std::size_t>(row)])) {
                                continue;
                            }
                            if (ListView_GetCheckState(gList, row) == 0) {
                                return true;
                            }
                        }
                        return false;
                    }();
                    const int rows = ListView_GetItemCount(gList);
                    gSyncingChecks = true;
                    SendMessageW(gList, WM_SETREDRAW, FALSE, 0);
                    for (int row = 0; row < rows; ++row) {
                        const bool done = songIsDone(gRowSong[static_cast<std::size_t>(row)]);
                        ListView_SetCheckState(gList, row, (anyUnchecked && !done) ? TRUE : FALSE);
                    }
                    SendMessageW(gList, WM_SETREDRAW, TRUE, 0);
                    gSyncingChecks = false;
                    InvalidateRect(gList, nullptr, TRUE);
                    return 0;
                }
                if (id == kIdCancel) {
                    gCancel.store(true);
                    setStatus("正在取消…");
                    return 0;
                }
                if (id == kIdDelete) {
                    if (gDetailSong < 0 || gDetailSong >= static_cast<int>(gSongs.size())
                        || gDetailSong >= static_cast<int>(gFiles.size())
                        || !gFiles[static_cast<std::size_t>(gDetailSong)].any) {
                        return 0; // disabled state, or the files went away
                    }
                    const Song& song = gSongs[static_cast<std::size_t>(gDetailSong)];
                    // Never delete without asking: the files are on the user's
                    // disk, and the panel next to it looks like a "download"
                    // form, not like a delete form. Default answer is 否.
                    const std::wstring question = L"删除《" + widen(song.title)
                        + L"》在本地已下载的文件？\n\n"
                          L"谱面 / 音频 / 曲绘 / 2D MV / 元数据等将被永久删除。\n"
                          L"目录：" + fs::path(gOutDir).native();
                    if (MessageBoxW(hwnd, question.c_str(), L"CppSekai 谱面下载器",
                            MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES) {
                        setStatus("已取消删除");
                        return 0;
                    }
                    deleteSelectedSongFiles();
                    return 0;
                }
                if (id == kIdQueue) {
                    if (gRunning.load()) {
                        return 0;
                    }
                    gOutDir = windowTextW(gOutDirEdit);
                    Request request;
                    for (int d = 0; d < 5; ++d) {
                        request.diffs[d] =
                            SendMessageW(gDiffChecks[d], BM_GETCHECK, 0, 0) == BST_CHECKED;
                    }
                    request.jacket = SendMessageW(gJacketCheck, BM_GETCHECK, 0, 0) == BST_CHECKED;
                    request.mv = ComboBox_GetCurSel(gMvCombo);
                    gMvChoice = request.mv;
                    request.sidecar = SendMessageW(gSidecarCheck, BM_GETCHECK, 0, 0) == BST_CHECKED;
                    for (std::size_t v = 0; v < gVocalChecks.size(); ++v) {
                        if (SendMessageW(gVocalChecks[v], BM_GETCHECK, 0, 0) == BST_CHECKED) {
                            request.vocalIndexes.push_back(v);
                        }
                    }

                    // Only the detail panel's vocals apply to the detail song;
                    // for every other ticked row every version is taken.
                    bool anyDiff = false;
                    for (int d = 0; d < 5; ++d) {
                        anyDiff = anyDiff || request.diffs[d];
                    }
                    if (!anyDiff && request.vocalIndexes.empty() && !request.jacket && !request.sidecar
                        && !request.mv) {
                        MessageBoxW(hwnd, L"请选择要下载的文件。",
                            L"CppSekai 谱面下载器", MB_OK | MB_ICONINFORMATION);
                        return 0;
                    }

                    // Every run starts from a clean queue. The progress bar, the
                    // "xx/xx 个文件" counter and the ETA are all derived from
                    // gJobs, so keeping the previous run's entries made all three
                    // start from the *old* totals - and since those entries were
                    // already Done, the bar sat at 100% before the first new file
                    // had even been requested.
                    {
                        std::lock_guard<std::mutex> lock(gJobMutex);
                        gJobs.clear();
                    }
                    gQueueStartSec.store(-1.0);
                    gEtaSec = -1.0;
                    SendMessageW(gProgress, PBM_SETPOS, 0, 0);

                    const int rows = ListView_GetItemCount(gList);
                    int queued = 0;
                    int skippedDone = 0;
                    for (int row = 0; row < rows; ++row) {
                        if (ListView_GetCheckState(gList, row) == 0) {
                            continue;
                        }
                        const int songIndex = gRowSong[static_cast<std::size_t>(row)];
                        if (songIsDone(songIndex)) {
                            ++skippedDone;
                            continue;
                        }
                        const Song& song = gSongs[static_cast<std::size_t>(songIndex)];
                        Request songRequest = request;
                        if (songIndex != gDetailSong || song.vocals.empty()) {
                            songRequest.vocalIndexes.clear();
                            if (gDlSettings.allVocals) {
                                for (std::size_t v = 0; v < song.vocals.size(); ++v) {
                                    songRequest.vocalIndexes.push_back(v);
                                }
                            } else if (!song.vocals.empty()) {
                                // Only the default version: a six-version song is
                                // 30+ MB of mp3 the player did not ask for. The
                                // detail panel still offers per-version ticks for
                                // the one song being looked at.
                                songRequest.vocalIndexes.push_back(defaultVocalIndex(song));
                            }
                        }
                        queueSong(song, songRequest, fs::path(gOutDir), false);
                        ++queued;
                    }
                    if (queued == 0) {
                        MessageBoxW(hwnd, skippedDone > 0
                                ? L"所有歌曲已下载完成。"
                                : L"没有勾选任何歌曲。",
                            L"CppSekai 谱面下载器", MB_OK | MB_ICONINFORMATION);
                        return 0;
                    }
                    gCancel.store(false);
                    gQueueStartSec.store(nowSeconds());
                    gEtaSec = -1.0;
                    startWorker();
                    setStatus("开始下载…");
                    appendLog("=== " + std::to_string(queued) + " 首歌曲，共 "
                        + std::to_string(gJobs.size()) + " 个文件 ===");
                    if (skippedDone > 0) {
                        appendLog("[skip] " + std::to_string(skippedDone) + " 首已下载完整，已跳过");
                    }
                    return 0;
                }
                if (id == kIdSearch && HIWORD(wParam) == EN_CHANGE) {
                    rebuildList(windowText(gSearch));
                    return 0;
                }
                if (id == kIdMv && HIWORD(wParam) == CBN_SELCHANGE) {
                    // The MV dropdown changes what "done" means for every row
                    // (see songIsDone): switching to 原曲/セカイ MV has to unlock
                    // the songs whose charts are on disk but whose MV is not.
                    // Without this the list kept the state from the *previous*
                    // selection, which is why "add the MV to songs I already
                    // downloaded" was impossible - every row looked complete,
                    // greyed out, and refused its tick.
                    gMvChoice = ComboBox_GetCurSel(gMvCombo);
                    rebuildList(windowText(gSearch));
                    return 0;
                }
                if (id == kIdOutDir && HIWORD(wParam) == EN_KILLFOCUS) {
                    // Re-scan when the folder changes, so the "已下载" column and
                    // the disabled entries follow it. On kill-focus rather than
                    // on every keystroke: the scan lists the whole directory.
                    gOutDir = windowTextW(gOutDirEdit);
                    refreshDownloadedState();
                    rebuildList(windowText(gSearch));
                    // Remembered, so the next launch opens on the same folder.
                    gDlSettings.outDir = pathText(fs::path(gOutDir));
                    saveDlSettings(gDlSettings);
                    return 0;
                }
                return 0;
            }
            case WM_NOTIFY: {
                auto* header = reinterpret_cast<NMHDR*>(lParam);
                if (header->idFrom == kIdList && header->hwndFrom == gList) {
                    if (header->code == NM_CUSTOMDRAW) {
                        auto* draw = reinterpret_cast<NMLVCUSTOMDRAW*>(lParam);
                        if (draw->nmcd.dwDrawStage == CDDS_PREPAINT) {
                            return CDRF_NOTIFYITEMDRAW;
                        }
                        if (draw->nmcd.dwDrawStage == CDDS_ITEMPREPAINT
                            || draw->nmcd.dwDrawStage == (CDDS_ITEMPREPAINT | CDDS_SUBITEM)) {
                            const int row = static_cast<int>(draw->nmcd.dwItemSpec);
                            if (row >= 0 && row < static_cast<int>(gRowSong.size())
                                && songIsDone(gRowSong[static_cast<std::size_t>(row)])) {
                                // Greyed out: nothing left to fetch for this song.
                                draw->clrText = RGB(150, 150, 158);
                                draw->clrTextBk = RGB(244, 244, 248);
                            }
                            return CDRF_DODEFAULT;
                        }
                        return CDRF_DODEFAULT;
                    }
                    if (header->code == LVN_COLUMNCLICK) {
                        // Click a header to sort by it, click it again to flip the
                        // direction. The list is rebuilt from the new order, so the
                        // ticks (which are kept per song id) survive.
                        const int column = reinterpret_cast<NMLISTVIEW*>(lParam)->iSubItem;
                        if (column == gSortColumn) {
                            gSortAscending = !gSortAscending;
                        } else {
                            gSortColumn = column;
                            gSortAscending = true;
                        }
                        updateHeaderSortMarks();
                        rebuildList(windowText(gSearch));
                        return 0;
                    }
                    if (header->code == LVN_ITEMCHANGED) {
                        if (gSyncingChecks) {
                            return 0;
                        }
                        // A row whose files are all there refuses the tick: the
                        // list puts it back and nothing else notices.
                        const auto* change = reinterpret_cast<NMLISTVIEW*>(lParam);
                        if ((change->uChanged & LVIF_STATE) != 0
                            && (change->uNewState & LVIS_STATEIMAGEMASK) != 0) {
                            const int row = change->iItem;
                            if (row >= 0 && row < static_cast<int>(gRowSong.size())
                                && songIsDone(gRowSong[static_cast<std::size_t>(row)])
                                && ListView_GetCheckState(gList, row) != 0) {
                                gSyncingChecks = true;
                                ListView_SetCheckState(gList, row, FALSE);
                                gSyncingChecks = false;
                                setStatus("这首歌已经下载完整了");
                            }
                        }
                        const int row = ListView_GetNextItem(gList, -1, LVNI_SELECTED);
                        const int songIndex =
                            row >= 0 && row < static_cast<int>(gRowSong.size())
                            ? gRowSong[static_cast<std::size_t>(row)]
                            : -1;
                        if (songIndex != gDetailSong) {
                            updateDetailPanel(songIndex);
                            // The alias panel mirrors the main list's selection:
                            // pick a song there, read its aliases here. Nothing
                            // selected (or a song without aliases) empties it.
                            showAliasesFor(songIndex >= 0
                                    && songIndex < static_cast<int>(gSongs.size())
                                ? gSongs[static_cast<std::size_t>(songIndex)].id
                                : 0);
                        }
                    }
                }
                if (header->idFrom == kIdAliasList && header->hwndFrom == gAliasList) {
                    if (header->code == LVN_GETDISPINFOW) {
                        auto* info = reinterpret_cast<NMLVDISPINFOW*>(lParam);
                        const int row = info->item.iItem;
                        if (row >= 0 && row < static_cast<int>(gAliasRows.size())
                            && (info->item.mask & LVIF_TEXT) != 0) {
                            // The pointer has to stay valid until the control is
                            // done with it. This call is synchronous, so a
                            // function-local static is the usual trick.
                            static std::wstring text;
                            text = widen(gAliasRows[static_cast<std::size_t>(row)]);
                            info->item.pszText = const_cast<wchar_t*>(text.c_str());
                        }
                    }
                    return 0;
                }
                return 0;
            }
            case WM_TIMER: {
                // Progress + log refresh (the worker threads only touch their own
                // state under gJobMutex).
                long long received = 0;
                std::size_t finished = 0;
                std::size_t totalFiles = 0;
                double activeFraction = 0.0;
                {
                    std::lock_guard<std::mutex> lock(gJobMutex);
                    totalFiles = gJobs.size();
                    for (const Job& job : gJobs) {
                        if (job.state == JobState::Done || job.state == JobState::Failed
                            || job.state == JobState::Skipped) {
                            ++finished;
                            received += std::max(job.bytes, job.total);
                            continue;
                        }
                        received += job.bytes;
                        // Sub-file progress of whatever is being fetched right
                        // now, so the bar keeps moving through a long mp3
                        // instead of standing still until the file lands.
                        if (job.state == JobState::Active && job.total > 0) {
                            activeFraction += static_cast<double>(job.bytes)
                                / static_cast<double>(job.total);
                        }
                    }
                }
                // Counted in *files* on purpose. At queue time no job knows its
                // Content-Length yet - it only arrives with the response - so a
                // byte-based bar counted a total of almost nothing at the start
                // and ran to 100% while most of the queue had not even been
                // requested. Files are also what the counter beside it reports,
                // so the two can no longer disagree.
                const double fraction = totalFiles > 0
                    ? (static_cast<double>(finished) + activeFraction) / static_cast<double>(totalFiles)
                    : 0.0;
                const int permille = static_cast<int>(fraction * 1000.0 + 0.5);
                SendMessageW(gProgress, PBM_SETPOS,
                    static_cast<WPARAM>(std::clamp(permille, 0, 1000)), 0);
                if (gRunning.load() || finished < totalFiles) {
                    // Remaining time is derived from the same fraction, so the bar
                    // and the estimate cannot contradict each other. Smoothed,
                    // because a single slow file would otherwise swing it by
                    // minutes.
                    std::string eta;
                    const double startedAt = gQueueStartSec.load();
                    if (startedAt > 0.0 && fraction > 0.01) {
                        const double elapsed = nowSeconds() - startedAt;
                        if (elapsed > 1.0) {
                            const double raw = elapsed / fraction * (1.0 - fraction);
                            gEtaSec = gEtaSec < 0.0 ? raw : gEtaSec + (raw - gEtaSec) * 0.25;
                            eta = "  剩余 " + formatEta(gEtaSec);
                        }
                    }
                    setStatus("下载中 " + std::to_string(finished) + "/" + std::to_string(totalFiles)
                        + " 个文件  " + humanBytes(received) + eta);
                } else if (!gJobs.empty()) {
                    std::size_t failed = 0;
                    for (const Job& job : gJobs) {
                        failed += job.state == JobState::Failed ? 1 : 0;
                    }
                    setStatus(failed == 0 ? "全部完成" : ("完成，失败 " + std::to_string(failed) + " 个"));
                }

                // Run just ended: drop every tick (the files are on disk now,
                // they are not queued again) and re-read what the folder holds.
                if (gRunning.load()) {
                    gSawRunning = true;
                } else if (gSawRunning) {
                    gSawRunning = false;
                    std::size_t done = 0;
                    std::size_t failed = 0;
                    std::size_t skipped = 0;
                    {
                        std::lock_guard<std::mutex> lock(gJobMutex);
                        for (const Job& job : gJobs) {
                            done += job.state == JobState::Done ? 1 : 0;
                            failed += job.state == JobState::Failed ? 1 : 0;
                            skipped += job.state == JobState::Skipped ? 1 : 0;
                        }
                    }
                    char summary[160];
                    std::snprintf(summary, sizeof(summary), "成功 %zu，跳过 %zu，失败 %zu",
                        done, skipped, failed);
                    logLine(std::string("[done] ") + summary);
                    if (gDlSettings.notifyOnDone) {
                        showBalloon(hwnd, failed == 0 ? L"下载完成" : L"下载完成（有失败）",
                            widen(std::string(summary)));
                    }
                    clearAllTicks();
                    refreshDownloadedState();
                    rebuildList(windowText(gSearch));
                }

                std::vector<std::string> lines;
                {
                    std::lock_guard<std::mutex> lock(gLogMutex);
                    for (std::size_t i = gLogShown; i < gLog.size(); ++i) {
                        lines.push_back(gLog[i]);
                    }
                    gLogShown = gLog.size();
                }
                for (const std::string& line : lines) {
                    appendLog(line);
                }
                return 0;
            }
            case WM_DESTROY:
                removeTrayIcon(hwnd);
                if (gFont != nullptr && gFont != GetStockObject(DEFAULT_GUI_FONT)) {
                    DeleteObject(gFont); // ours, not a stock object
                    gFont = nullptr;
                }
                KillTimer(hwnd, 1);
                PostQuitMessage(0);
                return 0;
            default:
                break;
        }
        return DefWindowProcW(hwnd, message, wParam, lParam);
    }

    // Height the row stack needs for the current song, and the height the panel
    // actually has, both in real pixels with the scroll taken out. The gap
    // between them is the scroll range - but only the *body* scrolls (the pinned
    // footer never moves), so the range is measured against the body region.
    bool detailScrollable()
    {
        return gDetailWantedHeight > 0 && gDetailHeight > 1
            && gDetailWantedHeight > gDetailHeight;
    }

    // Vertical space the scrolling body has: the panel minus the pinned footer
    // (two rows + clearance) and the offset the container starts at. Mirrors
    // layoutDetailRows().
    int detailBodySpace()
    {
        return std::max(dp(24), gDetailHeight - detailFooterHeight() - dp(42));
    }

    // Two pinned rows plus the clearance kept from the group box's bottom
    // border. Must match layoutDetailRows().
    int detailFooterHeight()
    {
        return dp(24) * 2 + dp(10);
    }

    int detailMaxScroll()
    {
        if (!detailScrollable()) {
            return 0;
        }
        // The body block's unscrolled height is `wanted - footer - bodyTop`, so
        // the excess over the container is exactly that minus the space it has.
        const int bodyNeed = std::max(0, gDetailWantedHeight - detailFooterHeight() - dp(42));
        return std::max(0, bodyNeed - detailBodySpace());
    }

    // Moves the panel by `delta` px and re-lays the rows out. Returns true when
    // the offset actually changed (so the caller knows whether to repaint).
    bool scrollDetail(int delta)
    {
        if (delta == 0) {
            return false;
        }
        const int clamped = std::clamp(gDetailScroll + delta, 0, detailMaxScroll());
        if (clamped == gDetailScroll) {
            return false;
        }
        gDetailScroll = clamped;
        layoutDetailRows(gDetailSong, gDetailScroll);
        return true;
    }

    // Right-hand panel: which difficulty / vocal version / extras to fetch for
    // the song currently selected in the list.
    //
    // The rows are real controls stacked top-down, so the panel's own height is
    // a hard limit: a song with six vocal versions needs ~390px, and anything
    // past the group box used to paint over the alias panel below. Two things
    // keep that from happening now:
    //   1. the content's height is measured first and (re)layouted with it, so
    //      layoutChildren() can hand the panel the room it needs;
    //   2. if even the cap is not enough, the rows scroll (WM_MOUSEWHEEL over
    //      the panel) and the group box clips whatever falls outside it.
    void updateDetailPanel(int songIndex)
    {
        gDetailSong = songIndex;
        for (HWND check : gVocalChecks) {
            DestroyWindow(check);
        }
        gVocalChecks.clear();
        if (gDetailEmptyNote != nullptr) {
            DestroyWindow(gDetailEmptyNote);
            gDetailEmptyNote = nullptr;
        }
        // A new song starts at the top, and forgets how tall the last one was:
        // laying out for the old song's needs would have grown the panel for a
        // song that no longer exists.
        gDetailScroll = 0;
        gDetailWantedHeight = -1;
        if (songIndex < 0 || songIndex >= static_cast<int>(gSongs.size())) {
            SetWindowTextW(gDetailTitle, L"（在左边选一首歌）");
            layoutDetailRows(-1, 0);
            updateDeleteButton();
            return;
        }
        const Song& song = gSongs[static_cast<std::size_t>(songIndex)];
        const std::wstring title = L"#" + std::to_wstring(song.id) + L"  " + widen(song.title);
        SetWindowTextW(gDetailTitle, title.c_str());
        layoutDetailRows(songIndex, 0);
        // The measured content may be taller than the panel currently is (it
        // starts at 55% of the column). Redoing the split hands the panel the
        // room, and layoutChildren() re-enters here - so the second pass sees
        // the taller panel and finds nothing left to grow into.
        //
        // Compared against gDetailHeight, not against the cap: a need that fits
        // under the cap but not under the current height still has to be
        // applied, and guarding on the cap alone left the panel at 55% with the
        // rows clipped inside it.
        if (gDetailWantedHeight > gDetailHeight) {
            RECT client{};
            GetClientRect(GetParent(gList), &client);
            layoutChildren(GetParent(gList), client.right, client.bottom);
        }
        updateDeleteButton();
    }

    // Lays the detail rows out for one song at a given scroll offset. Split out
    // of updateDetailPanel() because the panel is re-scrolled (wheel) and
    // re-laid-out (splitter drag, window resize) without the song changing.
    //
    // Layout is "pinned footer, scrolling body": 曲绘 and 元数据 are anchored to
    // the bottom edge and never move, while the difficulty + vocal block above
    // them scrolls inside a dedicated container window. Those two are the ones
    // that decide what a download actually contains, so they must not be the
    // rows that fall off the panel - and they are also always exactly two rows,
    // which makes them a reliable anchor.
    //
    // The scrolling rows live in gDetailBody, a plain child of the group box,
    // rather than directly in the group box. Neither a group box nor a static
    // clips its children on all four sides, so a scrolled row would otherwise
    // print itself over the toolbar above the panel; a window with no special
    // handling beyond plain painting does clip, which is what makes a scroll
    // container work.
    void layoutDetailRows(int songIndex, int scrollPx)
    {
        const HWND parent = GetParent(gList);
        const HWND group = gDetailGroup != nullptr ? gDetailGroup
                                                   : GetDlgItem(parent, kIdDetailGroup);
        if (group == nullptr) {
            return;
        }
        RECT panel{};
        GetClientRect(group, &panel);
        const int panelW = static_cast<int>(panel.right);
        const int panelH = static_cast<int>(panel.bottom);
        const int contentWidth = std::max(dp(40), panelW - dp(28));
        const int baseX = dp(14);
        const int rowHeight = dp(24);
        const int gap = dp(8);
        // The pinned pair occupies the bottom two rows plus a little clearance
        // from the group box border.
        const int footerH = detailFooterHeight();
        // The scroll container covers the body region only, so a row can never
        // be visible outside it. It starts below the title row (which the group
        // box owns, so it never scrolls) and ends above the pinned footer.
        const int bodyTop = dp(42);
        const int bodyH = std::max(dp(24), panelH - footerH - bodyTop);
        const HWND body = gDetailBody;
        if (body != nullptr) {
            SetWindowPos(body, nullptr, 0, bodyTop, panelW, bodyH,
                SWP_NOZORDER | SWP_NOACTIVATE);
        }
        // The scroll offset applies inside the container only, so y is relative
        // to the container's own top - a small pad keeps the first row off the
        // container edge, then the scroll is subtracted.
        const int bodyPad = dp(4);
        int y = bodyPad - scrollPx;

        // Group-box coordinates, in the group box the title is a child of - it
        // is not in the scroll container, so the offset stays fixed while rows
        // slide under it.
        SetWindowPos(gDetailTitle, nullptr, baseX, dp(18), contentWidth, dp(18),
            SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW);

        // Laying a row out is also what makes it visible: the detail controls
        // are born hidden (see WM_CREATE), so nothing is ever painted at the
        // 10x10 creation rect.
        const auto placeRow = [&](HWND control, int rowY) {
            SetWindowPos(control, nullptr, baseX, rowY, contentWidth, rowHeight,
                SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW);
        };

        // Pinned footer, positioned from the panel's bottom edge so it stays put
        // no matter how tall the panel is or how far the body has scrolled.
        const int sidecarY = panelH - dp(12) - rowHeight;
        const int jacketY = sidecarY - rowHeight;

        const SongFiles files = (songIndex >= 0 && static_cast<std::size_t>(songIndex) < gFiles.size())
            ? gFiles[static_cast<std::size_t>(songIndex)]
            : SongFiles{};
        const bool validSong =
            songIndex >= 0 && songIndex < static_cast<int>(gSongs.size());

        if (!validSong) {
            // Nothing selected: no rows at all, just the prompt in the title.
            // The difficulty boxes are hidden rather than left where the last
            // song put them - and at startup, rather than left at the 10x10
            // creation rect, where the (now correctly sized) body would show
            // five ghost checkboxes stacked on top of each other.
            for (HWND check : gDiffChecks) {
                ShowWindow(check, SW_HIDE);
            }
            gDetailWantedHeight = bodyTop + rowHeight * 2 + footerH;
            SetWindowTextW(gJacketCheck, L"曲绘");
            EnableWindow(gJacketCheck, FALSE);
            placeRow(gJacketCheck, jacketY);
            SetWindowTextW(gSidecarCheck, L"元数据 (sidecar json)");
            EnableWindow(gSidecarCheck, FALSE);
            placeRow(gSidecarCheck, sidecarY);
            return;
        }
        const Song& song = gSongs[static_cast<std::size_t>(songIndex)];

        for (int d = 0; d < 5; ++d) {
            const int level = song.levels[d];
            // "Has this difficulty" is `level > 0` *only* when the official
            // level table actually knows the song. For anything else - the
            // CN-only songs, which the shipped music-levels.json had no row for
            // at all, and any JP song newer than the table - all five levels
            // read 0, and gating on that alone greyed out every difficulty box
            // and left the song with nothing but its jacket and its BGM to
            // download. The charts are there (the bucket serves all five); it
            // was only the table that had not caught up.
            const bool available = !song.levelsKnown || level > 0;
            const bool onDisk = files.chart[d];
            std::wstring label = widen(kDiffNames[d]);
            if (level > 0) {
                label += L"  Lv." + std::to_wstring(level);
            } else if (!available) {
                label += L"  （无）";
            }
            if (onDisk) {
                label += L"  已下载";
            }
            SetWindowTextW(gDiffChecks[d], label.c_str());
            // Already there: the box is disabled *and* unticked, so it can never
            // end up in the queue again.
            EnableWindow(gDiffChecks[d], (available && !onDisk) ? TRUE : FALSE);
            SendMessageW(gDiffChecks[d], BM_SETCHECK,
                (available && !onDisk) ? BST_CHECKED : BST_UNCHECKED, 0);
            placeRow(gDiffChecks[d], y);
            y += rowHeight;
        }
        y += gap;
        for (std::size_t v = 0; v < song.vocals.size(); ++v) {
            // One control per version. The id is kIdVocalBase + v, so a second
            // row for the same v would be a second window with the same id under
            // the same parent - GetDlgItem can only ever return one of them, and
            // the queue reads *both* (gVocalChecks), which queued the same BGM
            // twice. Seen on the packaged 2026-09-20 build as two identical
            // "バーチャル・シンガーver." rows: this is the cheap guard, and the
            // duplicate job it caused is dropped again in queueSong regardless.
            if (GetDlgItem(body, kIdVocalBase + static_cast<int>(v)) != nullptr) {
                continue;
            }
            const VocalVersion& version = song.vocals[v];
            const bool onDisk = v < files.vocal.size() && files.vocal[v];
            std::wstring label = widen(version.caption.empty() ? version.type : version.caption);
            if (!version.singers.empty()) {
                label += L"  " + widen(version.singers);
            }
            if (onDisk) {
                label += L"  已下载";
            }
            HWND check = CreateWindowExW(0, L"BUTTON", label.c_str(),
                WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX | WS_CLIPSIBLINGS, baseX, y, contentWidth,
                rowHeight, body, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdVocalBase + v)),
                nullptr, nullptr);
            SendMessageW(check, WM_SETFONT, reinterpret_cast<WPARAM>(gFont), TRUE);
            SendMessageW(check, BM_SETCHECK, onDisk ? BST_UNCHECKED : BST_CHECKED, 0);
            EnableWindow(check, onDisk ? FALSE : TRUE);
            gVocalChecks.push_back(check);
            y += rowHeight;
        }
        if (song.vocals.empty()) {
            HWND none = CreateWindowExW(0, L"STATIC", L"（没有演唱版本数据）",
                WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS, baseX, y, contentWidth, rowHeight, body,
                nullptr, nullptr, nullptr);
            SendMessageW(none, WM_SETFONT, reinterpret_cast<WPARAM>(gFont), TRUE);
            gDetailEmptyNote = none;
            y += rowHeight;
        }
        // The body block's own bottom, before the scroll offset is taken back
        // out. What the panel must reserve for everything to fit unscrolled is
        // this plus the pinned footer; it is reported unscrolled on purpose,
        // because layoutChildren() sizes the panel from it and it must not
        // depend on the current scroll offset (or scrolling would resize the
        // panel under the user).
        gDetailWantedHeight = (y + scrollPx) + footerH;
        // Rows start right under the title, which lives in the group box, so the
        // measured body is offset by however far down the container starts.
        gDetailWantedHeight += bodyTop;

        SetWindowTextW(gJacketCheck, files.jacket ? L"曲绘 已下载" : L"曲绘");
        EnableWindow(gJacketCheck, files.jacket ? FALSE : TRUE);
        SendMessageW(gJacketCheck, BM_SETCHECK, files.jacket ? BST_UNCHECKED : BST_CHECKED, 0);
        placeRow(gJacketCheck, jacketY);

        SetWindowTextW(gSidecarCheck,
            files.sidecar ? L"元数据 (sidecar json) 已下载" : L"元数据 (sidecar json)");
        EnableWindow(gSidecarCheck, files.sidecar ? FALSE : TRUE);
        SendMessageW(gSidecarCheck, BM_SETCHECK, files.sidecar ? BST_UNCHECKED : BST_CHECKED, 0);
        placeRow(gSidecarCheck, sidecarY);

        // (The wanted height was already published above the footer, where the
        // unscrolled body bottom is still known.)
    }

    // --screenshot: grab the window with GDI (no screen capture, no input) so
    // the UI can be checked from a script.
    bool saveWindowPng(HWND hwnd, const std::string& path)
    {
        // Full repaint first: BitBlt off the window DC reads what is on screen, so
        // a child control that has been invalidated but not yet painted (the list
        // header after a sort, for one) would be captured stale - which is exactly
        // what a screenshot check must not do. RDW_ERASE matters as much as
        // RDW_INVALIDATE: without it the window's own leftover pixels (a control
        // that was painted at its creation rect before the first layout moved it)
        // survive the repaint and show up in the PNG as ghosts that are not there
        // when the window has just been drawn.
        RedrawWindow(hwnd, nullptr, nullptr,
            RDW_INVALIDATE | RDW_ERASE | RDW_UPDATENOW | RDW_ALLCHILDREN);
        RECT rect{};
        GetClientRect(hwnd, &rect);
        const int width = rect.right;
        const int height = rect.bottom;
        if (width <= 0 || height <= 0) {
            return false;
        }
        HDC windowDc = GetDC(hwnd);
        HDC memDc = CreateCompatibleDC(windowDc);
        BITMAPINFO info{};
        info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth = width;
        info.bmiHeader.biHeight = -height; // top-down
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        info.bmiHeader.biCompression = BI_RGB;
        void* bits = nullptr;
        HBITMAP bitmap = CreateDIBSection(memDc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
        HGDIOBJ old = SelectObject(memDc, bitmap);
        // PW_CLIENTONLY matters: the bitmap is client-sized, and without it
        // PrintWindow renders the *whole* window (title bar included) into it, so
        // the top ~30 px came out as the caption and the bottom of the client area
        // was cut off - which also shifted every y coordinate a screenshot check
        // measures against.
        PrintWindow(hwnd, memDc, PW_CLIENTONLY | PW_RENDERFULLCONTENT);

        std::vector<unsigned char> rgba(static_cast<std::size_t>(width) * height * 4);
        const auto* source = static_cast<const unsigned char*>(bits);
        for (std::size_t i = 0; i < rgba.size(); i += 4) {
            rgba[i + 0] = source[i + 2];
            rgba[i + 1] = source[i + 1];
            rgba[i + 2] = source[i + 0];
            rgba[i + 3] = 255;
        }
        SelectObject(memDc, old);
        DeleteObject(bitmap);
        DeleteDC(memDc);
        ReleaseDC(hwnd, windowDc);

        return stbi_write_png(path.c_str(), width, height, 4, rgba.data(), width * 4) != 0;
    }

    int runGui(fs::path outDir, const std::string& screenshotPath, double screenshotTime,
        bool openSettingsAtStart = false, int selectRow = -1, int scrollNotches = 0,
        bool deleteSelection = false)
    {
        gOutDir = outDir.native();
        loadDlSettings(gDlSettings);
        gDownloadThreads.store(gDlSettings.threads);
        // DPI before anything else: the window size below and every layout number
        // that follows are scaled by it (dp()). WM_CREATE re-asserts the value for
        // the case where the window is created some other way.
        gDpi = gDpiOverride > 0 ? gDpiOverride : systemDpi();
        loadData();
        if (!gDataError.empty()) {
            appendLog(std::string("[data] ") + gDataError);
        }
        if (gDuplicateIds > 0) {
            appendLog("[data] dropped " + std::to_string(gDuplicateIds) + " duplicate song id(s)");
        }
        // See the same line in main(): a stale level table is silent otherwise.
        {
            int unknown = 0;
            for (const Song& song : gSongs) {
                unknown += song.levelsKnown ? 0 : 1;
            }
            if (unknown > 0) {
                appendLog("[data] " + std::to_string(unknown)
                    + " song(s) have no levels in music-levels.json (run "
                      "update_music_db.py to refresh the table)");
            }
        }
        // Flatten the alias index before the window exists: WM_CREATE hands the
        // row count to the virtual list, and it must be right from the start.
        rebuildAliasRows();

        // Settings window class (see settingsProc): not registered until now
        // because it needs the main font/DPI, which WM_CREATE sets.
        {
            WNDCLASSEXW settingsClass{};
            settingsClass.cbSize = sizeof(settingsClass);
            settingsClass.lpfnWndProc = settingsProc;
            settingsClass.hInstance = GetModuleHandleW(nullptr);
            settingsClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
            settingsClass.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
            settingsClass.lpszClassName = L"CppSekaiChartDlSettings";
            settingsClass.hIcon = appIcon();
            RegisterClassExW(&settingsClass);
        }

        WNDCLASSEXW windowClass{};
        windowClass.cbSize = sizeof(windowClass);
        windowClass.style = CS_HREDRAW | CS_VREDRAW;
        windowClass.lpfnWndProc = windowProc;
        windowClass.hInstance = GetModuleHandleW(nullptr);
        windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        windowClass.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
        windowClass.lpszClassName = L"CppSekaiChartDl";
        // The icon embedded by app.rc (id 1); falls back to the stock one.
        const HINSTANCE instance = GetModuleHandleW(nullptr);
        windowClass.hIcon = reinterpret_cast<HICON>(
            LoadImageW(instance, MAKEINTRESOURCEW(1), IMAGE_ICON, 0, 0, LR_DEFAULTSIZE | LR_SHARED));
        windowClass.hIconSm = reinterpret_cast<HICON>(
            LoadImageW(instance, MAKEINTRESOURCEW(1), IMAGE_ICON, 16, 16, LR_SHARED));
        if (windowClass.hIcon == nullptr) {
            windowClass.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
        }
        RegisterClassExW(&windowClass);

        HWND hwnd = CreateWindowExW(0, windowClass.lpszClassName, L"CppSekai 谱面下载器",
            WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, dp(1180), dp(760), nullptr, nullptr,
            windowClass.hInstance, nullptr);
        if (hwnd == nullptr) {
            return 1;
        }
        ShowWindow(hwnd, SW_SHOW);
        UpdateWindow(hwnd);
        {
            // One line so a DPI problem can be diagnosed without guesswork (and so
            // the headless check can assert it). `screen` is SM_CXSCREEN: for a
            // DPI-aware process that is the real pixel width of the primary
            // display, while an unaware process is handed a virtualised (smaller)
            // value - so the pair tells you both the scale and whether the
            // manifest took effect.
            RECT client{};
            GetClientRect(hwnd, &client);
            // Which face createUiFont() actually ended up with - the substitution
            // check inside it is silent, so report the winner.
            std::wstring face = L"?";
            if (HDC dc = GetDC(hwnd)) {
                HGDIOBJ previous = SelectObject(dc, gFont);
                wchar_t name[LF_FACESIZE] = {};
                GetTextFaceW(dc, LF_FACESIZE, name);
                SelectObject(dc, previous);
                ReleaseDC(hwnd, dc);
                face = name;
            }
            note("[ui] dpi=" + std::to_string(gDpi) + " client=" + std::to_string(client.right) + "x"
                + std::to_string(client.bottom) + " screen=" + std::to_string(GetSystemMetrics(SM_CXSCREEN))
                + "x" + std::to_string(GetSystemMetrics(SM_CYSCREEN)) + " font=" + toUtf8(face));
        }
        refreshDownloadedState();
        rebuildList("");
        note("[out] " + pathText(fs::path(gOutDir)));
        // Headless check hook: select a row in the song table so the right-hand
        // panel renders a real song (the empty state fits in any panel height,
        // so it can never show an overflow).
        if (selectRow >= 0 && selectRow < ListView_GetItemCount(gList)) {
            ListView_SetItemState(gList, selectRow, LVIS_SELECTED | LVIS_FOCUSED,
                LVIS_SELECTED | LVIS_FOCUSED);
            ListView_EnsureVisible(gList, selectRow, FALSE);
        }
        // Headless check hook: press 删除文件 on the selected song, skipping the
        // confirmation box (which no headless run can answer). Point --out at a
        // scratch folder - this really deletes.
        if (deleteSelection) {
            note("[delete] enabled=" + std::to_string(IsWindowEnabled(gDeleteButton) != FALSE)
                + " song=" + std::to_string(gDetailSong));
            deleteSelectedSongFiles();
        }
        // Headless check hook: drive the detail panel's scroll, which is
        // otherwise only reachable by putting the wheel over the 下载内容 group
        // box. Positive = down. Reported in the log so a check can assert the
        // panel actually moved rather than trusting the PNG.
        if (scrollNotches != 0 && detailScrollable()) {
            const int before = gDetailScroll;
            for (int i = 0; i < std::abs(scrollNotches); ++i) {
                scrollDetail(scrollNotches > 0 ? dp(48) : -dp(48));
            }
            note("[detail] scroll " + std::to_string(before) + " -> "
                + std::to_string(gDetailScroll) + " / max " + std::to_string(detailMaxScroll())
                + " (wanted " + std::to_string(gDetailWantedHeight) + ", panel "
                + std::to_string(gDetailHeight) + ")");
        }
        if (openSettingsAtStart) {
            openSettingsWindow(hwnd);
        }

        const ULONGLONG start = GetTickCount64();
        MSG message{};
        while (true) {
            while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
                if (message.message == WM_QUIT) {
                    return 0;
                }
                TranslateMessage(&message);
                DispatchMessageW(&message);
            }
            if (!screenshotPath.empty()
                && static_cast<double>(GetTickCount64() - start) / 1000.0 >= screenshotTime) {
                // With --open-settings the thing worth a picture is that window,
                // not the main one behind it.
                saveWindowPng(openSettingsAtStart && gSettingsWindow != nullptr ? gSettingsWindow : hwnd,
                    screenshotPath);
                break;
            }
            MsgWaitForMultipleObjects(0, nullptr, FALSE, 30, QS_ALLINPUT);
        }
        return 0;
    }
} // namespace

// The narrow argv a Windows GUI-subsystem program gets is decoded with the
// *ANSI* code page, so `chartdl.exe --list 镜中少女` arrives as mojibake (the
// bytes of the console's code page, not UTF-8) and matches nothing. Every
// string this program handles - the JSON tables, the ListView, the log - is
// UTF-8, so re-read the command line as UTF-16 and re-encode it once, here.
std::vector<std::string> utf8Args()
{
    std::vector<std::string> args;
    int count = 0;
    LPWSTR* wide = CommandLineToArgvW(GetCommandLineW(), &count);
    if (wide == nullptr) {
        return args;
    }
    args.reserve(static_cast<std::size_t>(count));
    for (int i = 0; i < count; ++i) {
        args.push_back(toUtf8(wide[i]));
    }
    LocalFree(wide);
    return args;
}

int main(int argc, char** argv)
{
    // The parsed command line, in UTF-8 (see utf8Args). argc/argv stay as the
    // fallback for the impossible case where the wide one is unavailable.
    std::vector<std::string> args = utf8Args();
    if (args.empty()) {
        for (int i = 0; i < argc; ++i) {
            args.emplace_back(argv[i] == nullptr ? "" : argv[i]);
        }
    }
    // Built as a GUI subsystem app (no console flash when double-clicked), so a
    // command line run has to borrow the shell's console back for its output.
    if (args.size() > 1) {
        // Only when nothing is connected already: a shell that piped our output
        // (git bash, cmd) has a valid handle and must keep it.
        const HANDLE standardOut = GetStdHandle(STD_OUTPUT_HANDLE);
        if ((standardOut == nullptr || standardOut == INVALID_HANDLE_VALUE)
            && AttachConsole(ATTACH_PARENT_PROCESS)) {
            FILE* dummy = nullptr;
            freopen_s(&dummy, "CONOUT$", "w", stdout);
            freopen_s(&dummy, "CONOUT$", "w", stderr);
        }
    }
    DlSettings dlSettings;
    loadDlSettings(dlSettings);
    gDownloadThreads.store(dlSettings.threads);
    fs::path outDir = defaultChartsDir();
    if (!dlSettings.outDir.empty()) {
        // The JSON holds UTF-8; fs::path(<narrow>) would go through the ANSI
        // code page instead and throw on anything it cannot represent.
        outDir = fs::path(http::widen(dlSettings.outDir));
    }
    std::string listFilter;
    std::string downloadIds;
    std::string diffArg = "all";
    std::string vocalArg = "all";
    bool wantList = false;
    std::string screenshotPath;
    double screenshotTime = 1.0;
    bool openSettingsAtStart = false;
    int selectRow = -1;
    int scrollNotches = 0;
    bool deleteSelection = false;
    bool force = false;
    bool wantJacket = true;
    bool wantSidecar = true;
    int wantMv = 0; // 0 无 / 1 原曲 / 2 セカイ / 3 两者

    const int argCount = static_cast<int>(args.size());
    for (int i = 1; i < argCount; ++i) {
        const std::string arg = args[static_cast<std::size_t>(i)];
        auto next = [&](std::string& out) {
            if (i + 1 < argCount) {
                out = args[static_cast<std::size_t>(++i)];
            }
        };
        if (arg == "--list") {
            wantList = true;
            if (i + 1 < argCount && !args[static_cast<std::size_t>(i + 1)].empty()
                && args[static_cast<std::size_t>(i + 1)][0] != '-') {
                listFilter = args[static_cast<std::size_t>(++i)];
            }
        } else if (arg == "--download") {
            next(downloadIds);
        } else if (arg == "--diffs") {
            next(diffArg);
        } else if (arg == "--vocals") {
            next(vocalArg);
        } else if (arg == "--out") {
            std::string dir;
            next(dir);
            if (!dir.empty()) {
                outDir = dir;
            }
        } else if (arg == "--screenshot") {
            next(screenshotPath);
        } else if (arg == "--dpi") {
            // Force the layout scale instead of reading the system DPI. Mainly a
            // testing hook: it is the only way to look at a 150% / 200% layout on
            // a 100% machine (see dp()).
            std::string value;
            next(value);
            gDpiOverride = std::atoi(value.c_str());
        } else if (arg == "--select") {
            // Headless layout check: pick a row so the right panel has content.
            std::string value;
            next(value);
            selectRow = std::atoi(value.c_str());
        } else if (arg == "--scroll-detail") {
            // Headless check: wheel notches to apply to the 下载内容 panel.
            std::string value;
            next(value);
            scrollNotches = std::atoi(value.c_str());
        } else if (arg == "--delete-selected") {
            // Headless check: press 删除文件 on the --select row (no confirmation
            // box, nothing to click). Pair it with --out pointing at a scratch
            // folder - it deletes for real.
            deleteSelection = true;
        } else if (arg == "--screenshot-time") {
            std::string value;
            next(value);
            if (!value.empty()) {
                screenshotTime = std::atof(value.c_str());
            }
        } else if (arg == "--force") {
            force = true;
        } else if (arg == "--open-settings") {
            // Headless layout check: the settings window is otherwise only
            // reachable by clicking 设置…, which a --screenshot run cannot do.
            openSettingsAtStart = true;
        } else if (arg == "--no-jacket") {
            wantJacket = false;
        } else if (arg == "--no-sidecar") {
            wantSidecar = false;
        } else if (arg == "--mv") {
            // 命令行模式默认不下 MV（10~40 MB/首），要就显式给：
            //   --mv           两个版本都要
            //   --mv original  只要原曲 MV
            //   --mv sekai     只要セカイ MV
            wantMv = 3;
            if (i + 1 < argc) {
                const std::string v = argv[i + 1];
                if (v == "original") {
                    wantMv = 1;
                    ++i;
                } else if (v == "sekai") {
                    wantMv = 2;
                    ++i;
                } else if (v == "both") {
                    ++i;
                }
            }
        } else if (arg == "--help" || arg == "-h") {
            printUsage();
            return 0;
        }
    }

    loadData();
    if (!gDataError.empty()) {
        std::fprintf(stderr, "[data] %s\n", gDataError.c_str());
    }
    note("[data] " + std::to_string(gSongs.size()) + " songs");
    // Counted rather than assumed: a level table that lags behind musics.json
    // used to be invisible, and its only symptom was a song whose difficulty
    // boxes were all greyed out (see Song::levelsKnown).
    {
        int unknown = 0;
        for (const Song& song : gSongs) {
            unknown += song.levelsKnown ? 0 : 1;
        }
        if (unknown > 0) {
            note("[data] " + std::to_string(unknown)
                + " song(s) have no levels in music-levels.json (difficulties shown as \"-\"; "
                  "they stay tickable, run .workbuddy/tools/update_music_db.py to refresh the table)");
        }
    }
    if (gDuplicateIds > 0) {
        note("[data] dropped " + std::to_string(gDuplicateIds) + " duplicate song id(s)");
    }
    InitCommonControls();

    auto difficultyMask = [&](bool mask[5]) {
        if (diffArg == "all") {
            for (int d = 0; d < 5; ++d) {
                mask[d] = true;
            }
            return;
        }
        for (int d = 0; d < 5; ++d) {
            mask[d] = diffArg.find(kDiffNames[d]) != std::string::npos;
        }
    };

    if (wantList) {
        for (const Song& song : gSongs) {
            const std::string line = id4(song.id) + "  " + song.title + "  [" + song.kana + "]  "
                + std::to_string(song.levels[3]) + "/" + std::to_string(song.levels[4]) + "  "
                + std::to_string(song.vocals.size()) + " versions";
            // matchesFilter() instead of a raw substring of the printed line:
            // it also folds a romaji query to kana, so "imasugurinne" finds
            // 「いますぐ輪廻」 from a shell with no Japanese IME.
            if (listFilter.empty() || matchesFilter(song, listFilter)) {
                std::printf("%s\n", line.c_str());
            }
        }
        return 0;
    }

    if (!downloadIds.empty()) {
        bool diffs[5] = {false, false, false, false, false};
        difficultyMask(diffs);
        for (size_t start = 0; start <= downloadIds.size();) {
            const size_t comma = downloadIds.find(',', start);
            const std::string token = downloadIds.substr(start, comma == std::string::npos
                    ? std::string::npos
                    : comma - start);
            start = comma == std::string::npos ? downloadIds.size() + 1 : comma + 1;
            const int id = std::atoi(token.c_str());
            const auto found = std::find_if(gSongs.begin(), gSongs.end(),
                [&](const Song& song) { return song.id == id; });
            if (found == gSongs.end()) {
                std::fprintf(stderr, "[skip] %s: unknown song id\n", token.c_str());
                continue;
            }
            Request request;
            for (int d = 0; d < 5; ++d) {
                request.diffs[d] = diffs[d];
            }
            request.jacket = wantJacket;
            request.sidecar = wantSidecar;
            request.mv = wantMv;
            if (vocalArg == "all" || found->vocals.empty()) {
                for (size_t v = 0; v < found->vocals.size(); ++v) {
                    request.vocalIndexes.push_back(v);
                }
            } else {
                for (size_t v = 0; v < found->vocals.size(); ++v) {
                    if (vocalArg.find(std::to_string(v)) != std::string::npos) {
                        request.vocalIndexes.push_back(v);
                    }
                }
            }
            queueSong(*found, request, outDir, force);
        }
        std::string error;
        return runJobQueue(error);
    }

    return runGui(outDir, screenshotPath, screenshotTime, openSettingsAtStart, selectRow,
        scrollNotches, deleteSelection);
}
