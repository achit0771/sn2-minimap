// configfile.h - the on-disk settings file, and its hot reload.
//
// The file lives beside the DLL as `sn2minimap.json`. On first run the mod
// writes it filled in with the current defaults, so the file the player opens is
// always a complete, valid example rather than a list of guessable key names.
//
// Reload is by modification time, polled a few times a second. There is no
// FileSystemWatcher and no ReadDirectoryChangesW: a watch on the game's own
// directory is exactly the kind of handle an anti-cheat driver notices, and a
// stat call once a second costs nothing.
//
// A file that fails to parse is reported once and then ignored: the running
// configuration keeps whatever it had. The alternative - refusing to run, or
// clearing to defaults - would mean that a typo while editing silently destroys
// the settings the player already had.
#pragma once

#include "ui/config.h"

namespace sn2mm {

// Reads the settings file into `out`. When the file is missing it is created
// from `defaults`, and `out` is left equal to `defaults`.
//
// Returns false only on a hard failure (the directory is not writable). A file
// that exists but is malformed also returns false, with the reason in the log;
// in both cases `out` is still usable.
bool configFileInit(const Config& defaults, Config* out);

// Polls the file's modification time and, if it moved, reloads. Call once a
// frame; the stat itself is rate-limited internally to a few times a second so
// the call is cheap enough for the render path.
//
// Changes are applied field by field onto `live`, and only for keys the file
// actually contains - a key the player deleted keeps its previous value instead
// of snapping back to the default, which is what "I removed the line" should
// mean.
void configFileTick(Config* live);

// Absolute path of the settings file, for the log banner.
const wchar_t* configFilePath();

}  // namespace sn2mm
