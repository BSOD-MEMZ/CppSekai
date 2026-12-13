// CppSekai chart downloader (chartdl) - a separate, standalone tool.
//
// Downloads charts / BGM / jackets for Project SEKAI songs from the sekai.best
// asset mirrors into the game's charts\ folder, including every vocal version of
// a song, and writes the metadata sidecar (<id4>.json) the game reads.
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
// Defined further down (the download-job logging); declared here because the HTTP
// layer reports its TLS setup through it.
void note(const std::string& text);

// User-Agent（2026-12-09 起可以在 设置 → 修改下载源… 里改）。
// 默认值原来是 `CppSekaiDownloader/1.0`，2026-12-13 起改成浏览器 UA（issue #2）：
// storage.sekai.best 的 Cloudflare 规则要求**浏览器型 UA + Accept 头同时满足**，
// 非浏览器 UA 一律 403（带不带 Accept 都一样）；unipjsk 那条按 `CppSekaiDownloader`
// 子串封的规则，浏览器 UA 也不再触发。实测矩阵见「换源史」。
// 放在 namespace http 之前：WinHttpOpen 在**会话创建时**才用它，而会话是每线程一个
// —— 所以改完之后已经在跑的下载不受影响，新排的队列（新线程）才用新值。
constexpr const char* kDefaultUserAgent =
    "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) "
    "Chrome/131.0.0.0 Safari/537.36";
std::string gHttpUserAgent = kDefaultUserAgent;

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

// Splits "https://host[:port]/path" into the pieces WinHTTP wants.
//
// 端口（2026-12-09）：自定义下载源很可能指向自建镜像 / 局域网反代，地址里会带
// `:8080` 这种东西。以前这里只按 scheme 定 443/80，把 `host:port` 整串当主机名
// 交给 WinHttpConnect，结果是一个莫名其妙的 `winhttp 87`（ERROR_INVALID_PARAMETER）
// —— 用户看到的是"测试按钮说失败"，完全猜不到是端口没解析。
bool splitUrl(const std::string& url, std::wstring& host, std::wstring& object, bool& secure,
    unsigned short& port)
{
    const size_t scheme = url.find("://");
    if (scheme == std::string::npos) {
        return false;
    }
    secure = url.compare(0, scheme, "https") == 0;
    const size_t pathStart = url.find('/', scheme + 3);
    std::string hostPart = pathStart == std::string::npos ? url.substr(scheme + 3)
                                                          : url.substr(scheme + 3, pathStart - scheme - 3);
    const std::string pathPart = pathStart == std::string::npos ? "/" : url.substr(pathStart);
    port = secure ? 443 : 80;
    // 只有"最后一段冒号后面全是数字"才算端口。IPv6 字面量（`[::1]`）里也有冒号，
    // 但 `1]` 不是纯数字，所以会原样留在主机名里。
    const size_t colon = hostPart.rfind(':');
    if (colon != std::string::npos && colon + 1 < hostPart.size()) {
        const std::string portText = hostPart.substr(colon + 1);
        if (portText.find_first_not_of("0123456789") == std::string::npos) {
            const long value = std::strtol(portText.c_str(), nullptr, 10);
            if (value > 0 && value <= 65535) {
                port = static_cast<unsigned short>(value);
                hostPart.resize(colon);
            }
        }
    }
    host = widen(hostPart);
    object = widen(pathPart);
    return !host.empty();
}

