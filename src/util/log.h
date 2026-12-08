// log.h - minimal, thread-safe, file-based logging.
//
// The game gives us no console, so every diagnostic goes to a file next to the
// DLL. Kept deliberately small: this runs inside the game process and must not
// allocate in a way that could fault during shutdown.
#pragma once

#include <cstdarg>

namespace sn2mm {

enum class LogLevel { Debug, Info, Warn, Error };

// Opens <moduleDir>/sn2minimap.log, truncating any previous run. Safe to call
// more than once; subsequent calls are no-ops.
bool logOpen();

// Flushes and closes. Called on shutdown only; logging after this is a no-op.
void logClose();

void logWrite(LogLevel level, const char* fmt, ...);

// Absolute path of the log file, for the startup banner.
const wchar_t* logPath();

}  // namespace sn2mm

#define SN2MM_DEBUG(...) ::sn2mm::logWrite(::sn2mm::LogLevel::Debug, __VA_ARGS__)
#define SN2MM_INFO(...) ::sn2mm::logWrite(::sn2mm::LogLevel::Info, __VA_ARGS__)
#define SN2MM_WARN(...) ::sn2mm::logWrite(::sn2mm::LogLevel::Warn, __VA_ARGS__)
#define SN2MM_ERROR(...) ::sn2mm::logWrite(::sn2mm::LogLevel::Error, __VA_ARGS__)
