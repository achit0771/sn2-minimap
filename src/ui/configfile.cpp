#include "ui/configfile.h"

#include <windows.h>

#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

#include "util/json.h"
#include "util/log.h"

namespace sn2mm {
namespace {

constexpr DWORD kPollIntervalMs = 500;
constexpr std::size_t kMaxFileBytes = 64 * 1024;

std::wstring g_path;
DWORD g_lastWriteTime = 0;
ULONGLONG g_nextPoll = 0;
// A file that is malformed is logged the moment it is seen and then left alone
// until it changes again: without this the log would gain one identical error
// every half second for as long as the game runs.
bool g_brokenLogged = false;

float clampFloat(float v, float lo, float hi) {
    if (!(v == v)) return lo;  // NaN: strtod can produce it for "nan", refuse it
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

bool readWholeFile(const std::wstring& path, std::string* out) {
    FILE* f = _wfopen(path.c_str(), L"rb");
    if (f == nullptr) return false;
    std::fseek(f, 0, SEEK_END);
    const long size = std::ftell(f);
    if (size < 0 || static_cast<std::size_t>(size) > kMaxFileBytes) {
        std::fclose(f);
        return false;
    }
    std::fseek(f, 0, SEEK_SET);
    out->resize(static_cast<std::size_t>(size));
    const std::size_t got = (size > 0) ? std::fread(&(*out)[0], 1, out->size(), f) : 0;
    std::fclose(f);
    out->resize(got);
    return true;
}

DWORD fileWriteTime(const std::wstring& path) {
    WIN32_FILE_ATTRIBUTE_DATA data;
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data)) {
        return 0;
    }
    return data.ftLastWriteTime.dwLowDateTime ^ (data.ftLastWriteTime.dwHighDateTime << 1);
}

// --- field readers ---------------------------------------------------------
//
// Each one is a no-op when the key is absent, which is what makes "delete a line
// and it keeps its old value" work on reload.

void takeFloat(const JsonObject& obj, const char* key, float lo, float hi, float* out) {
    const JsonValue* v = obj.find(key);
    if (v == nullptr || v->type != JsonType::Number) return;
    *out = clampFloat(static_cast<float>(v->number), lo, hi);
}

void takeBool(const JsonObject& obj, const char* key, bool* out) {
    const JsonValue* v = obj.find(key);
    if (v == nullptr) return;
    // Number is accepted as well as Bool: `"showGrid": 1` is what half the
    // world would type, and refusing it would fail in a way that looks like
    // the toggle is broken rather than the syntax.
    if (v->type == JsonType::Bool) {
        *out = v->boolean;
    } else if (v->type == JsonType::Number) {
        *out = v->number != 0.0;
    }
}

void takeInt(const JsonObject& obj, const char* key, int lo, int hi, int* out) {
    const JsonValue* v = obj.find(key);
    if (v == nullptr || v->type != JsonType::Number) return;
    const int value = static_cast<int>(v->number);
    *out = (value < lo) ? lo : (value > hi ? hi : value);
}

// A string field into a fixed buffer. Only used for the save id, which is a
// file name: anything that is not a String is ignored so a stray number cannot
// become a save name.
void takeString(const JsonObject& obj, const char* key, char* out, int capacity) {
    if (out == nullptr || capacity <= 0) return;
    const JsonValue* v = obj.find(key);
    if (v == nullptr || v->type != JsonType::String) return;
    std::snprintf(out, static_cast<std::size_t>(capacity), "%s", v->text);
}

void takeColour(const JsonObject& obj, const char* key, uint32_t* out) {
    const JsonValue* v = obj.find(key);
    if (v == nullptr || v->type != JsonType::String) return;
    uint32_t parsed = 0;
    if (!parseColourHex(v->text, &parsed)) {
        SN2MM_WARN("settings: colour \"%s\" is not #RRGGBB or #RRGGBBAA, ignored", key);
        return;
    }
    *out = parsed;
}

int nearestZoomStop(float metres) {
    int best = 0;
    float bestGap = -1.0f;
    for (int i = 0; i < kZoomStopCount; ++i) {
        const float gap = std::fabs(kZoomStopsMetres[i] - metres);
        if (bestGap < 0.0f || gap < bestGap) {
            bestGap = gap;
            best = i;
        }
    }
    return best;
}

// Keys this build understands. Anything else in the file is reported: an
// unrecognised key is either a typo ("sise") or a key from a future version, and
// in both cases the player believes they changed something that did not change.
const char* const kKnownKeys[] = {
    "size",        "margin",        "opacity",      "visible",      "zoomMetres",
    "anchorRight", "uiScale",       "showPerf", "showGrid",      "showRangeRings", "showNorthMarker", "showCoordinates",
    "minimapScale",
    "showDepth",   "showHeading",   "showBeacons", "showVehicles", "showBases",    "showTeammates", "markerDotMin",
    "markerDotMax", "markerLabelMetres", "clampMarkersToRim", "readoutScale",
    "readoutMinSize", "readoutMaxSize", "readoutGap", "showTerrain", "terrainOpacity",
    "terrainBandMetres", "showCeilingWarn", "ceilingWarnMetres", "ceilingWarnTint",
    "colCeilingWarn", "colBackground", "colBorder",
    "colGrid",     "colRing",       "colPlayer",    "colNorth",     "colText",
    "colBeacon",   "colVehicle",    "colBase",      "colMarkerText", "colTeammate",
    "bigMapTextureSize", "bigMapShowPoints", "bigMapMaxLabels", "bigMapShowUserMarks", "bigMapMarkHitPx",
    "bigMapShowBearing",
    "marksSaveId",
    "showTrail", "trailMinutes", "trailSampleMetres", "trailOnDisc", "trailOnBigMap",
    "colTrail",
};

void warnUnknownKeys(const JsonObject& obj) {
    const int knownCount = static_cast<int>(sizeof(kKnownKeys) / sizeof(kKnownKeys[0]));
    for (int i = 0; i < obj.count(); ++i) {
        const char* key = obj.keyAt(i);
        bool known = false;
        for (int k = 0; k < knownCount; ++k) {
            if (std::strcmp(kKnownKeys[k], key) == 0) {
                known = true;
                break;
            }
        }
        if (!known) {
            SN2MM_WARN("settings: unknown key \"%s\" (ignored)", key);
        }
    }
}

void applyDocument(const JsonObject& obj, Config* cfg, bool isReload) {
    takeFloat(obj, "size", 80.0f, 1200.0f, &cfg->size);
    takeFloat(obj, "margin", 0.0f, 400.0f, &cfg->margin);
    takeFloat(obj, "opacity", 0.0f, 1.0f, &cfg->opacity);

    // `visible` is the startup state only. M flips it at runtime, and a reload
    // must not undo what the player just did with the keyboard - the file is the
    // starting point, not an owner of that toggle.
    if (!isReload) {
        takeBool(obj, "visible", &cfg->visible);
        // Same startup-only rule as `visible`: F3 toggles the panel at runtime.
        takeBool(obj, "showPerf", &cfg->showPerf);
    }

    // 0 = follow the game window's DPI. Clamped wide here; resolveUiScale does
    // the final narrow clamp so a manual value cannot vanish the overlay.
    takeFloat(obj, "uiScale", 0.0f, 4.0f, &cfg->uiScale);
    // 小地图独立倍率：限制在 0.5..3.0，避免手改配置把圆盘弄没。
    takeFloat(obj, "minimapScale", 0.5f, 3.0f, &cfg->minimapScale);

    if (const JsonValue* zoom = obj.find("zoomMetres")) {
        if (zoom->type == JsonType::Number) {
            cfg->zoomStop = nearestZoomStop(static_cast<float>(zoom->number));
        }
    }

    takeBool(obj, "anchorRight", &cfg->anchorRight);
    takeBool(obj, "showGrid", &cfg->showGrid);
    takeBool(obj, "showRangeRings", &cfg->showRangeRings);
    takeBool(obj, "showNorthMarker", &cfg->showNorthMarker);
    takeBool(obj, "showCoordinates", &cfg->showCoordinates);
    takeBool(obj, "showDepth", &cfg->showDepth);
    takeBool(obj, "showHeading", &cfg->showHeading);
    takeBool(obj, "showTerrain", &cfg->showTerrain);
    takeFloat(obj, "terrainOpacity", 0.0f, 1.0f, &cfg->terrainOpacity);
    takeFloat(obj, "terrainBandMetres", 1.0f, 200.0f, &cfg->terrainBandMetres);
    takeBool(obj, "showCeilingWarn", &cfg->showCeilingWarn);
    takeFloat(obj, "ceilingWarnMetres", 0.0f, 500.0f, &cfg->ceilingWarnMetres);
    takeFloat(obj, "ceilingWarnTint", 0.0f, 1.0f, &cfg->ceilingWarnTint);
    takeBool(obj, "showBeacons", &cfg->showBeacons);
    takeBool(obj, "showVehicles", &cfg->showVehicles);
    takeBool(obj, "showBases", &cfg->showBases);
    takeBool(obj, "showTeammates", &cfg->showTeammates);
    takeBool(obj, "clampMarkersToRim", &cfg->clampMarkersToRim);

    takeFloat(obj, "markerDotMin", 1.0f, 24.0f, &cfg->markerDotMin);
    takeFloat(obj, "markerDotMax", 1.0f, 32.0f, &cfg->markerDotMax);
    takeFloat(obj, "markerLabelMetres", 0.0f, 2000.0f, &cfg->markerLabelMetres);

    takeFloat(obj, "readoutScale", 0.5f, 6.0f, &cfg->readoutScale);
    takeFloat(obj, "readoutMinSize", 6.0f, 200.0f, &cfg->readoutMinSize);
    takeFloat(obj, "readoutMaxSize", 6.0f, 200.0f, &cfg->readoutMaxSize);
    takeFloat(obj, "readoutGap", 0.0f, 120.0f, &cfg->readoutGap);

    takeColour(obj, "colBackground", &cfg->colBackground);
    takeColour(obj, "colBorder", &cfg->colBorder);
    takeColour(obj, "colGrid", &cfg->colGrid);
    takeColour(obj, "colRing", &cfg->colRing);
    takeColour(obj, "colPlayer", &cfg->colPlayer);
    takeColour(obj, "colNorth", &cfg->colNorth);
    takeColour(obj, "colText", &cfg->colText);
    takeColour(obj, "colBeacon", &cfg->colBeacon);
    takeColour(obj, "colVehicle", &cfg->colVehicle);
    takeColour(obj, "colBase", &cfg->colBase);
    takeColour(obj, "colMarkerText", &cfg->colMarkerText);
    takeColour(obj, "colCeilingWarn", &cfg->colCeilingWarn);
    takeColour(obj, "colTeammate", &cfg->colTeammate);

    // The big map's own keys. They were missing from this function until user
    // marks needed them, so the two that shipped in v0.4.0 (bigMapShowPoints and
    // bigMapMaxLabels) were writable in the file and silently ignored on read -
    // a key in kKnownKeys is only "known" in the sense of not being warned about.
    if (const auto* v = obj.find("bigMapTextureSize"); v && v->type == JsonType::Number) {
        if (v->number == 1024 || v->number == 2048 || v->number == 4096) {
            cfg->bigMapTextureSize = static_cast<int>(v->number);
        } else {
            SN2MM_WARN("settings: bigMapTextureSize must be 1024, 2048 or 4096");
        }
    }
    takeBool(obj, "bigMapShowPoints", &cfg->bigMapShowPoints);
    takeInt(obj, "bigMapMaxLabels", 0, 400, &cfg->bigMapMaxLabels);
    takeBool(obj, "bigMapShowUserMarks", &cfg->bigMapShowUserMarks);
    takeFloat(obj, "bigMapMarkHitPx", 4.0f, 40.0f, &cfg->bigMapMarkHitPx);
    takeBool(obj, "bigMapShowBearing", &cfg->bigMapShowBearing);
    takeString(obj, "marksSaveId", cfg->marksSaveId, Config::kMarksSaveIdChars);

    takeBool(obj, "showTrail", &cfg->showTrail);
    takeFloat(obj, "trailMinutes", 0.0f, 120.0f, &cfg->trailMinutes);
    takeFloat(obj, "trailSampleMetres", 0.0f, 50.0f, &cfg->trailSampleMetres);
    takeBool(obj, "trailOnDisc", &cfg->trailOnDisc);
    takeBool(obj, "trailOnBigMap", &cfg->trailOnBigMap);
    takeColour(obj, "colTrail", &cfg->colTrail);

    // Cross-field repair. Each clamp above keeps a value inside its own sane
    // range, but two individually-valid values can still contradict each other
    // (a min dot bigger than the max), and the drawing code assumes min <= max.
    if (cfg->markerDotMax < cfg->markerDotMin) cfg->markerDotMax = cfg->markerDotMin;
    if (cfg->readoutMaxSize < cfg->readoutMinSize) cfg->readoutMaxSize = cfg->readoutMinSize;
    if (cfg->zoomStop < 0) cfg->zoomStop = 0;
    if (cfg->zoomStop >= kZoomStopCount) cfg->zoomStop = kZoomStopCount - 1;
}

// --- writing the template --------------------------------------------------

void appendKey(std::string* s, const char* key, const char* value) {
    *s += "  \"";
    *s += key;
    *s += "\": ";
    *s += value;
    *s += ",\n";
}

void appendFloat(std::string* s, const char* key, float value) {
    char buf[64];
    appendNumber(buf, sizeof(buf), static_cast<double>(value));
    appendKey(s, key, buf);
}

void appendColour(std::string* s, const char* key, uint32_t value) {
    char hex[10];
    formatColourHex(value, hex, sizeof(hex));
    appendKey(s, key, hex);
}

void appendInt(std::string* s, const char* key, int value) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%d", value);
    appendKey(s, key, buf);
}