// WinHTTP 的失败几乎全是"request failed"这一句，光看日志分不出是 DNS、代理、
// TLS 还是网络断了。把 GetLastError() 的码带出来，并给常见的几条翻成人话
// （2026-12-05：Win7 上整批 403 的排查就卡在"只有一句 request failed"）。
std::string describeWinHttp(unsigned long code)
{
    std::string out = "winhttp " + std::to_string(code);
    switch (code) {
        case 12002: out += "（超时）"; break;
        case 12007: out += "（域名解析失败）"; break;
        case 12017: out += "（请求被取消）"; break;
        case 12029: out += "（连不上服务器：网络 / 防火墙 / 代理）"; break;
        case 12045: out += "（证书不受信任）"; break;
        case 12057: out += "（证书吊销信息不可用）"; break;
        case 12157: out += "（安全通道错误：TLS 版本 / 加密套件被拒）"; break;
        case 12175: out += "（TLS 握手失败：老系统没开 TLS1.2（Win7 要 KB3140245），"
                          "或代理在做中间人）"; break;
        default: break;
    }
    return out;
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
    unsigned short port = 0;
    if (!splitUrl(url, host, object, secure, port)) {
        error = "bad url";
        return false;
    }
    HttpSession& cached = httpSession();
    if (cached.session == nullptr) {
        const std::wstring userAgent = widen(gHttpUserAgent);
        cached.session = a.open(userAgent.c_str(), 0, nullptr, nullptr, 0);
        if (cached.session == nullptr) {
            error = "WinHttpOpen failed";
            return false;
        }
        if (a.setTimeouts != nullptr) {
            a.setTimeouts(cached.session, 15000, 15000, 30000, 30000);
        }
        // ---- TLS ---------------------------------------------------------------
        // Win7 的 WinHTTP 默认只谈 TLS 1.0 / 1.1（要 TLS 1.2 还得系统打过
        // KB3140245、并且注册表 DefaultSecureProtocols 开过）。Cloudflare 会把
        // TLS 1.0 的客户端直接 **403** 掉 —— 现象就是"同一个 chartdl.exe，
        // Win10 下得动，Win7 上整批 403"（2026-12-05 用户实测）。
        //
        // WINHTTP_OPTION_SECURE_PROTOCOLS 是**逐会话**的，不需要改注册表，也不
        // 受系统那条"默认安全协议"策略影响，是我们在进程内唯一能自己修的开关。
        // 从"最全"往下试：老系统不认识某个位时整次调用会失败（不是忽略该位），
        // 所以要逐档退。日志一行，下次拿到 Win7 的 log 就能确认它到底开到哪一档。
        constexpr unsigned long kOptSecureProtocols = 84; // WINHTTP_OPTION_SECURE_PROTOCOLS
        constexpr unsigned long kTls10 = 0x00000080;
        constexpr unsigned long kTls11 = 0x00000200;
        constexpr unsigned long kTls12 = 0x00000800;
        if (a.setOption != nullptr) {
            const unsigned long wanted[] = {kTls10 | kTls11 | kTls12, kTls12};
            unsigned long chosen = 0;
            bool applied = false;
            for (const unsigned long bits : wanted) {
                unsigned long value = bits;
                if (a.setOption(cached.session, kOptSecureProtocols, &value, sizeof(value)) != 0) {
                    chosen = bits;
                    applied = true;
                    break;
                }
            }
            static std::atomic<bool> tlsReported{false};
            char report[160] = {0};
            if (applied) {
                std::snprintf(report, sizeof(report),
                    "[http] tls protocols 0x%03lX%s", chosen,
                    (chosen & kTls12) != 0 ? "" : " (no TLS1.2 - old Windows?)");
            } else {
                std::snprintf(report, sizeof(report),
                    "[http] tls protocols: could not enable TLS1.2 "
                    "(Windows too old? needs KB3140245 on Win7)");
            }
            if (!tlsReported.exchange(true)) {
                note(report);
            }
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
        if (cached.connection == nullptr) {
            error = describeWinHttp(GetLastError());
            return false;
        }
    }
    void* connection = cached.connection;
    void* request = nullptr;
    if (connection != nullptr) {
        request = a.openRequest(connection, L"GET", object.c_str(), nullptr, nullptr, nullptr,
            secure ? kSecure : 0);
        if (request == nullptr) {
            error = describeWinHttp(GetLastError());
            return false;
        }
    }
    bool ok = false;
    // Accept 必须带：storage.sekai.best 的 Cloudflare 规则要求「浏览器 UA + Accept」
    // 同时满足，没有 Accept 的请求连浏览器 UA 都 403（2026-12-13 实测，issue #2，
    // 矩阵见「换源史」）。headersLength 传 -1 = NUL 结尾；WinHTTP 会把它和
    // 自己加的 Host / Connection / User-Agent 等头合并，尾部的 \r\n 多一个也无妨
    // （空头行就是头块结束符）。
    constexpr wchar_t kAcceptHeader[] = L"Accept: */*\r\n";
    if (request != nullptr && a.sendRequest(request, kAcceptHeader, -1, nullptr, 0, 0, 0) != 0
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
        // sendRequest / receiveResponse 失败：这一个是 TLS 握手失败最常见的落点
        // （Win7 没开 TLS1.2 时就是 12175），必须把码带出来。
        error = describeWinHttp(GetLastError());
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
    // Official assetbundle is "jacket_s_374"; the mirrors serve the *3 digit*
    // stem (and the 5-digit CN one, "jacket_s_11017", which also comes straight
    // from the master table's assetbundleName).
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
    int threads = 8; // 并发连接数
    std::string outDir;  // remembered output folder (empty = default)
    // 下载源根地址（2026-12-09）：**空 = 用内置默认**。改这里不用等我们发版 ——
    // 镜像搬家、某个站按 UA 封了我们、或者玩家自建了一份镜像，都靠这三个字段。
    // 语义见下面 resolveBases()：末尾的 '/' 会被吃掉，不是 http(s):// 开头就退回默认。
    // 路径形状（/music/music_score/、/music/long/、/music/jacket/、MV 的
    // original_mv|sekai_mv）不变，否则就不是这个镜像了 —— 这不是"任意 URL 模板"。
    std::string jpBase; // 日服镜像根，默认 sekai-jp-assets
    std::string cnBase; // 国服镜像根，默认 sekai-cn-assets
    std::string mvBase; // 2D MV 根，默认 exmeaning 的 live/2dmode
    // 自定义 User-Agent（2026-12-09）：空 = 内置的浏览器 UA（2026-12-13 起默认是
    // Chrome/131，原来是 CppSekaiDownloader/1.0，见 kDefaultUserAgent）。
    // 镜像按 UA 拦人时填一个它能接受的 —— 现在多数站要的就是浏览器型 UA。
    std::string userAgent;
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
        settings.threads = doc.value("threads", settings.threads);
        settings.outDir = doc.value("outDir", settings.outDir);
        settings.jpBase = doc.value("jpBase", settings.jpBase);
        settings.cnBase = doc.value("cnBase", settings.cnBase);
        settings.mvBase = doc.value("mvBase", settings.mvBase);
        settings.userAgent = doc.value("userAgent", settings.userAgent);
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
    doc["threads"] = settings.threads;
    doc["outDir"] = settings.outDir;
    // 自定义源只在**真的填了**才写进文件：默认值不落盘，这样以后我们换默认镜像
    // （比如 sekai.best 也搬家）时，没动过这一项的玩家会自动跟上新默认。
    if (!settings.jpBase.empty()) {
        doc["jpBase"] = settings.jpBase;
    }
    if (!settings.cnBase.empty()) {
        doc["cnBase"] = settings.cnBase;
    }
    if (!settings.mvBase.empty()) {
        doc["mvBase"] = settings.mvBase;
    }
    if (!settings.userAgent.empty()) {
        doc["userAgent"] = settings.userAgent;
    }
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
// 403 = "这个镜像不让我们下"，一条日志就够（整批失败时会刷屏）。见 worker()。
std::atomic<bool> gShowedSourceTip{false};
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
// Two mirrors, picked by id - and since 2026-12-09 **both** of them serve
// everything (charts, BGM, jackets), so the URL helpers all share one base:
//   * id <  10000 - the Japanese server table. Sekai Viewer's JP mirror
//     (`storage.sekai.best/sekai-jp-assets`): charts under /music/music_score/,
//     BGM under /music/long/, jackets under /music/jacket/.
//   * id >= 10000 - CN-only songs (11001+). `sekai-cn-assets` has the exact same
//     layout (charts `<id4>_01/<diff>.txt`, BGM `<asset>/<asset>.mp3`, jackets
//     `music/jacket/<stem>/<stem>.png`).
// The id is a reliable discriminator - the JP table tops out at 804.
//
// 换源史（每一段都是实测，别凭印象改回去）：
//
// 2026-12-04：unipjsk 的 `/startapp/music/music_score/` 开始一律 403，谱面先换到
//   上面的 JP 镜像（内容逐字节相同：`0138_01/master.txt` 79390 B = 本地
//   `0138_master.sus` 79390 B）。
//
// 2026-12-09：**BGM / 曲绘也开始 403，这次查清了原因，而且不是"目录关了"**——
//   unipjsk 在 Cloudflare 上加了一条**按 User-Agent 匹配的防火墙规则**：UA 里只要
//   出现 `CppSekaiDownloader`（大小写不敏感、两个词必须连着写）就回 Cloudflare 的
//   "Sorry, you have been blocked" 页，任何路径都一样。同一台机器上把 UA 换成
//   `curl/8.0` / `CppSekai/1.0` / 空 UA 就全是 200/206；`SekaiDownloader/1.0`、
//   `CppSekai-Downloader`（带连字符）、`CppSekai Downloader`（带空格）也都放行。
//   也就是说它**不是泛化的反爬规则，是冲着本工具这条 UA 字符串加的**（见 CREDITS：
//   assets.unipjsk.com 与上游 previewer 同属一个组织）。
//
//   后果就是 chartdl 一片 `[fail] xxx.mp3 request failed` / `HTTP 403`：谱面早就
//   在 sekai.best 上没事，曲绘和 BGM 原来指着 unipjsk，于是整首"部分成功"。
//   现在把 BGM / 曲绘也接到 sekai.best（实测 vs_/se_/an_ 的 mp3、jacket_s_075、
//   jacket_s_11017 全部 200）。
//
// 2026-12-13：**主源 storage.sekai.best 也开始 403 了（issue #2）**，而且这次不是
//   "按我们的 UA 封"，是 Cloudflare 规则要求**两样同时满足**：浏览器型 UA + Accept 头。
//   实测矩阵（curl，`0138_01/master.txt`）：
//     CppSekaiDownloader/1.0 + 无 Accept → 403；  + Accept: */* → 403
//     Chrome/131 浏览器 UA  + 无 Accept → 403；  + Accept: */* → **200**
//     CppSekai/1.0 / 空 UA / 无 UA 参数 + 无 Accept → 403
//   旧版 chartdl 两样都踩：`WinHttpSendRequest` 的 headers 一直是 nullptr（**连
//   Accept 头都没有**），默认 UA 又不是浏览器型 —— 于是谱面 / 曲绘 / BGM / MV 全挂，
//   兜底 unipjsk 那条 UA 规则也还在，就是用户看到的"全部 403"。修法：sendRequest
//   恒带 `Accept: */*`（见 http::get），默认 UA 改浏览器型（见 kDefaultUserAgent）。
//
// unipjsk 的老地址保留成**兜底**（chartUrlLegacy / audioUrlLegacy / jacketUrlLegacy）：
// 镜像偶尔会缺一首刚上的歌。浏览器 UA 下它那条 `CppSekaiDownloader` 子串规则不再
// 触发（2026-12-13 实测曲绘 206），但 music_score / ondemand 两个目录现在直接 404 ——
// 兜底实际上只剩曲绘还有用。别把它当成主路径；日志里再看到 unipjsk + `HTTP 403`，
// 说明它的规则又在拦当前这个 UA（比如用户自定义了一个带 CppSekaiDownloader 的 UA）。
// ---------------------------------------------------------------------------
constexpr int kCnIdMin = 10000;

// ---- 可配置的下载源（2026-12-09）--------------------------------------------
// 上面那两段"换源史"的教训：源写死的时候，镜像一变玩家就只能干等我们发版。
// 所以三个根地址都可以在 设置 → 数据来源与致谢 → 修改下载源… 里改，落在
// chartdl.json 的 jpBase / cnBase / mvBase（**空 = 用下面的默认值**）。
//
// 只换"根"，不换路径形状：`/music/music_score/<id4>_01/<diff>.txt`、
// `/music/long/<asset>/<asset>.mp3`、`/music/jacket/<stem>/<stem>.png`、
// MV 的 `/original_mv/<id4>/<id4>.mp4` 这些是镜像自己的目录约定。真到了要改
// 路径的那一步，那就是又换了一个站，该动的是 URL 函数，不是这个字段。
constexpr const char* kDefaultJpBase = "https://storage.sekai.best/sekai-jp-assets";
constexpr const char* kDefaultCnBase = "https://storage.sekai.best/sekai-cn-assets";
constexpr const char* kDefaultMvBase = "https://storage.exmeaning.com/sekai-jp-assets/live/2dmode";

struct SourceBases
{
    std::string jp;
    std::string cn;
    std::string mv;
};

// 真正生效的那一份。只在 UI 线程写（启动时一次、设置里按确定时一次），
// 也只在 UI 线程读（queueSong 拼 URL、--net-test 探测）；工作线程拿的都是
// 已经拼好的 URL 字符串，所以这里不需要加锁。
SourceBases gBases{kDefaultJpBase, kDefaultCnBase, kDefaultMvBase};

// 用户填的根地址：去掉首尾空白和结尾的 '/'；不是 http(s):// 开头就当成没填。
std::string normalizeBase(const std::string& raw, const char* fallback)
{
    const std::size_t begin = raw.find_first_not_of(" \t\r\n");
    const std::size_t end = raw.find_last_not_of(" \t\r\n");
    if (begin == std::string::npos) {
        return fallback;
    }
    std::string out = raw.substr(begin, end - begin + 1);
    while (!out.empty() && out.back() == '/') {
        out.pop_back();
    }
    if (out.rfind("http://", 0) != 0 && out.rfind("https://", 0) != 0) {
        return fallback;
    }
    return out;
}

SourceBases resolveBases(const DlSettings& settings)
{
    return {normalizeBase(settings.jpBase, kDefaultJpBase),
        normalizeBase(settings.cnBase, kDefaultCnBase),
        normalizeBase(settings.mvBase, kDefaultMvBase)};
}

// 把 chartdl.json 里的（可能是空的）自定义源 / UA 变成实际生效的值。启动时和
// 设置窗口按确定时各调一次；改源只影响**之后**排进队列的任务，正在下的不动。
// 不打日志：调用点自己决定打不打（main 打一次就够，GUI 那条路会经过 main）。
void applySources(const DlSettings& settings)
{
    gBases = resolveBases(settings);
    const std::string& ua = settings.userAgent;
    const std::size_t begin = ua.find_first_not_of(" \t\r\n");
    const std::size_t end = ua.find_last_not_of(" \t\r\n");
    gHttpUserAgent = begin == std::string::npos ? kDefaultUserAgent : ua.substr(begin, end - begin + 1);
}

// 主源：日服走 JP 镜像、国服独占走 CN 镜像，两边的目录布局一样。
const std::string& assetBase(int id)
{
    return id >= kCnIdMin ? gBases.cn : gBases.jp;
}

std::string chartUrl(const Song& song, const char* diff)
{
    return assetBase(song.id) + "/music/music_score/" + id4(song.id) + "_01/" + diff + ".txt";
}

// 老的 unipjsk 谱面地址（对下载器 UA 必 403，只当兜底；CN 歌它没有）。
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
    return assetBase(id) + "/music/long/" + asset + "/" + asset + ".mp3";
}

std::string audioUrlLegacy(const VocalVersion& version, int id)
{
    if (id >= kCnIdMin) {
        return {};
    }
    const std::string asset = version.asset.empty() ? id4(id) + "_01" : version.asset;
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
    return gBases.mv + "/" + sub + "/" + id4(song.id) + "/" + id4(song.id) + ext;
}

std::string jacketUrl(const Song& song)
{
    const std::string stem = jacketStem(song.jacket, song.id);
    return assetBase(song.id) + "/music/jacket/" + stem + "/" + stem + ".png";
}

// 老的 unipjsk 曲绘地址（同上，只当兜底；CN 歌它没有）。
std::string jacketUrlLegacy(const Song& song)
{
    if (song.id >= kCnIdMin) {
        return {};
    }
    const std::string stem = jacketStem(song.jacket, song.id);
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
    // 谱面齐了 + 曲绘 + sidecar + **每一个演唱版本**都在。
    //
    // 演唱版本以前被排除在外（理由是"unipjsk 本来就缺一些版本，永远算不完"），
    // 结果是只下过一个版本也报「已下载」，整行灰掉、勾不上，剩下的版本再也补不了
    // —— 2026-12-04 用户报的正是这个。现在按"文件真的齐了"算：缺一个版本就是
    // 「部分」，右边面板里那一版还带着勾，能直接补。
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
        // 任何一个演唱版本的 mp3 缺了都不算完整 —— 见 SongFiles::complete 的注释。
        const bool vocalsComplete = std::all_of(files.vocal.begin(), files.vocal.end(),
            [](bool v) { return v; });
        files.complete =
            files.haveCharts >= wantCharts && files.jacket && files.sidecar && vocalsComplete;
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
            // 镜像优先、unipjsk 兜底。同一个本地文件名，两个 URL 只是来源不同。
            add(audioUrl(song.vocals[index], song.id), audioPath(dir, song.vocals[index], song.id),
                audioUrlLegacy(song.vocals[index], song.id),
                audioPath(dir, song.vocals[index], song.id));
        }
    }
    if (request.jacket) {
        add(jacketUrl(song), jacketPath(dir, song), jacketUrlLegacy(song), jacketPath(dir, song));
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
                if (!ok) {
                    // 一行一个失败：URL + 原始错误。没有这一行时，"Win7 上整批
                    // 403" 到底是镜像给的还是 TLS 谈不下来根本分不清（403 是
                    // 换源兜底那条 URL 报的也很常见）。
                    note("[http] " + targetUrl + " -> " + error);
                    // 403 只提示一次：默认 UA 已是浏览器型、Accept 也恒带（2026-12-13），
                    // 再见到 403 多半是"用户自定义的 UA 不是浏览器型"，或者镜像又改了规则。
                    // 自救入口在设置里，用户不一定知道有它（2026-12-09 加自定义下载源时就为这个场景）。
                    if (error.rfind("HTTP 403", 0) == 0 && !gShowedSourceTip.exchange(true)) {
                        note("[tip] 403 = 镜像拒绝了请求。默认 UA 已是浏览器型、Accept 已内置；"
                             "若自定义过 User-Agent，请改成浏览器 UA 或留空。也可以换镜像："
                             "设置 → 数据来源与致谢 → 修改下载源…（或者用 --net-test 看是哪条挂了）");
                    }
                }
                if (!ok && error.rfind("HTTP ", 0) == 0) {
                    break;
                }
            }
        };
        fetch();
        // 第一次的错误先记下来：换源之后 error 会被覆盖，而"主地址为什么失败"
        // 才是排查的关键（2026-12-05：Win7 上主地址因 TLS 失败，日志只剩兜底那条
        // 老 unipjsk 地址的 403，看起来就像"换了源还是 403"）。
        const std::string primaryError = error;
        // 服务器给了 HTTP 状态就说明这个 URL 是死路，别重试，换 job 里那条备用
        // URL：404 = 这个镜像没有那个容器（2D MV 2026-12-03 从 .usm 换成 .mp4），
        // 403 = 被 unipjsk 的 UA 规则挡了（2026-12-09 查清：规则匹配
        // `CppSekaiDownloader` 这个 UA，见文件头「换源史」）。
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
                std::string reason = error.empty() ? std::string("download failed") : error;
                if (!primaryError.empty() && !fallbackUrl.empty() && primaryError != error) {
                    reason += "；另一个地址：" + primaryError;
                }
                gJobs[index].note = reason;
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
        "  chartdl.exe --net-test [<songId>]    try one score / jacket / BGM / MV\n"
        "                                      download and print what happened\n"
        "                                      (this is the Win7 '403 everywhere'\n"
        "                                      check - see README FAQ)\n"
        "  chartdl.exe --screenshot <png> [--screenshot-time <sec>]\n"
        "              [--dpi <96|120|144|192>]   force the layout scale (default:\n"
        "                                          the system DPI)\n"
        "              [--open-settings]         also open the settings window\n"
        "                                          (headless layout check)\n"
        "              [--open-sources]          same, for the 下载源 dialog\n"
        "                                          (headless layout check)\n"
        "              [--select <row>]          select a song row first (headless\n"
        "                                          check for the right-hand panel)\n"
        "              [--delete-selected]       press 删除文件 on that row, with no\n"
        "                                          confirmation box (deletes for real,\n"
        "                                          so point --out at a scratch dir)\n"
        "\n"
        "Source: charts / BGM / jackets from storage.sekai.best\n"
        "        (sekai-jp-assets / sekai-cn-assets); 2D MV from\n"
        "        storage.exmeaning.com. assets.unipjsk.com is only a fallback\n"
        "        now - it answers 403 to this tool's User-Agent.\n"
        "        All three roots are editable in 设置 → 修改下载源… (chartdl.json:\n"
        "        jpBase / cnBase / mvBase, empty = the defaults above).\n");
}

