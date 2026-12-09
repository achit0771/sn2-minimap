#include "log.h"

#include <windows.h>

#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>

#include <sn2/sn2.h>

namespace sn2mm {

namespace {

std::mutex g_mutex;
FILE* g_file = nullptr;
bool g_tried = false;
std::wstring g_path;

// The loader's log sink, or null when running standalone (the unit tests, or
// the old proxy build). Copied out of the API table at entry so nothing here
// depends on the table staying at one address, and so the lock below never
// calls back into a function that could log again through us.
void (*g_loaderLog)(int level, const char* message) = nullptr;

// Long enough for the marker-scan summary line, which is the longest thing this
// mod logs. Anything past it is truncated rather than truncated silently: the
// loader's log is a stream, and a half line that ends mid-number is still more
// use than a dropped one.
constexpr int kMessageCapacity = 1024;

int loaderLevel(LogLevel level) {
    switch (level) {
        case LogLevel::Debug: return SN2_LOG_DEBUG;
        case LogLevel::Info:  return SN2_LOG_INFO;
        case LogLevel::Warn:  return SN2_LOG_WARN;
        case LogLevel::Error: return SN2_LOG_ERROR;
    }
    return SN2_LOG_INFO;
}

const char* levelName(LogLevel level) {
    switch (level) {
        case LogLevel::Debug: return "DEBUG";
        case LogLevel::Info:  return "INFO ";
        case LogLevel::Warn:  return "WARN ";
        case LogLevel::Error: return "ERROR";
    }
    return "?????";
}

// Directory containing this DLL. Resolved once; DllMain already runs under the
// loader lock, so keep this allocation-light.
std::wstring moduleDir() {
    HMODULE module = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                                GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            reinterpret_cast<LPCWSTR>(&moduleDir), &module)) {
        return std::wstring();
    }
    wchar_t buffer[MAX_PATH] = {0};
    const DWORD len = GetModuleFileNameW(module, buffer, MAX_PATH);
    if (len == 0) {
        return std::wstring();
    }
    std::wstring path(buffer, len);
    const size_t slash = path.find_last_of(L"\\/");
    if (slash != std::wstring::npos) {
        path.resize(slash);
    }
    return path;
}

}  // namespace

bool logOpen() {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_tried) {
        return g_file != nullptr;
    }
    g_tried = true;

    const std::wstring dir = moduleDir();
    if (dir.empty()) {
        return false;
    }
    g_path = dir + L"\\sn2minimap.log";

    // "w" truncates: one file per game run keeps the diagnosis unambiguous.
    g_file = _wfopen(g_path.c_str(), L"w");
    if (g_file == nullptr) {
        return false;
    }
    SetConsoleOutputCP(CP_UTF8);
    return true;
}

void logClose() {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_file != nullptr) {
        std::fclose(g_file);
        g_file = nullptr;
    }
}

const wchar_t* logPath() {
    return g_path.c_str();
}

const wchar_t* moduleDirectory() {
    // Cached: the answer cannot change, and the settings code asks on every
    // reload check, which is once a second for the life of the process.
    static std::wstring cached;
    static bool resolved = false;
    if (!resolved) {
        resolved = true;
        cached = moduleDir();
    }
    return cached.c_str();
}

void logSetApi(const Sn2Api* api) {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_loaderLog = (api != nullptr) ? api->log : nullptr;
}

void logWrite(LogLevel level, const char* fmt, ...) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_file == nullptr && g_loaderLog == nullptr) {
        return;
    }

    SYSTEMTIME st;
    GetLocalTime(&st);

    // Format once, then hand the same text to both sinks: the timestamp goes to
    // our file only, because the loader stamps its own lines and two clocks in
    // one line read as a discrepancy.
    char message[kMessageCapacity];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(message, sizeof(message), fmt, args);
    va_end(args);

    if (g_file != nullptr) {
        std::fprintf(g_file, "[%02u:%02u:%02u.%03u] [%s] %s\n", st.wHour, st.wMinute,
                     st.wSecond, st.wMilliseconds, levelName(level), message);
        // Flush every line: the interesting runs are the ones that crash.
        std::fflush(g_file);
    }

    if (g_loaderLog != nullptr) {
        g_loaderLog(loaderLevel(level), message);
    }
}

}  // namespace sn2mm
