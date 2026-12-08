#include "log.h"

#include <windows.h>

#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>

namespace sn2mm {

namespace {

std::mutex g_mutex;
FILE* g_file = nullptr;
bool g_tried = false;
std::wstring g_path;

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

void logWrite(LogLevel level, const char* fmt, ...) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_file == nullptr) {
        return;
    }

    SYSTEMTIME st;
    GetLocalTime(&st);
    std::fprintf(g_file, "[%02u:%02u:%02u.%03u] [%s] ", st.wHour, st.wMinute, st.wSecond,
                 st.wMilliseconds, levelName(level));

    va_list args;
    va_start(args, fmt);
    std::vfprintf(g_file, fmt, args);
    va_end(args);

    std::fputc('\n', g_file);
    // Flush every line: the interesting runs are the ones that crash.
    std::fflush(g_file);
}

}  // namespace sn2mm
