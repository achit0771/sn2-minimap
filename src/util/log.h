// log.h - minimal, thread-safe, file-based logging.
//
// The game gives us no console, so every diagnostic goes to a file next to the
// DLL. Kept deliberately small: this runs inside the game process and must not
// allocate in a way that could fault during shutdown.
#pragma once

#include <cstdarg>

// Declared at global scope, exactly as sn2/sn2.h declares it. Putting it inside
// namespace sn2mm would create a second, unrelated incomplete type and the
// definition in log.cpp would then not match this declaration.
struct Sn2Api;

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

// Routes every line to the loader's log as well as our own file.
//
// The loader already collects `logs/loader.log`; a mod that keeps its messages
// only in its own file turns "why did this plugin fail" into a two-file
// question. Declaring Sn2Api by name rather than including sn2.h keeps this
// header usable from the unit tests, which do not have the SDK on their path.
void logSetApi(const Sn2Api* api);

// Directory holding this DLL, without a trailing separator. The settings file
// lives beside the log so that "everything this mod writes" is one folder.
// Empty only if the module handle could not be resolved.
const wchar_t* moduleDirectory();

}  // namespace sn2mm

#define SN2MM_DEBUG(...) ::sn2mm::logWrite(::sn2mm::LogLevel::Debug, __VA_ARGS__)
#define SN2MM_INFO(...) ::sn2mm::logWrite(::sn2mm::LogLevel::Info, __VA_ARGS__)
#define SN2MM_WARN(...) ::sn2mm::logWrite(::sn2mm::LogLevel::Warn, __VA_ARGS__)
#define SN2MM_ERROR(...) ::sn2mm::logWrite(::sn2mm::LogLevel::Error, __VA_ARGS__)
