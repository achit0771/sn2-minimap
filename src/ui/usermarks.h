// usermarks.h - the marks the player drops on the fullscreen map.
//
// These are the only marks this mod owns. Everything else on that map is read
// out of the game (game/markers.cpp) or baked from the wiki (render/mapasset.h).
// A mark is a note about a place in one save, so it is stored per save, beside
// sn2minimap.json, and a different save is a different file.
//
// The file is not written through util/json.h: that reader handles one flat
// object and this is a list. The writer emits one object per line, so a file cut
// short by a crash still yields every mark above the cut, and the reader accepts
// exactly that shape back. See usermarks.cpp for the format and
// tools/test_usermarks.cpp for what is checked.
#pragma once

#include <cstdint>
#include <string>

namespace sn2mm {

inline constexpr int kMaxUserMarks = 200;

// Preset labels, cycled with R. There is no text input anywhere in this mod: it
// draws on the foreground draw list and never builds an ImGui window, so there
// is nothing to type into. A mark is named by picking from this list instead,
// and the file stores the index - so labels can only ever be appended, never
// reordered, or every existing file renames its marks.
inline constexpr int kUserMarkLabelCount = 12;
extern const char* const kUserMarkLabel[kUserMarkLabelCount];

// Mark colours, 0xAABBGGRR, cycled with F. Kept apart from
// kMapCategoryColour in render/mapasset.h: these are drawn over the baked wiki
// dots and have to read as "mine" against them.
inline constexpr int kUserMarkColourCount = 8;
extern const uint32_t kUserMarkColour[kUserMarkColourCount];

struct UserMark {
    double xCm = 0.0;
    double yCm = 0.0;
    double zCm = 0.0;
    int label = 0;   // index into kUserMarkLabel
    int colour = 0;  // index into kUserMarkColour
};

class UserMarkStore {
public:
    // Picks the save, loads its file and logs both. A missing file is not an
    // error: it is the first mark. Safe to call once at startup.
    //
    // `preferredSaveId` is the config's marksSaveId: when it is non-empty it wins
    // over detection, which is the escape hatch for a save the walk guesses wrong.
    bool init(const char* preferredSaveId);

    // Re-checks which save is loaded and swaps files when it changed. This is
    // what makes loading a different save work without restarting the game; it
    // scans at most every few seconds because it walks a directory. A pinned
    // save id is never re-detected - the pin is the answer, not a hint.
    void tick();

    int count() const { return count_; }
    const UserMark& at(int index) const { return marks_[index]; }

    // Returns the new index, or -1 when the list is full.
    int add(double xCm, double yCm, double zCm);
    bool remove(int index);
    bool setLabel(int index, int label);
    bool setColour(int index, int colour);
    // Drops every mark in this save and returns how many were removed. A store
    // that is already empty is left untouched (returns 0, no write).
    int clear();

    // Writes the whole list. Called after every change: the file is a few
    // hundred bytes and losing a mark to a crash is worse than the write.
    bool save();
    bool load();

    // The save this store is bound to, and where its file lives. Both are
    // diagnostics as much as state: the log line is how a wrong file is noticed.
    const char* saveId() const { return saveId_; }
    const wchar_t* path() const { return path_.c_str(); }

    // The save directory the id was read from, or empty when none was found. The
    // map shows it on the status strip: a mark that went to the wrong save is
    // otherwise indistinguishable from a mark that did not save.
    const wchar_t* saveDirectory() const { return directory_.c_str(); }

    // Binds to an explicit save id and directory, loading that file. init() is
    // this with the detected save and the mod's own directory; the test uses it
    // to work in a scratch directory with a name it controls.
    bool bindTo(const char* saveId, const wchar_t* directory);

    // What init() would pick, without binding anything. Empty when no save
    // directory could be found, in which case callers fall back to "default".
    static std::string detectSaveId();

private:
    bool writeFile();
    void buildPath();

    UserMark marks_[kMaxUserMarks];
    int count_ = 0;
    char saveId_[64] = {0};
    std::wstring path_;
    std::wstring directory_;
    unsigned long long lastScanMs_ = 0;
    bool ready_ = false;
    // True when init() was given an explicit save id. A pinned store never
    // re-detects: the settings file said which save, and a directory walk must not
    // overrule it.
    bool pinned_ = false;
};

// The one instance the map reads and the settings keys drive.
UserMarkStore& userMarks();

}  // namespace sn2mm