void appendFlag(std::string* s, const char* key, bool value) {
    appendKey(s, key, value ? "true" : "false");
}

// A quoted string. The save id is a file stem, so it never contains a quote or a
// backslash; escaping is still done because a hand-edited value might, and a
// broken template is worse than a rejected one.
void appendString(std::string* s, const char* key, const char* value) {
    std::string quoted = "\"";
    for (const char* c = value; c != nullptr && *c != '\0'; ++c) {
        if (*c == '"' || *c == '\\') quoted += '\\';
        quoted += *c;
    }
    quoted += '"';
    appendKey(s, key, quoted.c_str());
}

void writeTemplate(const Config& c) {
    std::string s;
    s += "// sn2minimap - settings.\n";
    s += "//\n";
    s += "// Edit and save while the game runs: the file is reloaded shortly after it\n";
    s += "// changes. Deliberately no \"save from the game\" - the file is the only\n";
    s += "// source, so there is never a question of which copy wins.\n";
    s += "//\n";
    s += "// Colours are #RRGGBB or #RRGGBBAA, alpha last (FF = opaque).\n";
    s += "// Unknown keys are ignored and logged; a broken file leaves the previous\n";
    s += "// settings in place rather than resetting them.\n";
    s += "{\n";

    s += "  // Disc diameter in pixels, and its distance from the screen edge.\n";
    appendFloat(&s, "size", c.size);
    appendFloat(&s, "margin", c.margin);
    s += "  // Anchor to the top-right corner; false puts it top-left.\n";
    appendFlag(&s, "anchorRight", c.anchorRight);
    s += "  // UI scale: 0 follows the game window's DPI, a positive value pins it.\n";
    appendFloat(&s, "uiScale", c.uiScale);
    s += "  // Minimap-only scale: 1.25 = 0.3.4's 320 px -> 400 px; not affected by uiScale.\n";
    appendFloat(&s, "minimapScale", c.minimapScale);
    s += "  // Performance panel (F3) shown on startup; F3 toggles it at runtime.\n";
    appendFlag(&s, "showPerf", c.showPerf);
    s += "  // Background alpha, 0 (invisible) .. 1 (solid).\n";
    appendFloat(&s, "opacity", c.opacity);
    s += "  // Whether the overlay starts visible. M toggles it at runtime.\n";
    appendFlag(&s, "visible", c.visible);

    s += "\n  // Radius of the disc, in metres. Snapped to the nearest of the\n";
    s += "  // stops the N key cycles: 80, 150, 250, 400.\n";
    appendFloat(&s, "zoomMetres", c.rangeMetres());

    s += "\n  // Elements.\n";
    appendFlag(&s, "showGrid", c.showGrid);
    appendFlag(&s, "showRangeRings", c.showRangeRings);
    appendFlag(&s, "showNorthMarker", c.showNorthMarker);
    appendFlag(&s, "showCoordinates", c.showCoordinates);
    appendFlag(&s, "showDepth", c.showDepth);
    appendFlag(&s, "showHeading", c.showHeading);

    s += "\n  // Marker layers.\n";
    appendFlag(&s, "showBeacons", c.showBeacons);
    appendFlag(&s, "showVehicles", c.showVehicles);
    appendFlag(&s, "showBases", c.showBases);
    appendFlag(&s, "showTeammates", c.showTeammates);
    s += "  // Dot radius at 0 m and at the rim; distance labels inside this range.\n";
    appendFloat(&s, "markerDotMin", c.markerDotMin);
    appendFloat(&s, "markerDotMax", c.markerDotMax);
    appendFloat(&s, "markerLabelMetres", c.markerLabelMetres);
    s += "  // Keep off-disc markers on the rim instead of hiding them.\n";
    appendFlag(&s, "clampMarkersToRim", c.clampMarkersToRim);

    s += "\n  // Coordinate readout: size as a multiple of the game font, clamped.\n";
    appendFloat(&s, "readoutScale", c.readoutScale);
    appendFloat(&s, "readoutMinSize", c.readoutMinSize);
    appendFloat(&s, "readoutMaxSize", c.readoutMaxSize);
    appendFloat(&s, "readoutGap", c.readoutGap);

    s += "\n  // Sea floor under the disc, shaded by depth (shallow teal -> deep black).\n";
    s += "  // The grid fills in from the player outward while the game runs.\n";
    appendFlag(&s, "showTerrain", c.showTerrain);
    appendFloat(&s, "terrainOpacity", c.terrainOpacity);
    s += "  // Depth bands in metres: the step at which the shading changes colour.\n";
    appendFloat(&s, "terrainBandMetres", c.terrainBandMetres);
    s += "  // Tint blocks whose terrain is above you: the disc can only draw the\n";
    s += "  // topmost surface, so an overhang would otherwise look like open water.\n";
    appendFlag(&s, "showCeilingWarn", c.showCeilingWarn);
    s += "  // How many metres above you counts as overhead.\n";
    appendFloat(&s, "ceilingWarnMetres", c.ceilingWarnMetres);
    s += "  // How strongly the warning colour mixes into the depth colour (0..1).\n";
    appendFloat(&s, "ceilingWarnTint", c.ceilingWarnTint);

    s += "\n  // Fullscreen map (M).\n";
    s += "  // Texture size (1024, 2048, 4096). Restart to change after first open.\n";
    appendInt(&s, "bigMapTextureSize", c.bigMapTextureSize);
    appendFlag(&s, "bigMapShowPoints", c.bigMapShowPoints);
    s += "  // Upper bound on the wiki labels drawn at once.\n";
    appendInt(&s, "bigMapMaxLabels", c.bigMapMaxLabels);
    s += "  // Your own marks, dropped by clicking the map.\n";
    appendFlag(&s, "bigMapShowUserMarks", c.bigMapShowUserMarks);
    s += "  // Pixels a click may miss a mark by and still edit it.\n";
    appendFloat(&s, "bigMapMarkHitPx", c.bigMapMarkHitPx);
    s += "  // Bearing and distance to the selected mark, or the nearest marker.\n";
    appendFlag(&s, "bigMapShowBearing", c.bigMapShowBearing);
    s += "  // Which save the marks belong to; empty means the newest savegame_*.sav.\n";
    s += "  // Pin it here if the marks end up under the wrong save.\n";
    appendString(&s, "marksSaveId", c.marksSaveId);

    s += "\n  // Where you have been. Zero minutes turns the trail off.\n";
    appendFlag(&s, "showTrail", c.showTrail);
    appendFloat(&s, "trailMinutes", c.trailMinutes);
    s += "  // Metres between recorded points.\n";
    appendFloat(&s, "trailSampleMetres", c.trailSampleMetres);
    appendFlag(&s, "trailOnDisc", c.trailOnDisc);
    appendFlag(&s, "trailOnBigMap", c.trailOnBigMap);

    s += "\n  // Colours.\n";
    appendColour(&s, "colBackground", c.colBackground);
    appendColour(&s, "colBorder", c.colBorder);
    appendColour(&s, "colGrid", c.colGrid);
    appendColour(&s, "colRing", c.colRing);
    appendColour(&s, "colPlayer", c.colPlayer);
    appendColour(&s, "colNorth", c.colNorth);
    appendColour(&s, "colText", c.colText);
    appendColour(&s, "colBeacon", c.colBeacon);
    appendColour(&s, "colVehicle", c.colVehicle);
    appendColour(&s, "colBase", c.colBase);
    appendColour(&s, "colMarkerText", c.colMarkerText);
    appendColour(&s, "colCeilingWarn", c.colCeilingWarn);
    appendColour(&s, "colTrail", c.colTrail);
    appendColour(&s, "colTeammate", c.colTeammate);

    // A trailing comma in the template is accepted by the reader on purpose, and
    // it means the last section can be extended without touching the line before.
    s += "}\n";

    FILE* f = _wfopen(g_path.c_str(), L"wb");
    if (f == nullptr) {
        SN2MM_WARN("settings: could not create %ls", g_path.c_str());
        return;
    }
    const std::size_t written = std::fwrite(s.data(), 1, s.size(), f);
    std::fclose(f);
    if (written != s.size()) {
        SN2MM_WARN("settings: short write of the settings template");
        return;
    }
    g_lastWriteTime = fileWriteTime(g_path);
    SN2MM_INFO("settings: wrote template with defaults");
}

