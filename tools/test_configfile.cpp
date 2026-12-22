// test_configfile.cpp - end-to-end check of the settings file on real disk.
//
// test_json.cpp checks the parser in isolation. This checks the thing the player
// actually experiences: a file appears on first run, it is valid, editing it
// changes the live config, deleting a key during a reload leaves the previous
// value alone, and a broken file changes nothing.
//
// It runs against the real configfile.cpp and the real Windows file API, in a
// temporary directory, because every failure mode worth worrying about here is a
// file-system one (the template is written wrong, the reload never fires, a
// partial write is read as a valid document). A mock would have none of them.
//
// The binary is copied into the temporary directory before it runs: the settings
// path is derived from the module's own location, so the exe's directory is the
// scratch directory. See tools/run_configfile_test.py.
#include <windows.h>

#include <cstdio>
#include <cstring>

#include "ui/config.h"
#include "ui/configfile.h"

namespace {

int g_failures = 0;

void check(const char* what, bool condition) {
    if (!condition) {
        std::printf("FAIL %s\n", what);
        ++g_failures;
    }
}

void checkFloat(const char* what, float got, float want, float tol) {
    const float diff = got > want ? got - want : want - got;
    if (!(diff <= tol)) {
        std::printf("FAIL %-46s got %8.3f want %8.3f\n", what, static_cast<double>(got),
                    static_cast<double>(want));
        ++g_failures;
    }
}

bool writeFile(const wchar_t* path, const char* text) {
    FILE* f = _wfopen(path, L"wb");
    if (f == nullptr) return false;
    const std::size_t n = std::fwrite(text, 1, std::strlen(text), f);
    std::fclose(f);
    return n == std::strlen(text);
}

// Polls until the predicate holds or the budget runs out. The reload is
// deliberately rate-limited inside the mod, so the test has to wait for it the
// same way the game's render loop does.
template <typename Predicate>
bool waitFor(Predicate predicate, int budgetMs) {
    const ULONGLONG deadline = GetTickCount64() + static_cast<ULONGLONG>(budgetMs);
    for (;;) {
        if (predicate()) return true;
        if (GetTickCount64() >= deadline) return false;
        Sleep(16);
    }
}

}  // namespace

