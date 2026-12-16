// usermarks.cpp - reading and writing markers_<saveid>.json.
//
// The format is one JSON object per line, and it is deliberately not one big
// JSON document:
//
//   {"v":1,"save":"savegame_0"}
//   {"x":-123456.0,"y":654321.0,"z":-1200.0,"label":3,"colour":2}
//   ...
//
// A single document would need the reader to hold the whole list in a parser
// before it knew whether the file was even valid, and a single truncated write
// would then lose every mark at once. Line-oriented, a file cut short by a crash
// still yields every complete mark above the cut, and the reader keeps them.
// Writes go through a temporary file and a rename for the same reason: the file
// on disk is always one of the two whole versions, never a half one.
//
// The reader is not util/json.h. That one parses one flat object into a fixed
// table of 64 entries and stops at anything nested; this file is a list of
// objects and is read line by line instead. The two share the number formatting
// rule (appendNumber) so a value written by one is readable by the other.
#include "ui/usermarks.h"

#include <windows.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "util/log.h"

namespace sn2mm {

const char* const kUserMarkLabel[kUserMarkLabelCount] = {
    "标记", "基地", "残骸", "洞穴", "资源", "危险",
    "入口", "利维坦", "救生舱", "生态区", "路线", "备注",
};

const uint32_t kUserMarkColour[kUserMarkColourCount] = {
    0xFF40E0FF,  // amber, the mod's own highlight
    0xFF60E070,  // green
    0xFFFF6060,  // blue-ish red
    0xFFF0F0F0,  // white
    0xFFFFC040,  // cyan
    0xFFC060E0,  // violet
    0xFF30C0F0,  // orange
    0xFF8080FF,  // pink
};

namespace {

constexpr int kMaxSaveIdChars = 63;

std::wstring narrowToWide(const char* text) {
    if (text == nullptr || *text == '\0') return std::wstring();
    const int need = MultiByteToWideChar(CP_UTF8, 0, text, -1, nullptr, 0);
    if (need <= 1) return std::wstring();
    std::wstring out(static_cast<std::size_t>(need), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text, -1, out.data(), need);
    out.resize(static_cast<std::size_t>(need - 1));
    return out;
}

void wideToNarrow(const wchar_t* text, char* out, int capacity) {
    if (out == nullptr || capacity <= 0) return;
    out[0] = '\0';
    if (text == nullptr) return;
    WideCharToMultiByte(CP_UTF8, 0, text, -1, out, capacity, nullptr, nullptr);
}

bool isDirectory(const std::wstring& path) {
    const DWORD attr = GetFileAttributesW(path.c_str());
    return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

// The save directory is not reachable through any symbol this mod resolves (see
// NOTES.md), so it is found by walking to where the game keeps it. Both places
// that exist on a real install are tried; the game ships a beta tree beside the
// retail one and they keep separate save folders.
void candidateSaveDirectories(std::vector<std::wstring>* out) {
    wchar_t buffer[MAX_PATH] = {0};

    if (GetEnvironmentVariableW(L"LOCALAPPDATA", buffer, MAX_PATH) > 0) {
        std::wstring path(buffer);
        path += L"\\Subnautica2\\Saved\\SaveGames";
        out->push_back(path);
    }

    // <game root>\Subnautica2\Saved\SaveGames, derived from where this DLL sits:
    // <game root>\Subnautica2\Binaries\Win64\mods\sn2-minimap\sn2-minimap.dll.
    const wchar_t* moduleDir = moduleDirectory();
    if (moduleDir != nullptr) {
        std::wstring path(moduleDir);
        // mods\sn2-minimap -> mods -> Win64 -> Binaries -> Subnautica2 -> root
        for (int i = 0; i < 5; ++i) {
            const std::size_t cut = path.find_last_of(L"\\/");
            if (cut == std::wstring::npos) {
                path.clear();
                break;
            }
            path.resize(cut);
        }
        if (!path.empty()) {
            out->push_back(path + L"\\Subnautica2\\Saved\\SaveGames");
        }
    }
}

// Newest savegame_<n>.sav in the directory, as a file stem. The .bak files are
// deliberately skipped: they are rotations of the same slot and are usually
// older, so including them would bind the marks to a stale save.
bool newestSaveStem(const std::wstring& directory, std::wstring* outStem,
                    unsigned long long* outWriteTime) {
    const std::wstring pattern = directory + L"\\savegame_*.sav";
    WIN32_FIND_DATAW data{};
    HANDLE handle = FindFirstFileW(pattern.c_str(), &data);
    if (handle == INVALID_HANDLE_VALUE) return false;

    bool found = false;
    unsigned long long best = 0;
    std::wstring bestStem;
    do {
        if ((data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) continue;
        std::wstring name(data.cFileName);
        if (name.size() <= 4) continue;
        const std::wstring stem = name.substr(0, name.size() - 4);
        const unsigned long long stamp =
            (static_cast<unsigned long long>(data.ftLastWriteTime.dwHighDateTime) << 32) |
            data.ftLastWriteTime.dwLowDateTime;
        if (!found || stamp > best) {
            found = true;
            best = stamp;
            bestStem = stem;
        }
    } while (FindNextFileW(handle, &data));
    FindClose(handle);

    if (!found) return false;
    *outStem = bestStem;
    *outWriteTime = best;
    return true;
}

// One "key": value pair out of a line. The writer controls the layout, so this
// only has to find the key and hand back the text after the colon; it is not a
// general JSON reader and does not pretend to be.
const char* fieldStart(const char* line, const char* key) {
    const std::size_t keyLen = std::strlen(key);
    const char* cursor = line;
    while ((cursor = std::strchr(cursor, '"')) != nullptr) {
        ++cursor;  // past the opening quote
        if (std::strncmp(cursor, key, keyLen) != 0 || cursor[keyLen] != '"') continue;
        const char* after = cursor + keyLen + 1;
        while (*after == ' ' || *after == '\t') ++after;
        if (*after != ':') continue;
        ++after;
        while (*after == ' ' || *after == '\t') ++after;
        return after;
    }
    return nullptr;
}

bool readDouble(const char* line, const char* key, double* out) {
    const char* start = fieldStart(line, key);
    if (start == nullptr) return false;
    char* end = nullptr;
    const double value = std::strtod(start, &end);
    if (end == start) return false;
    *out = value;
    return true;
}

bool readInt(const char* line, const char* key, int* out) {
    const char* start = fieldStart(line, key);
    if (start == nullptr) return false;
    char* end = nullptr;
    const long value = std::strtol(start, &end, 10);
    if (end == start) return false;
    *out = static_cast<int>(value);
    return true;
}

int clampIndex(int value, int count) {
    if (count <= 0) return 0;
    if (value < 0) return 0;
    if (value >= count) return count - 1;
    return value;
}

}  // namespace

UserMarkStore& userMarks() {
    static UserMarkStore store;
    return store;
}

std::string UserMarkStore::detectSaveId() {
    std::vector<std::wstring> directories;
    candidateSaveDirectories(&directories);

    std::wstring bestStem;
    unsigned long long bestStamp = 0;
    std::wstring bestDirectory;
    for (const std::wstring& directory : directories) {
        if (!isDirectory(directory)) continue;
        std::wstring stem;
        unsigned long long stamp = 0;
        if (!newestSaveStem(directory, &stem, &stamp)) continue;
        if (bestStem.empty() || stamp > bestStamp) {
            bestStem = stem;
            bestStamp = stamp;
            bestDirectory = directory;
        }
    }
    if (bestStem.empty()) return std::string();

    char narrow[128] = {0};
    wideToNarrow(bestStem.c_str(), narrow, sizeof(narrow));
    return std::string(narrow);
}

void UserMarkStore::buildPath() {
    std::wstring directory = directory_;
    if (directory.empty()) {
        const wchar_t* moduleDir = moduleDirectory();
        directory = (moduleDir != nullptr) ? std::wstring(moduleDir) : std::wstring(L".");
    }
    path_ = directory;
    path_ += L"\\markers_";
    path_ += narrowToWide(saveId_[0] != '\0' ? saveId_ : "default");
    path_ += L".json";
}

bool UserMarkStore::bindTo(const char* saveId, const wchar_t* directory) {
    count_ = 0;
    const char* id = (saveId != nullptr && *saveId != '\0') ? saveId : "default";
    std::snprintf(saveId_, sizeof(saveId_), "%s", id);
    saveId_[kMaxSaveIdChars] = '\0';
    directory_ = (directory != nullptr) ? std::wstring(directory) : std::wstring();
    buildPath();
    ready_ = true;
    const bool loaded = load();
    SN2MM_INFO("marks: save \"%s\" -> %ls (%d marks, %s)", saveId_, path_.c_str(), count_,
               loaded ? "existing file" : "no file yet");
    return loaded;
}

bool UserMarkStore::init(const char* preferredSaveId) {
    pinned_ = (preferredSaveId != nullptr && *preferredSaveId != '\0');
    if (pinned_) {
        SN2MM_INFO("marks: save id pinned to \"%s\" by the settings file", preferredSaveId);
        return bindTo(preferredSaveId, moduleDirectory());
    }

    const std::string id = detectSaveId();
    if (id.empty()) {
        // Not fatal, and not silent: without a save the marks live in "default"
        // and stay there across saves, which the player will notice as "my marks
        // followed me into a new game".
        SN2MM_WARN("marks: no save found, falling back to \"default\" (marks will not follow the save)");
    }
    return bindTo(id.c_str(), moduleDirectory());
}

void UserMarkStore::tick() {
    if (!ready_) return;
    const unsigned long long now = GetTickCount64();
    // A directory walk, not a single stat: a few seconds apart is plenty, and the
    // save only changes when the player goes back to the menu.
    if (lastScanMs_ != 0 && now - lastScanMs_ < 4000) return;
    lastScanMs_ = now;

    if (pinned_) return;

    const std::string id = detectSaveId();
    if (id.empty()) return;
    if (std::strncmp(id.c_str(), saveId_, kMaxSaveIdChars) == 0) return;

    SN2MM_INFO("marks: save changed \"%s\" -> \"%s\"", saveId_, id.c_str());
    bindTo(id.c_str(), moduleDirectory());
}

bool UserMarkStore::load() {
    count_ = 0;
    if (path_.empty()) return false;

    FILE* file = _wfopen(path_.c_str(), L"rb");
    if (file == nullptr) return false;

    std::string text;
    char chunk[1024];
    std::size_t got = 0;
    while ((got = std::fread(chunk, 1, sizeof(chunk), file)) > 0) {
        text.append(chunk, got);
        if (text.size() > 512u * 1024u) break;  // a corrupt file must not eat memory
    }
    std::fclose(file);

    int skipped = 0;
    std::size_t cursor = 0;
    while (cursor < text.size()) {
        std::size_t end = text.find('\n', cursor);
        if (end == std::string::npos) end = text.size();
        const std::string line = text.substr(cursor, end - cursor);
        cursor = end + 1;

        const char* raw = line.c_str();
        if (std::strstr(raw, "\"x\"") == nullptr) continue;  // header or blank line

        UserMark mark;
        if (!readDouble(raw, "x", &mark.xCm) || !readDouble(raw, "y", &mark.yCm)) {
            ++skipped;  // a half-written last line
            continue;
        }
        readDouble(raw, "z", &mark.zCm);
        int label = 0;
        int colour = 0;
        readInt(raw, "label", &label);
        readInt(raw, "colour", &colour);
        mark.label = clampIndex(label, kUserMarkLabelCount);
        mark.colour = clampIndex(colour, kUserMarkColourCount);

        if (count_ >= kMaxUserMarks) {
            ++skipped;
            continue;
        }
        marks_[count_++] = mark;
    }

    if (skipped > 0) {
        SN2MM_WARN("marks: %d unreadable line(s) in %ls ignored", skipped, path_.c_str());
    }
    return true;
}

bool UserMarkStore::save() {
    if (!ready_) return false;
    return writeFile();
}

bool UserMarkStore::writeFile() {
    if (path_.empty()) return false;

    // Beside the real file, then renamed over it: the rename is atomic on NTFS,
    // so a crash mid-write leaves the previous list intact rather than a hole.
    std::wstring temporary = path_ + L".tmp";
    FILE* file = _wfopen(temporary.c_str(), L"wb");
    if (file == nullptr) {
        SN2MM_ERROR("marks: cannot write %ls", temporary.c_str());
        return false;
    }

    std::fprintf(file, "{\"v\":1,\"save\":\"%s\"}\n", saveId_);
    for (int i = 0; i < count_; ++i) {
        const UserMark& mark = marks_[i];
        std::fprintf(file, "{\"x\":%.2f,\"y\":%.2f,\"z\":%.2f,\"label\":%d,\"colour\":%d}\n", mark.xCm,
                     mark.yCm, mark.zCm, mark.label, mark.colour);
    }
    const bool wrote = std::fflush(file) == 0;
    std::fclose(file);
    if (!wrote) {
        SN2MM_ERROR("marks: write failed for %ls", temporary.c_str());
        DeleteFileW(temporary.c_str());
        return false;
    }

    if (!MoveFileExW(temporary.c_str(), path_.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        SN2MM_ERROR("marks: cannot replace %ls (error %lu)", path_.c_str(), GetLastError());
        DeleteFileW(temporary.c_str());
        return false;
    }
    return true;
}

int UserMarkStore::add(double xCm, double yCm, double zCm) {
    if (count_ >= kMaxUserMarks) {
        SN2MM_WARN("marks: list full (%d), not adding", kMaxUserMarks);
        return -1;
    }
    UserMark mark;
    mark.xCm = xCm;
    mark.yCm = yCm;
    mark.zCm = zCm;
    mark.label = 0;
    mark.colour = 0;
    marks_[count_++] = mark;
    save();
    SN2MM_INFO("marks: added #%d at (%.1f, %.1f) m", count_ - 1, xCm / 100.0, yCm / 100.0);
    return count_ - 1;
}

bool UserMarkStore::remove(int index) {
    if (index < 0 || index >= count_) return false;
    for (int i = index; i + 1 < count_; ++i) marks_[i] = marks_[i + 1];
    --count_;
    save();
    SN2MM_INFO("marks: removed #%d, %d left", index, count_);
    return true;
}

int UserMarkStore::clear() {
    const int removed = count_;
    if (removed <= 0) return 0;
    count_ = 0;
    save();
    SN2MM_INFO("marks: cleared %d marks", removed);
    return removed;
}

bool UserMarkStore::setLabel(int index, int label) {
    if (index < 0 || index >= count_) return false;
    marks_[index].label = clampIndex(label, kUserMarkLabelCount);
    save();
    return true;
}

bool UserMarkStore::setColour(int index, int colour) {
    if (index < 0 || index >= count_) return false;
    marks_[index].colour = clampIndex(colour, kUserMarkColourCount);
    save();
    return true;
}

}  // namespace sn2mm