// `--net-test [<songId>]`：把谱面 / 曲绘 / BGM / MV 各试一遍，逐条打 URL + 结果。
//
// 存在的理由只有一个：**"同一个 exe，Win10 能下、Win7 全 403"** 这种问题没法靠
// 猜。这里把 TLS 协商结果（[http] tls protocols）和每条请求的原始错误（HTTP 状态
// 或 winhttp 错误码）一次打全，用户拷一行日志就能定位是 TLS、代理还是镜像本身。
int runNetTest(int songId)
{
    std::printf("[net] chartdl network self-test\n");
    const auto found = std::find_if(gSongs.begin(), gSongs.end(),
        [&](const Song& song) { return song.id == songId; });
    if (found == gSongs.end()) {
        std::printf("[net] unknown song id %d\n", songId);
        return 2;
    }
    const Song& song = *found;
    std::printf("[net] song %s (%d, %d vocal version(s))\n", id4(song.id).c_str(), song.id,
        static_cast<int>(song.vocals.size()));

    // 每条探测都带上"主源 + 兜底"两个地址：主源失败时把兜底也试一遍，这样
    // "只是 unipjsk 那条规则在挡"和"整个镜像都没了"在日志里一眼能分开。
    struct Probe
    {
        std::string primary;
        std::string fallback;
    };
    std::vector<Probe> probes;
    probes.push_back({chartUrl(song, "master"), chartUrlLegacy(song, "master")});
    probes.push_back({jacketUrl(song), jacketUrlLegacy(song)});
    if (!song.vocals.empty()) {
        probes.push_back({audioUrl(song.vocals.front(), song.id),
            audioUrlLegacy(song.vocals.front(), song.id)});
    }
    if (song.mvOriginal) {
        probes.push_back({mvUrl(song, false, ".mp4"), mvUrl(song, false, ".usm")});
    }

    const auto fetch = [](const std::string& url, std::size_t& bytes, std::string& error) {
        bytes = 0;
        return http::get(url,
            [&](const char* data, size_t len, long long, long long) {
                (void)data;
                bytes += len;
                return true;
            },
            error);
    };

    int failed = 0;
    for (const Probe& probe : probes) {
        std::string error;
        std::size_t bytes = 0;
        if (fetch(probe.primary, bytes, error)) {
            std::printf("[net] OK   %8zu B  %s\n", bytes, probe.primary.c_str());
            std::fflush(stdout);
            continue;
        }
        ++failed;
        std::printf("[net] FAIL          %s\n[net]      -> %s\n", probe.primary.c_str(),
            error.c_str());
        std::fflush(stdout);
        if (probe.fallback.empty()) {
            continue;
        }
        std::string fallbackError;
        std::size_t fallbackBytes = 0;
        if (fetch(probe.fallback, fallbackBytes, fallbackError)) {
            std::printf("[net] 兜底 OK %8zu B  %s\n", fallbackBytes, probe.fallback.c_str());
        } else {
            std::printf("[net] 兜底 FAIL      %s\n[net]      -> %s\n", probe.fallback.c_str(),
                fallbackError.c_str());
        }
        std::fflush(stdout);
    }
    std::printf("[net] %d ok, %d failed\n", static_cast<int>(probes.size()) - failed, failed);
    if (failed != 0) {
        std::printf("[net] 提示：\n"
                    "        主源也 403            -> storage.sekai.best 要求浏览器 UA + Accept 头\n"
                    "                                  （默认已内置；chartdl.json 里自定义过 UA 的话，\n"
                    "                                  改回浏览器型或留空）\n"
                    "        只有 unipjsk 那几条 403 -> 它的规则又在拦当前 UA（匹配\n"
                    "                                  CppSekaiDownloader 子串），不是镜像故障；\n"
                    "                                  主源 sekai.best 能用就没事\n"
                    "        403 且 TLS 那行没有 1.2  -> Win7 装 KB3140245（或打开\n"
                    "                                    DefaultSecureProtocols）后重启\n"
                    "        403 但 TLS 正常          -> 多半是系统代理在挡，\n"
                    "                                    试试 netsh winhttp reset proxy\n"
                    "        winhttp 12175 / 12157    -> TLS 握手被拒（同「TLS 没有 1.2」那条）\n"
                    "        换个镜像                 -> 设置 → 修改下载源…（自检和真实下载\n"
                    "                                    用同一套地址；也可以直接改 chartdl.json 的\n"
                    "                                    jpBase / cnBase / mvBase）\n");
    }
    std::fflush(stdout);
    return failed == 0 ? 0 : 1;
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
    constexpr int kIdSettings = 1015;
    constexpr int kIdMv = 1021;
    constexpr int kIdTrayIcon = 1016;
    constexpr int kIdAliasGroup = 1017;
    constexpr int kIdAliasList = 1018;
    // 下载内容 面板（整个面板就是一张带勾选的列表，见 layoutChildren）。
    constexpr int kIdDetailList = 1019;
    // Deletes the selected song's local files. Lives in the top button row with
    // the other song-selection actions (下载勾选的歌曲 / 全选 / 取消).
    constexpr int kIdDelete = 1020;

    // Settings window controls.
    constexpr int kIdSetCloseExit = 1200;
    constexpr int kIdSetCloseTray = 1201;
    constexpr int kIdSetNotify = 1202;
    constexpr int kIdSetMinTray = 1203;
    constexpr int kIdSetOk = 1204;
    constexpr int kIdSetCancel = 1205;
    constexpr int kIdSetThreads = 1207;
    constexpr int kIdSetSources = 1208;

    // 下载源窗口（2026-12-09）。1310 起：1300/1301 是托盘菜单的 id。
    constexpr int kIdSrcJp = 1310;
    constexpr int kIdSrcCn = 1311;
    constexpr int kIdSrcMv = 1312;
    constexpr int kIdSrcTest = 1313;
    constexpr int kIdSrcReset = 1314;
    constexpr int kIdSrcOk = 1315;
    constexpr int kIdSrcCancel = 1316;
    constexpr int kIdSrcStatus = 1317;
    constexpr int kIdSrcUa = 1318;
    // 「测试」跑在工作线程上（一个死镜像能把连接超时耗到十几秒），跑完用它回来。
    constexpr UINT kMsgSrcTested = WM_APP + 42;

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
    HWND gMvCombo = nullptr;
    // 0 = 不含 MV，1 = 原曲，2 = セカイ，3 = 两个（正好是 Request::mv 的位掩码）
    int gMvChoice = 0;
    HWND gSettingsButton = nullptr;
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

    // 下载内容 面板：**一张带勾选的列表**，和左边曲目表同一个套路
    // （LVS_REPORT + LVS_EX_CHECKBOXES）。
    //
    // 以前这里是"一堆真按钮叠在 group box 里 + 自己写的滚动容器"：滚轮要转两级
    // 消息才到得了自己的滚动代码，面板矮一点下面几行就被 group box 的边框切掉
    // （用户报的"好多选项被遮住"），高度还得靠 gDetailWantedHeight 反推着把面板
    // 撑大。改成 ListView 以后：行数再多也有原生滚动条和滚轮，面板高度只由分割
    // 条决定，代码也少了两百多行。
    //
    // 每一行对应"一个可以下的文件"，`gDetailRows` 与 ListView 的行一一对应：
    //   Diff   难度 0..4      Jacket 曲绘      Sidecar 元数据
    //   Vocal  演唱版本下标    Note 说明行（不可勾）
    struct DetailRow
    {
        enum Kind
        {
            Diff,
            Jacket,
            Sidecar,
            Vocal,
            Note
        };
        Kind kind = Diff;
        int index = 0;
        bool onDisk = false; // 已经在输出目录里
        bool available = true; // 这首歌真的有这一档（定数表说没有就 false）
        std::string label; // [detail] 日志里打的那份（headless 断言用）
        std::wstring text; // 第一列（内容）
        std::wstring file; // 第二列（写进输出目录的文件名）
    };
    HWND gDetailList = nullptr;
    std::vector<DetailRow> gDetailRows;
    // ListView 自己的"程序在改勾选"标志：ItemChanged 里要顶回不让勾的行。
    bool gSyncingDetail = false;
    // The 下载内容 group box (kept for the title row and the layout).
    HWND gDetailGroup = nullptr;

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
    constexpr int kColState = kColVersions + 1; // 已下载 / 缺 MV / 部分 / 空
    constexpr int kColumnCount = kColState + 1;

    const wchar_t* const kColumnTitles[kColumnCount] = {
        L"ID", L"曲名", L"读音", L"EASY", L"NORMAL", L"HARD", L"EXPERT", L"MASTER", L"演唱版本",
        // 这一列写的是**状态**，不是"有没有下载"：它还会显示「部分」「缺 MV」。
        // 标题原来叫「已下载」，配着一行「部分」看着自相矛盾（用户报过）。
        L"状态"};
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
    void layoutDetailRows(int songIndex);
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

    void fitDetailColumns();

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
        // Both sides are lists that scroll on their own now (2026-12-04: 下载内容
        // became a checkbox ListView, see gDetailList), so the split decides how
        // much each one shows and *nothing* has to grow to fit its content - the
        // panel used to be stretched by the measured row stack, which is exactly
        // how the two halves ended up fighting over the height.
        const int aliasFloor = dp(72);
        const int detailMin = dp(120);
        const int detailCap = std::max(detailMin, topHeight - band - aliasFloor);
        if (gDetailHeight < 0) {
            gDetailHeight = std::max(detailMin, topHeight * 55 / 100);
        }
        gDetailHeight = std::clamp(gDetailHeight, detailMin, detailCap);
        const int aliasY = topY + gDetailHeight + band;
        const int aliasH = std::max(dp(40), topHeight - gDetailHeight - band);

        SetWindowPos(GetDlgItem(hwnd, kIdDetailGroup), nullptr, panelX, topY, panelW,
            gDetailHeight, SWP_NOZORDER);
        // 下载内容 list: a child of the group box, so its position is in the
        // box's *client* coordinates (the box is already at panelX/topY), and it
        // covers the box minus the frame + the caption row on top.
        SetWindowPos(gDetailList, nullptr, dp(10), dp(22),
            std::max(dp(40), panelW - dp(20)), std::max(dp(24), gDetailHeight - dp(32)),
            SWP_NOZORDER);
        // Column widths are fitted by fitDetailColumns(), after the rows are in:
        // they have to match the list's *client* width, which changes when a
        // vertical scrollbar appears. Hard-coding them here left a horizontal
        // scrollbar as soon as the list had more rows than it could show.
        fitDetailColumns();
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

        // The list was already resized above; the rows inside it (and their
        // checks) belong to updateDetailPanel(), which runs on every selection
        // change. Nothing has to be re-measured here any more - a ListView keeps
        // its own scrollbar, so a splitter drag cannot clip a row. Only the
        // caption above the list still has to follow the box's width.
        layoutDetailRows(gDetailSong);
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
    HWND gSetThreads = nullptr;
    HFONT gSetFont = nullptr;
    // 定义在 settingsProc 之后，这里先声明（「修改下载源…」按钮要调它）。
    void openSourcesWindow(HWND owner);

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
                // 只剩三行（气泡 / 托盘 / 并发数）：「批量下载全部演唱版本」那个开关
                // 2026-12-04 删掉了 —— 批量下载现在**总是**把每一版都拉下来，
                // 少一版就报「部分」，没有"要不要全版本"这个问题可问了。
                const int group2H = dp(102);
                // The credits band. Everything this program downloads comes off
                // third-party mirrors, so say who they are instead of leaving
                // the source buried in CHARTS.md only. 2026-12-09: 这一组底下多了
                // 一颗「修改下载源…」—— 镜像搬家 / 被封时的唯一自救入口（见
                // sourcesProc），所以组高从 118 抬到 152。
                const int group3Y = group2Y + group2H + dp(12);
                const int group3H = dp(152);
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
                create(L"STATIC", L"并发连接数", SS_LEFT, -1, left + dp(14),
                    group2Y + dp(74), dp(90), dp(20));
                gSetThreads = create(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL, kIdSetThreads,
                    left + dp(108), group2Y + dp(70), dp(90), dp(200));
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
                credit(0, L"谱面：sekai.best（storage.sekai.best）");
                credit(1, L"BGM/曲绘：sekai.best（unipjsk 兜底）");
                credit(2, L"2D MV：exmeaning（storage.exmeaning.com）");
                credit(3, L"感谢以上镜像站，以及 sekai-world 的 master 镜像。");
                // 自定义源：镜像搬家 / 按 UA 封了本工具时，玩家自己能换（2026-12-09）。
                create(L"BUTTON", L"修改下载源…", BS_PUSHBUTTON, kIdSetSources, left + dp(14),
                    group3Y + dp(114), dp(180), dp(28));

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
                if (id == kIdSetSources) {
                    openSourcesWindow(hwnd);
                    return 0;
                }
                if (id == kIdSetOk) {
                    gDlSettings.closeAction =
                        SendMessageW(gSetCloseTray, BM_GETCHECK, 0, 0) == BST_CHECKED ? 1 : 0;
                    gDlSettings.notifyOnDone =
                        SendMessageW(gSetNotify, BM_GETCHECK, 0, 0) == BST_CHECKED;
                    gDlSettings.minimizeToTray =
                        SendMessageW(gSetMinTray, BM_GETCHECK, 0, 0) == BST_CHECKED;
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

    // -----------------------------------------------------------------------
    // 下载源窗口（2026-12-09）
    //
    // 为什么要单独一个窗口，而不是塞进设置窗：设置窗已经 414dp 高、还没有滚动条，
    // 高 DPI 下再长两行就可能顶出 768 的屏幕；这里也正好多出空间放四个输入框和「测试」。
    //
    // 语义：编辑框里显示**当前生效**的地址；和默认值一样时确定后存成空
    // （= 继续跟随默认），所以以后我们换默认镜像，没动过这一项的玩家自动跟上。
    // 空的（或清空后再确定的）= 默认。只换根，路径形状由镜像自己的目录约定决定。
    //
    // 模态方式与设置窗一致：禁用 owner，关窗时用 GetWindow(GW_OWNER) 放开 ——
    // GetParent() 对"有 owner 的顶层窗口"返回 0，这个坑 settingsProc 里踩过。
    // -----------------------------------------------------------------------
    HWND gSourcesWindow = nullptr;
    HWND gSrcJp = nullptr;
    HWND gSrcCn = nullptr;
    HWND gSrcMv = nullptr;
    HWND gSrcUa = nullptr;
    HWND gSrcStatus = nullptr;
    std::mutex gSrcTestMutex;
    std::wstring gSrcTestResult;
    std::atomic<bool> gSrcTesting{false};

    std::wstring readEditText(HWND edit)
    {
        const int length = GetWindowTextLengthW(edit);
        std::wstring text(static_cast<std::size_t>(length) + 1, L'\0');
        const int copied = GetWindowTextW(edit, text.data(), length + 1);
        text.resize(static_cast<std::size_t>(std::clamp(copied, 0, length)));
        return text;
    }

    // 下载源能不能用：拉一个已知存在的小文件，返回给人看的一行
    // （成功带字节数，失败带原始错误，比如 HTTP 403 / winhttp 12175）。
    std::wstring probeSource(const std::string& base, const std::string& path)
    {
        std::string error;
        std::size_t bytes = 0;
        const bool ok = http::get(base + path,
            [&](const char* data, size_t len, long long, long long) {
                (void)data;
                bytes += len;
                return true;
            },
            error);
        return ok ? L"OK " + std::to_wstring(bytes) + L" B" : widen(error);
    }

    // 「测试」跑在工作线程：一个已经死掉的镜像能把连接超时耗到十几秒，卡住 UI 不行。
    // 结果写到 gSrcTestResult，再 PostMessage 回来（跨线程不碰控件）。
    void startSourceTest(HWND hwnd)
    {
        if (gSrcTesting.exchange(true)) {
            return;
        }
        EnableWindow(GetDlgItem(hwnd, kIdSrcTest), FALSE);
        SetWindowTextW(gSrcStatus, L"测试中…（每个源拉一个已知文件）");
        // 用编辑框里**现在**的文字，不必先按确定。
        const std::string jp = normalizeBase(toUtf8(readEditText(gSrcJp)), kDefaultJpBase);
        const std::string cn = normalizeBase(toUtf8(readEditText(gSrcCn)), kDefaultCnBase);
        const std::string mv = normalizeBase(toUtf8(readEditText(gSrcMv)), kDefaultMvBase);
        std::thread([hwnd, jp, cn, mv] {
            std::wstring report = L"日服 " + probeSource(jp, "/music/music_score/0138_01/master.txt");
            report += L" ／ 国服 " + probeSource(cn, "/music/music_score/11017_01/master.txt");
            report += L"\nMV " + probeSource(mv, "/background/default/default.png");
            {
                std::lock_guard<std::mutex> lock(gSrcTestMutex);
                gSrcTestResult = std::move(report);
            }
            PostMessageW(hwnd, kMsgSrcTested, 0, 0);
        }).detach();
    }

    // 编辑框 -> 要存的值。空 = 默认；和默认一致也存空（继续跟随默认）；
    // 不是 http(s):// 开头 -> bad = true，界面提示，不写盘。
    std::string takeBase(const std::wstring& raw, const char* fallback, bool& bad)
    {
        const std::string text = toUtf8(raw);
        if (text.find_first_not_of(" \t\r\n") == std::string::npos) {
            return {};
        }
        const std::string value = normalizeBase(text, "");
        if (value.empty()) {
            bad = true;
            return {};
        }
        return value == fallback ? std::string() : value;
    }

    // UA：只 trim（它不需要是 URL）；空 = 默认，和默认一样也存空。
    std::string takeAgent(const std::wstring& raw)
    {
        const std::string text = toUtf8(raw);
        const std::size_t begin = text.find_first_not_of(" \t\r\n");
        if (begin == std::string::npos) {
            return {};
        }
        const std::size_t end = text.find_last_not_of(" \t\r\n");
        const std::string value = text.substr(begin, end - begin + 1);
        return value == kDefaultUserAgent ? std::string() : value;
    }

    LRESULT CALLBACK sourcesProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
    {
        switch (message) {
            case WM_CREATE: {
                auto create = [&](const wchar_t* cls, const wchar_t* text, DWORD style, int id,
                                  int x, int y, int w, int h) {
                    HWND control = CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | style, x, y,
                        w, h, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), nullptr, nullptr);
                    SendMessageW(control, WM_SETFONT,
                        reinterpret_cast<WPARAM>(gSetFont != nullptr ? gSetFont : gFont), TRUE);
                    return control;
                };
                const int left = dp(20);
                const int width = dp(480);
                const int groupY = dp(16);
                const int groupH = dp(196);
                create(L"BUTTON", L"下载源 / User-Agent", BS_GROUPBOX, -1, left, groupY, width, groupH);
                auto row = [&](int index, const wchar_t* label, int id, const std::string& value) {
                    create(L"STATIC", label, SS_LEFT, -1, left + dp(14),
                        groupY + dp(26) + index * dp(30), dp(70), dp(20));
                    return create(L"EDIT", widen(value).c_str(), WS_BORDER | ES_LEFT | ES_AUTOHSCROLL,
                        id, left + dp(90), groupY + dp(22) + index * dp(30), width - dp(104), dp(24));
                };
                gSrcJp = row(0, L"日服镜像", kIdSrcJp, gBases.jp);
                gSrcCn = row(1, L"国服镜像", kIdSrcCn, gBases.cn);
                gSrcMv = row(2, L"2D MV 根", kIdSrcMv, gBases.mv);
                gSrcUa = row(3, L"User-Agent", kIdSrcUa, gHttpUserAgent);
                gSrcStatus = create(L"STATIC", L"", SS_LEFT, kIdSrcStatus, left + dp(14),
                    groupY + dp(154), width - dp(28), dp(34));

                const int buttonY = groupY + groupH + dp(14);
                create(L"BUTTON", L"测试", BS_PUSHBUTTON, kIdSrcTest, left, buttonY, dp(96), dp(30));
                create(L"BUTTON", L"恢复默认", BS_PUSHBUTTON, kIdSrcReset, left + dp(104), buttonY,
                    dp(110), dp(30));
                create(L"BUTTON", L"确定", BS_DEFPUSHBUTTON, kIdSrcOk, left + width - dp(210),
                    buttonY, dp(100), dp(30));
                create(L"BUTTON", L"取消", BS_PUSHBUTTON, kIdSrcCancel, left + width - dp(104),
                    buttonY, dp(104), dp(30));
                RECT want{0, 0, dp(520), buttonY + dp(30) + dp(16)};
                const DWORD style = static_cast<DWORD>(GetWindowLongPtrW(hwnd, GWL_STYLE));
                AdjustWindowRectEx(&want, style, FALSE,
                    static_cast<DWORD>(GetWindowLongPtrW(hwnd, GWL_EXSTYLE)));
                SetWindowPos(hwnd, nullptr, 0, 0, want.right - want.left, want.bottom - want.top,
                    SWP_NOMOVE | SWP_NOZORDER);
                return 0;
            }
            case WM_COMMAND: {
                const int id = LOWORD(wParam);
                if (id == kIdSrcTest) {
                    startSourceTest(hwnd);
                    return 0;
                }
                if (id == kIdSrcReset) {
                    // 恢复默认 = 把默认地址填回编辑框；确定时它们与默认一致，会存成空。
                    SetWindowTextW(gSrcJp, widen(kDefaultJpBase).c_str());
                    SetWindowTextW(gSrcCn, widen(kDefaultCnBase).c_str());
                    SetWindowTextW(gSrcMv, widen(kDefaultMvBase).c_str());
                    SetWindowTextW(gSrcUa, widen(kDefaultUserAgent).c_str());
                    return 0;
                }
                if (id == kIdSrcOk) {
                    bool bad = false;
                    const std::string jp = takeBase(readEditText(gSrcJp), kDefaultJpBase, bad);
                    const std::string cn = takeBase(readEditText(gSrcCn), kDefaultCnBase, bad);
                    const std::string mv = takeBase(readEditText(gSrcMv), kDefaultMvBase, bad);
                    if (bad) {
                        MessageBoxW(hwnd,
                            L"地址要以 http:// 或 https:// 开头。\n留空 = 用默认镜像。",
                            L"下载源", MB_OK | MB_ICONWARNING);
                        SetForegroundWindow(hwnd);
                        return 0;
                    }
                    gDlSettings.jpBase = jp;
                    gDlSettings.cnBase = cn;
                    gDlSettings.mvBase = mv;
                    gDlSettings.userAgent = takeAgent(readEditText(gSrcUa));
                    applySources(gDlSettings);
                    saveDlSettings(gDlSettings);
                    logLine("[cfg] sources saved jp=" + gBases.jp + " cn=" + gBases.cn
                        + " mv=" + gBases.mv + " ua=" + gHttpUserAgent);
                    DestroyWindow(hwnd);
                    return 0;
                }
                if (id == kIdSrcCancel || id == IDCANCEL) {
                    DestroyWindow(hwnd);
                    return 0;
                }
                return 0;
            }
            case kMsgSrcTested: {
                std::wstring report;
                {
                    std::lock_guard<std::mutex> lock(gSrcTestMutex);
                    report = gSrcTestResult;
                }
                gSrcTesting.store(false);
                SetWindowTextW(gSrcStatus, report.c_str());
                EnableWindow(GetDlgItem(hwnd, kIdSrcTest), TRUE);
                logLine("[cfg] source test " + toUtf8(report));
                return 0;
            }
            case WM_CLOSE:
                DestroyWindow(hwnd);
                return 0;
            case WM_DESTROY:
                if (HWND owner = GetWindow(hwnd, GW_OWNER)) {
                    EnableWindow(owner, TRUE);
                    SetForegroundWindow(owner);
                }
                gSourcesWindow = nullptr;
                gSrcJp = gSrcCn = gSrcMv = gSrcUa = gSrcStatus = nullptr;
                // 测试线程可能还在跑：放开标记，让下一次打开能再点（它 PostMessage 的
                // 是已经销毁的那个 HWND，Windows 不会把它投给新窗口）。
                gSrcTesting.store(false);
                return 0;
            default:
                break;
        }
        return DefWindowProcW(hwnd, message, wParam, lParam);
    }

    void openSourcesWindow(HWND owner)
    {
        if (gSourcesWindow != nullptr) {
            showMainWindow(gSourcesWindow);
            return;
        }
        RECT ownerRect{};
        GetWindowRect(owner, &ownerRect);
        gSourcesWindow = CreateWindowExW(WS_EX_DLGMODALFRAME, L"CppSekaiChartDlSources",
            L"下载源", WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
            ownerRect.left + dp(40), ownerRect.top + dp(40), dp(520), dp(300), owner, nullptr,
            GetModuleHandleW(nullptr), nullptr);
        if (gSourcesWindow == nullptr) {
            return;
        }
        EnableWindow(owner, FALSE);
        ShowWindow(gSourcesWindow, SW_SHOW);
        SetForegroundWindow(gSourcesWindow);
    }

    void updateDetailPanel(int songIndex);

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
                // 面板内容 = 一张带勾选的列表（原生的滚动条 + 滚轮，行再多也不会
                // 被 group box 的边框切掉）。标题那一行还是 group box 上的静态文本，
                // 列表从它下面开始。
                const auto createInBox = [&](const wchar_t* cls, const wchar_t* text, DWORD style,
                                             int id) {
                    HWND control = CreateWindowExW(0, cls, text,
                        WS_CHILD | WS_CLIPSIBLINGS | style, 0, 0, 10, 10, gDetailGroup,
                        reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), nullptr, nullptr);
                    SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(gFont), TRUE);
                    return control;
                };
                gDetailTitle = createInBox(L"STATIC", L"（在左边选一首歌）", SS_LEFT, kIdDetailTitle);
                gDetailList = CreateWindowExW(WS_EX_CLIENTEDGE, WC_LISTVIEWW, L"",
                    WS_CHILD | WS_VISIBLE | LVS_REPORT | LVS_SINGLESEL | LVS_NOCOLUMNHEADER
                        | LVS_SHOWSELALWAYS | LVS_NOSORTHEADER,
                    0, 0, 10, 10, gDetailGroup,
                    reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdDetailList)), nullptr, nullptr);
                SendMessageW(gDetailList, WM_SETFONT, reinterpret_cast<WPARAM>(gFont), TRUE);
                ListView_SetExtendedListViewStyle(gDetailList,
                    LVS_EX_FULLROWSELECT | LVS_EX_CHECKBOXES | LVS_EX_DOUBLEBUFFER);
                {
                    // 两列，和左边曲目表一个风格：内容 / 目标文件名。文件名写出来是
                    // 故意的 —— "这一项下下来叫什么"以前只能靠猜。
                    LVCOLUMNW column{};
                    column.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM;
                    column.pszText = const_cast<wchar_t*>(L"内容");
                    column.cx = dp(200);
                    column.iSubItem = 0;
                    ListView_InsertColumn(gDetailList, 0, &column);
                    column.pszText = const_cast<wchar_t*>(L"文件");
                    column.cx = dp(120);
                    column.iSubItem = 1;
                    ListView_InsertColumn(gDetailList, 1, &column);
                }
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
                            updateDetailPanel(gDetailSong);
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
                    // 两套请求：
                    //   request       —— 批量下载的默认值：五档难度 + 曲绘 + 元数据
                    //                    + **全部演唱版本**（每首歌自己填）。
                    //   detailRequest —— 只有「下载内容」面板里那首歌用它，按面板上
                    //                    的勾选来。
                    Request request;
                    request.diffs[0] = request.diffs[1] = request.diffs[2] = request.diffs[3]
                        = request.diffs[4] = true;
                    request.jacket = true;
                    request.sidecar = true;
                    request.mv = std::clamp(ComboBox_GetCurSel(gMvCombo), 0, 3);
                    gMvChoice = request.mv;

                    Request detailRequest;
                    detailRequest.mv = request.mv;
                    for (int i = 0; i < static_cast<int>(gDetailRows.size()); ++i) {
                        if (ListView_GetCheckState(gDetailList, i) == 0) {
                            continue;
                        }
                        const DetailRow& row = gDetailRows[static_cast<std::size_t>(i)];
                        switch (row.kind) {
                            case DetailRow::Diff:
                                detailRequest.diffs[std::clamp(row.index, 0, 4)] = true;
                                break;
                            case DetailRow::Jacket:
                                detailRequest.jacket = true;
                                break;
                            case DetailRow::Sidecar:
                                detailRequest.sidecar = true;
                                break;
                            case DetailRow::Vocal:
                                detailRequest.vocalIndexes.push_back(static_cast<std::size_t>(row.index));
                                break;
                            case DetailRow::Note:
                                break;
                        }
                    }
                    const auto selectsSomething = [](const Request& r) {
                        if (r.jacket || r.sidecar || r.mv != 0 || !r.vocalIndexes.empty()) {
                            return true;
                        }
                        return r.diffs[0] || r.diffs[1] || r.diffs[2] || r.diffs[3] || r.diffs[4];
                    };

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
                    int skippedEmpty = 0;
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
                        // 面板里那首歌按面板的勾选；其余歌曲按默认值 —— 五档难度、
                        // 曲绘、元数据，以及**每一个演唱版本**（2026-12-04 起：以前
                        // 只下默认版本，结果只下了一版就报"已下载完整"，用户没法补齐）。
                        Request songRequest = (songIndex == gDetailSong && !gDetailRows.empty())
                            ? detailRequest
                            : request;
                        if (songIndex != gDetailSong || gDetailRows.empty()) {
                            songRequest.vocalIndexes.clear();
                            for (std::size_t v = 0; v < song.vocals.size(); ++v) {
                                songRequest.vocalIndexes.push_back(v);
                            }
                        }
                        if (!selectsSomething(songRequest)) {
                            ++skippedEmpty;
                            continue; // 面板里这首歌一个勾都没有
                        }
                        queueSong(song, songRequest, fs::path(gOutDir), false);
                        ++queued;
                    }
                    if (queued == 0) {
                        const wchar_t* message = L"没有勾选任何歌曲。";
                        if (skippedEmpty > 0) {
                            message = L"勾选的歌曲里没有要下载的内容 ——\n"
                                      L"右侧「下载内容」一个勾都没有，MV 也是「无MV」。";
                        } else if (skippedDone > 0) {
                            message = L"所有歌曲已下载完成。";
                        }
                        MessageBoxW(hwnd, message, L"CppSekai 谱面下载器",
                            MB_OK | MB_ICONINFORMATION);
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
                    if (skippedEmpty > 0) {
                        appendLog("[skip] " + std::to_string(skippedEmpty) + " 首没有勾任何内容，已跳过");
                    }
                    return 0;
                }
                if (id == kIdSearch && HIWORD(wParam) == EN_CHANGE) {
                    rebuildList(windowText(gSearch));
                    return 0;
                }
                if (id == kIdMv && HIWORD(wParam) == CBN_SELCHANGE) {
                    const int picked = std::clamp(ComboBox_GetCurSel(gMvCombo), 0, 3);
                    if (gMvChoice == 0 && picked != 0) {
                        const std::wstring question =
                            L"要下载 MV 吗？\n\n"
                            L"MV 下载链路的连接并不稳定且速度极慢，根据用户报告，下载单个 MV 都有可能花费数十分钟时间！";
                        if (MessageBoxW(hwnd, question.c_str(), L"CppSekai 谱面下载器",
                                MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES) {
                            gMvChoice = 0;
                            ComboBox_SetCurSel(gMvCombo, 0);
                            rebuildList(windowText(gSearch));
                            setStatus("已保持无MV");
                            return 0;
                        }
                    }
                    // The MV dropdown changes what "done" means for every row
                    // (see songIsDone): switching to 原曲/セカイ MV has to unlock
                    // the songs whose charts are on disk but whose MV is not.
                    // Without this the list kept the state from the *previous*
                    // selection, which is why "add the MV to songs I already
                    // downloaded" was impossible - every row looked complete,
                    // greyed out, and refused its tick.
                    gMvChoice = picked;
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
                    updateDetailPanel(gDetailSong);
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
                if (header->idFrom == kIdDetailList && header->hwndFrom == gDetailList) {
                    if (header->code == LVN_ITEMCHANGED) {
                        if (gSyncingDetail) {
                            return 0;
                        }
                        // 已经在磁盘上的行、以及这首歌根本没有的难度：勾不上。
                        // 点一下就把勾顶回去，并在状态栏说明原因 —— 以前这些行是
                        // "禁用 + 不勾"的真按钮，改成 ListView 后没有逐行禁用的
                        // 能力，用顶回去达到同样效果。
                        const auto* change = reinterpret_cast<NMLISTVIEW*>(lParam);
                        if ((change->uChanged & LVIF_STATE) != 0
                            && (change->uNewState & LVIS_STATEIMAGEMASK) != 0) {
                            const int row = change->iItem;
                            if (row >= 0 && row < static_cast<int>(gDetailRows.size())
                                && ListView_GetCheckState(gDetailList, row) != 0) {
                                const DetailRow& detail = gDetailRows[static_cast<std::size_t>(row)];
                                if (detail.kind == DetailRow::Note) {
                                    gSyncingDetail = true;
                                    ListView_SetCheckState(gDetailList, row, FALSE);
                                    gSyncingDetail = false;
                                    setStatus("这一行不是可下载的文件");
                                } else if (detail.onDisk) {
                                    gSyncingDetail = true;
                                    ListView_SetCheckState(gDetailList, row, FALSE);
                                    gSyncingDetail = false;
                                    setStatus("这一项已经在输出目录里了");
                                } else if (!detail.available) {
                                    gSyncingDetail = true;
                                    ListView_SetCheckState(gDetailList, row, FALSE);
                                    gSyncingDetail = false;
                                    setStatus("这首歌没有这一档");
                                }
                            }
                        }
                    }
                    return 0;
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
                    // A run just finished: the panel's 已下载 / 勾不上 states are
                    // stale until it is rebuilt (previously it only refreshed when
                    // the player picked the song again).
                    updateDetailPanel(gDetailSong);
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
    // Two columns: the label, and the file it writes. Measured from the list's
    // own client rect so a vertical scrollbar (about 17px) never pushes the
    // second column out of view and no horizontal scrollbar appears.
    void fitDetailColumns()
    {
        RECT client{};
        GetClientRect(gDetailList, &client);
        const int listW = std::max(static_cast<int>(client.right), dp(120));
        const int labelW = std::clamp(static_cast<int>(listW * 0.60f), dp(80),
            std::max(dp(80), listW - dp(70)));
        ListView_SetColumnWidth(gDetailList, 0, labelW);
        ListView_SetColumnWidth(gDetailList, 1, std::max(dp(50), listW - labelW));
    }

    // -----------------------------------------------------------------------
    // 下载内容 面板：重建列表
    //
    // 一行 = 一个可以下的文件：五档难度 / 曲绘 / 元数据 / 每个演唱版本。
    // **勾上 = 这次要下**。已经在磁盘上的行（以及这首歌根本没有的难度）勾不上：
    // 用户去点它，LVN_ITEMCHANGED 里会把勾顶回去（和左边曲目表"已下载的行不许勾"
    // 同一个做法），同时状态栏给一句原因。
    //
    // 面板以前是"一堆叠起来的按钮 + 自己写的滚动"，用户报的是"好多选项被遮住"
    // （没有滚动条）。现在 ListView 自带滚动条 + 滚轮，行数多少都不影响可见性。
    // -----------------------------------------------------------------------
    void updateDetailPanel(int songIndex)
    {
        gDetailSong = songIndex;
        gDetailRows.clear();
        gSyncingDetail = true;
        ListView_DeleteAllItems(gDetailList);
        const auto addRow = [&](DetailRow row, bool checked) {
            const int index = static_cast<int>(gDetailRows.size());
            gDetailRows.push_back(std::move(row));
            LVITEMW item{};
            item.mask = LVIF_TEXT;
            item.iItem = index;
            item.pszText = const_cast<wchar_t*>(gDetailRows.back().text.c_str());
            ListView_InsertItem(gDetailList, &item);
            ListView_SetItemText(gDetailList, index, 1,
                const_cast<wchar_t*>(gDetailRows.back().file.c_str()));
            ListView_SetCheckState(gDetailList, index, checked ? TRUE : FALSE);
        };

        if (songIndex < 0 || songIndex >= static_cast<int>(gSongs.size())) {
            SetWindowTextW(gDetailTitle, L"（在左边选一首歌）");
            gSyncingDetail = false;
            return;
        }
        const Song& song = gSongs[static_cast<std::size_t>(songIndex)];
        const SongFiles files = static_cast<std::size_t>(songIndex) < gFiles.size()
            ? gFiles[static_cast<std::size_t>(songIndex)]
            : SongFiles{};
        const std::wstring title = L"#" + std::to_wstring(song.id) + L"  " + widen(song.title);
        SetWindowTextW(gDetailTitle, title.c_str());

        // 日志：无头自检（.workbuddy/tools/chartdl_detail_check.py）和用户报"为什么
        // 说已下载完整"时都靠这一行。`勾` / `-` = 能不能勾，`有` / `无` = 磁盘上有没有。
        std::string log = "[detail] " + id4(song.id) + ":";

        for (int d = 0; d < 5; ++d) {
            const int level = song.levels[static_cast<std::size_t>(d)];
            // "这首歌有没有这一档"只在定数表认识这首歌时等于 `level > 0`。表里没有
            // 这首歌（国服独占 / 比表新的歌）时五档全是 0，那时候一律当成"有"——
            // 详见 design-notes/chartdl.md（2026-09-20 的"五个难度全灰"）。
            const bool available = !song.levelsKnown || level > 0;
            const bool onDisk = files.chart[d];
            DetailRow row;
            row.kind = DetailRow::Diff;
            row.index = d;
            row.onDisk = onDisk;
            row.available = available;
            std::wstring text = widen(kDiffNames[d]);
            std::string state;
            if (!available) {
                text += L"  （没有这一档）";
                state = "none";
            } else if (level > 0) {
                text += L"  Lv." + std::to_wstring(level);
                state = "Lv" + std::to_string(level);
            } else {
                state = "-"; // 表里没这首歌的定数：能下，但没数字可显示
            }
            if (onDisk) {
                text += L"   已下载";
                state += "/have";
            }
            const std::string logText = std::string(kDiffNames[d]) + "=" + state;
            row.text = text;
            row.file = widen(id4(song.id) + "_" + kDiffNames[d] + ".sus");
            row.label = logText;
            log += " " + logText;
            addRow(std::move(row), available && !onDisk);
        }

        {
            DetailRow row;
            row.kind = DetailRow::Jacket;
            row.onDisk = files.jacket;
            row.text = files.jacket ? L"曲绘   已下载" : L"曲绘";
            row.file = widen(id4(song.id) + ".png");
            row.label = files.jacket ? "jacket=have" : "jacket";
            log += " " + row.label;
            const bool check = !files.jacket;
            addRow(std::move(row), check);
        }
        {
            DetailRow row;
            row.kind = DetailRow::Sidecar;
            row.onDisk = files.sidecar;
            row.text = files.sidecar ? L"元数据   已下载" : L"元数据";
            row.file = widen(id4(song.id) + ".json");
            row.label = files.sidecar ? "sidecar=have" : "sidecar";
            log += " " + row.label;
            const bool check = !files.sidecar;
            addRow(std::move(row), check);
        }

        if (song.vocals.empty()) {
            DetailRow row;
            row.kind = DetailRow::Note;
            row.available = false;
            row.text = L"（这首歌没有演唱版本数据）";
            row.label = "vocals=none";
            log += " vocals=none";
            addRow(std::move(row), false);
        } else {
            for (std::size_t v = 0; v < song.vocals.size(); ++v) {
                const VocalVersion& version = song.vocals[v];
                const bool onDisk = v < files.vocal.size() && files.vocal[v];
                DetailRow row;
                row.kind = DetailRow::Vocal;
                row.index = static_cast<int>(v);
                row.onDisk = onDisk;
                const std::string asset =
                    version.asset.empty() ? id4(song.id) + "_01" : version.asset;
                row.label = asset + (onDisk ? "=have" : "");
                std::wstring text = L"♪ " + widen(version.caption.empty() ? version.type
                                                                          : version.caption);
                if (!version.singers.empty()) {
                    text += L"  " + widen(version.singers);
                }
                if (onDisk) {
                    text += L"   已下载";
                }
                row.text = text;
                row.file = widen(asset + ".mp3");
                log += " " + row.label;
                const bool check = !onDisk;
                addRow(std::move(row), check);
            }
        }
        gSyncingDetail = false;
        fitDetailColumns();
        log += "  (" + std::to_string(gDetailRows.size()) + " rows)";
        // note() 而不是 logLine(): 这份是给无头自检和报障的人看的（每换一次选中
        // 就一行），不该把界面上那个日志框刷满。
        note(log);
        // 换歌回到第一行：否则上一首滚到第 8 行，这一首只剩 3 行时列表是空的。
        ListView_EnsureVisible(gDetailList, 0, FALSE);
        updateDeleteButton();
    }

    // Only the group box's title row is positioned here now - the list itself is
    // placed by layoutChildren() (it fills the box whatever the split is).
    void layoutDetailRows(int songIndex)
    {
        (void)songIndex;
        if (gDetailGroup == nullptr || gDetailTitle == nullptr) {
            return;
        }
        RECT panel{};
        GetClientRect(gDetailGroup, &panel);
        SetWindowPos(gDetailTitle, nullptr, dp(14), dp(18), std::max(dp(40),
                         static_cast<int>(panel.right) - dp(28)), dp(18),
            SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW);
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
        bool deleteSelection = false, bool openSourcesAtStart = false)
    {
        gOutDir = outDir.native();
        loadDlSettings(gDlSettings);
        applySources(gDlSettings);
        note("[cfg] sources jp=" + gBases.jp + " cn=" + gBases.cn + " mv=" + gBases.mv + " ua=" + gHttpUserAgent);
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
        // 下载源窗口（2026-12-09），同样的理由。
        {
            WNDCLASSEXW sourcesClass{};
            sourcesClass.cbSize = sizeof(sourcesClass);
            sourcesClass.lpfnWndProc = sourcesProc;
            sourcesClass.hInstance = GetModuleHandleW(nullptr);
            sourcesClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
            sourcesClass.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
            sourcesClass.lpszClassName = L"CppSekaiChartDlSources";
            sourcesClass.hIcon = appIcon();
            RegisterClassExW(&sourcesClass);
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
        // Headless check hook: drive the 下载内容 list's scroll, which is
        // otherwise only reachable with the wheel. Positive = down. Reported in
        // the log so a check can assert the list really moved instead of trusting
        // the PNG. (The list owns scrolling now: LVM_SCROLL by `notches × row
        // height`, so the numbers stay in the same units as before.)
        if (scrollNotches != 0) {
            const int before = ListView_GetTopIndex(gDetailList);
            const int step = dp(24);
            // LVM_SCROLL: positive dy scrolls the *content* up (= down the list).
            const int dy = (scrollNotches > 0 ? 1 : -1) * step * std::abs(scrollNotches);
            ListView_Scroll(gDetailList, 0, dy);
            note("[detail] scroll top " + std::to_string(before) + " -> "
                + std::to_string(ListView_GetTopIndex(gDetailList)) + " / "
                + std::to_string(ListView_GetItemCount(gDetailList)) + " rows, list "
                + std::to_string(gDetailHeight) + "px");
        }
        if (openSettingsAtStart) {
            openSettingsWindow(hwnd);
        }
        if (openSourcesAtStart) {
            // --open-sources 无头检查用：设置窗里那颗按钮也是这条路径，但直接开
            // 省得模拟一次点击（无头截图没有输入注入）。
            if (gSettingsWindow == nullptr) {
                openSettingsWindow(hwnd);
            }
            if (gSettingsWindow != nullptr) {
                openSourcesWindow(gSettingsWindow);
            }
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
                // 打开着哪个对话框就拍哪个：--open-sources 拍下载源窗，
                // --open-settings 拍设置窗，否则拍主窗口。
                HWND target = hwnd;
                if (gSourcesWindow != nullptr) {
                    target = gSourcesWindow;
                } else if (openSettingsAtStart && gSettingsWindow != nullptr) {
                    target = gSettingsWindow;
                }
                saveWindowPng(target, screenshotPath);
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
    // --net-test [<songId>]: 网络自检（TLS / 代理 / 镜像），见 runNetTest()。
    bool netTest = false;
    int netTestSong = 0;
    std::string screenshotPath;
    double screenshotTime = 1.0;
    bool openSettingsAtStart = false;
    bool openSourcesAtStart = false;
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
        } else if (arg == "--open-sources") {
            // 同上，拍那张「下载源」对话框（2026-12-09 加的）。
            openSourcesAtStart = true;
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
        } else if (arg == "--net-test") {
            // 网络自检：只发四个请求（谱面 / 曲绘 / BGM / MV），逐条打结果。
            // 有可选歌 id（默认 138 = KING，五档都有）。
            netTest = true;
            if (i + 1 < argc && argv[i + 1][0] != '-') {
                netTestSong = std::atoi(argv[++i]);
            }
        } else if (arg == "--help" || arg == "-h") {
            printUsage();
            return 0;
        }
    }

    loadData();
    // 下载源（2026-12-09）：**所有模式都要走用户配好的源** —— 尤其是 --net-test，
    // 它就是在 GUI 之外排查问题用的，如果它跑默认地址、真实下载跑自定义地址，
    // "自检一切正常但下不动"会变成新的假象。必须在 netTest 那条 return 之前。
    // GUI 那条路在 runGui 里会再读一次同一个文件，读多一次没有副作用。
    {
        DlSettings cliSettings;
        loadDlSettings(cliSettings);
        applySources(cliSettings);
        // --list 的输出是给脚本 / 管道吃的（CLI.md 里的筛选就是 grep 它），不往里掺行；
        // 只有真要发请求的模式才打这一行。GUI 那边由 runGui 自己打。
        if (netTest || !downloadIds.empty()) {
            note("[cfg] sources jp=" + gBases.jp + " cn=" + gBases.cn + " mv=" + gBases.mv + " ua=" + gHttpUserAgent);
        }
    }
    if (netTest) {
        return runNetTest(netTestSong > 0 ? netTestSong : 138);
    }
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
        scrollNotches, deleteSelection, openSourcesAtStart);
}