int main() {
    sn2mm::Config defaults;
    sn2mm::Config live;

    // Init first: the path is only known once configFileInit() has resolved the
    // module directory, so asking for it beforehand would read an empty string
    // and the rest of the test would silently address an empty path.
    check("init succeeds", sn2mm::configFileInit(defaults, &live));

    const wchar_t* path = sn2mm::configFilePath();
    check("settings path is not empty", path != nullptr && path[0] != L'\0');
    if (path == nullptr || path[0] == L'\0') {
        std::printf("no settings path; nothing further can be tested\n");
        return 1;
    }

    // --- first run: the template is created and is itself valid -------------
    // Removing the file and initialising again reproduces the first-run state:
    // configFileInit() writes the template when the file is absent.
    DeleteFileW(path);
    check("init on a missing file succeeds", sn2mm::configFileInit(defaults, &live));
    const DWORD created = GetFileAttributesW(path);
    check("the settings file was created", created != INVALID_FILE_ATTRIBUTES);
    checkFloat("fresh config equals the defaults", live.size, defaults.size, 1e-4f);

    // Read the generated file back through the real reader. This is the check
    // that matters most: the template is built by hand out of strings, and if it
    // does not parse the feature is dead on first run for every player.
    {
        // A reload with no edit must not change anything; more importantly, it
        // must not report the file as broken.
        for (int i = 0; i < 8; ++i) {
            sn2mm::configFileTick(&live);
            Sleep(80);
        }
        checkFloat("a fresh template reloads cleanly", live.size, defaults.size, 1e-4f);
        check("a fresh template keeps the disc visible at startup", live.visible);
        check("default basemap uses 2048 texels", live.bigMapTextureSize == 2048);
        checkFloat("a fresh template keeps the zoom", live.rangeMetres(),
                   defaults.rangeMetres(), 1e-4f);
    }

    // --- editing the file changes the live config --------------------------
    {
        static const char kEdited[] =
            "{\n"
            "  // a hand edit\n"
            "  \"size\": 300,\n"
            "  \"bigMapTextureSize\": 4096,\n"
            "  \"margin\": 40,\n"
            "  \"opacity\": 0.5,\n"
            "  \"zoomMetres\": 250,\n"
            "  \"showGrid\": false,\n"
            "  \"colPlayer\": \"#FF0000\",\n"
            "  \"readoutGap\": 12\n"
            "}\n";
        // The timestamp has to move for the watcher to notice, and NTFS stores
        // 100 ns resolution, so touching the file again is enough.
        check("edit is written", writeFile(path, kEdited));
        Sleep(50);
        check("edit is picked up",
              waitFor(
                  [&] {
                      sn2mm::configFileTick(&live);
                      // A narrow band, not "greater than": the default size has
                      // moved before and a loose comparison then passes before
                      // the watcher has even read the file.
                      return live.size > 299.0f && live.size < 301.0f;
                  },
                  3000));

        checkFloat("size applied", live.size, 300.0f, 0.01f);
        checkFloat("margin applied", live.margin, 40.0f, 0.01f);
        checkFloat("opacity applied", live.opacity, 0.5f, 0.01f);
        checkFloat("zoomMetres snapped to 250", live.rangeMetres(), 250.0f, 0.01f);
        check("showGrid applied", !live.showGrid);
        check("explicit full-resolution basemap size applied", live.bigMapTextureSize == 4096);
        check("colPlayer applied", live.colPlayer == 0xFF0000FFu);
        checkFloat("readoutGap applied", live.readoutGap, 12.0f, 0.01f);
        // Keys absent from the edit keep what they had - the whole point of
        // "delete a line and it keeps its value".
        checkFloat("an absent key keeps its value", live.readoutScale,
                   defaults.readoutScale, 1e-4f);
    }

    // --- a key deleted mid-session keeps its current value -----------------
    {
        static const char kTrimmed[] = "{\n  \"size\": 260,\n  \"bigMapTextureSize\": 1234\n}\n";
        check("trimmed edit is written", writeFile(path, kTrimmed));
        Sleep(50);
        check("trimmed edit is picked up",
              waitFor(
                  [&] {
                      sn2mm::configFileTick(&live);
                      return live.size > 259.0f && live.size < 261.0f;
                  },
                  3000));
        check("invalid texture size keeps previous value", live.bigMapTextureSize == 4096);
        checkFloat("margin keeps its previous value", live.margin, 40.0f, 0.01f);
        checkFloat("zoom keeps its previous value", live.rangeMetres(), 250.0f, 0.01f);
    }

    // --- a broken file changes nothing -------------------------------------
    {
        const float beforeSize = live.size;
        const float beforeMargin = live.margin;
        check("broken edit is written", writeFile(path, "{ \"size\": 999, \"margin\": }"));
        Sleep(50);
        // Give the watcher more than one poll interval, then assert stability:
        // a half-applied broken file would show up as size 999 while the rest
        // stayed put.
        for (int i = 0; i < 40; ++i) {
            sn2mm::configFileTick(&live);
            Sleep(20);
        }
        checkFloat("a broken file leaves size alone", live.size, beforeSize, 1e-4f);
        checkFloat("a broken file leaves margin alone", live.margin, beforeMargin, 1e-4f);
    }

    // --- the file is repaired by a valid rewrite ---------------------------
    {
        check("repair is written", writeFile(path, "{\n  \"size\": 180\n}\n"));
        Sleep(50);
        check("repair is picked up",
              waitFor(
                  [&] {
                      sn2mm::configFileTick(&live);
                      return live.size > 179.0f && live.size < 181.0f;
                  },
                  3000));
    }

    // --- out-of-range values are clamped, not accepted ---------------------
    {
        static const char kSilly[] =
            "{\n"
            "  \"size\": 99999,\n"
            "  \"opacity\": -3,\n"
            "  \"markerDotMin\": 30,\n"
            "  \"markerDotMax\": 2\n"
            "}\n";
        check("silly edit is written", writeFile(path, kSilly));
        Sleep(50);
        check("silly edit is picked up",
              waitFor(
                  [&] {
                      sn2mm::configFileTick(&live);
                      return live.size > 1000.0f;
                  },
                  3000));
        check("size is clamped to the upper bound", live.size <= 1200.0f);
        checkFloat("opacity is clamped to 0", live.opacity, 0.0f, 1e-4f);
        check("dot min does not exceed dot max", live.markerDotMin <= live.markerDotMax);
    }

    {
        check("old config is written", writeFile(path, "{ \"size\": 280 }"));
        check("old config loads at startup", sn2mm::configFileInit(defaults, &live));
        checkFloat("old config keeps its custom size", live.size, 280.0f, 1e-4f);
        check("old config uses the default basemap size", live.bigMapTextureSize == 2048);
    }

    if (g_failures != 0) {
        std::printf("%d check(s) failed\n", g_failures);
        return 1;
    }
    std::printf("all config file checks passed\n");
    return 0;
}