bool loadInto(Config* cfg, bool isReload) {
    std::string text;
    if (!readWholeFile(g_path, &text)) {
        SN2MM_WARN("settings: could not read %ls", g_path.c_str());
        return false;
    }

    JsonObject obj;
    if (!obj.parse(text.data(), text.size())) {
        if (!g_brokenLogged) {
            g_brokenLogged = true;
            SN2MM_ERROR("settings: %s - keeping the current settings", obj.error());
        }
        return false;
    }
    g_brokenLogged = false;

    warnUnknownKeys(obj);
    applyDocument(obj, cfg, isReload);
    return true;
}

}  // namespace

const wchar_t* configFilePath() { return g_path.c_str(); }

bool configFileInit(const Config& defaults, Config* out) {
    if (out == nullptr) return false;
    *out = defaults;

    const wchar_t* dir = moduleDirectory();
    if (dir == nullptr || dir[0] == '\0') {
        SN2MM_WARN("settings: module directory unknown, using built-in defaults");
        return false;
    }
    g_path.assign(dir);
    g_path += L"\\sn2minimap.json";

    const DWORD existing = fileWriteTime(g_path);
    if (existing == 0) {
        writeTemplate(defaults);
        return true;
    }

    g_lastWriteTime = existing;
    // Start from the defaults and layer the file on top: that way a key the
    // player deleted from the file falls back to its built-in value at startup,
    // while a key deleted during a reload keeps what it had (see the header).
    const bool ok = loadInto(out, false);
    SN2MM_INFO("settings: loaded %ls", g_path.c_str());
    return ok;
}

void configFileTick(Config* live) {
    if (live == nullptr || g_path.empty()) return;

    const ULONGLONG now = GetTickCount64();
    if (now < g_nextPoll) return;
    g_nextPoll = now + kPollIntervalMs;

    const DWORD stamp = fileWriteTime(g_path);
    if (stamp == 0 || stamp == g_lastWriteTime) return;
    g_lastWriteTime = stamp;

    // Load into a copy first, so a file that parses but says nonsense cannot
    // leave the live config half-updated: either the whole document applies or
    // none of it does.
    Config candidate = *live;
    if (!loadInto(&candidate, true)) {
        return;
    }
    *live = candidate;
    SN2MM_INFO("settings: reloaded (size %.0f, zoom %.0f m, opacity %.2f)",
               static_cast<double>(live->size), static_cast<double>(live->rangeMetres()),
               static_cast<double>(live->opacity));
}

}  // namespace sn2mm
