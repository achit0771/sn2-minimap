// test_usermarks.cpp - what markers_<saveid>.json has to guarantee.
//
// The store is the only state this mod writes, so the properties worth checking
// are the ones whose failure is silent:
//
//   * a round trip keeps the numbers exactly (a mark that drifts is a mark in the
//     wrong place, and nothing else would notice);
//   * a file cut short by a crash loses the last line and nothing else;
//   * a bad index in the file is clamped rather than read out of bounds;
//   * a full list refuses to add instead of overwriting;
//   * remove() keeps the order of everything after the hole.
//
// It runs against a scratch directory it creates and deletes, so it needs neither
// the game nor a save.
#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

#include "ui/usermarks.h"

using namespace sn2mm;

namespace {

int g_failures = 0;

void check(const char* what, bool condition) {
    if (!condition) {
        std::printf("FAIL %s\n", what);
        ++g_failures;
    }
}

void checkNear(const char* what, double got, double want, double tolerance) {
    if (std::fabs(got - want) > tolerance) {
        std::printf("FAIL %s: got %.4f want %.4f\n", what, got, want);
        ++g_failures;
    }
}

std::wstring scratchDirectory() {
    std::wstring base(MAX_PATH, L'\0');
    const DWORD n = GetTempPathW(MAX_PATH, base.data());
    base.resize(n);
    return base + L"sn2mm-marks-" + std::to_wstring(GetCurrentProcessId());
}

std::wstring markPath(const std::wstring& directory, const char* saveId) {
    std::wstring path = directory + L"\\markers_";
    for (const char* c = saveId; *c != '\0'; ++c) {
        path += static_cast<wchar_t>(*c);
    }
    return path + L".json";
}

bool fileExists(const std::wstring& path) {
    const DWORD attr = GetFileAttributesW(path.c_str());
    return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

std::string readFile(const std::wstring& path) {
    FILE* file = _wfopen(path.c_str(), L"rb");
    if (file == nullptr) return std::string();
    std::string text;
    char chunk[512];
    std::size_t got = 0;
    while ((got = std::fread(chunk, 1, sizeof(chunk), file)) > 0) {
        text.append(chunk, got);
    }
    std::fclose(file);
    return text;
}

void writeFile(const std::wstring& path, const std::string& text) {
    FILE* file = _wfopen(path.c_str(), L"wb");
    if (file == nullptr) return;
    std::fwrite(text.data(), 1, text.size(), file);
    std::fclose(file);
}

void removeDirectory(const std::wstring& directory) {
    WIN32_FIND_DATAW data{};
    HANDLE handle = FindFirstFileW((directory + L"\\*").c_str(), &data);
    if (handle != INVALID_HANDLE_VALUE) {
        do {
            if (data.cFileName[0] == L'.') continue;
            DeleteFileW((directory + L"\\" + data.cFileName).c_str());
        } while (FindNextFileW(handle, &data));
        FindClose(handle);
    }
    RemoveDirectoryW(directory.c_str());
}

}  // namespace

int main() {
    const std::wstring directory = scratchDirectory();
    CreateDirectoryW(directory.c_str(), nullptr);
    const std::wstring path = markPath(directory, "savegame_0");

    // --- a missing file is the first mark, not an error ---------------------
    {
        UserMarkStore store;
        // bindTo() returns whether an existing file was read, so an empty
        // directory is false and still a success: there is simply nothing there.
        check("binding to an empty directory reports no file",
              !store.bindTo("savegame_0", directory.c_str()));
        check("empty directory loads zero marks", store.count() == 0);
        check("save id is kept", std::strcmp(store.saveId(), "savegame_0") == 0);
        check("binding wrote nothing", !fileExists(path));
    }

    // --- round trip ---------------------------------------------------------
    {
        UserMarkStore store;
        store.bindTo("savegame_0", directory.c_str());
        const int a = store.add(-123456.0, 654321.0, -1200.0);
        const int b = store.add(1000.0, -2000.0, -300.0);
        check("add returns consecutive indices", a == 0 && b == 1);
        check("file exists after add", fileExists(path));

        store.setLabel(a, 3);
        store.setColour(b, 5);
        check("label is set", store.at(a).label == 3);
        check("colour is set", store.at(b).colour == 5);
    }
    {
        UserMarkStore store;
        store.bindTo("savegame_0", directory.c_str());
        check("round trip keeps the count", store.count() == 2);
        if (store.count() == 2) {
            checkNear("round trip x", store.at(0).xCm, -123456.0, 0.01);
            checkNear("round trip y", store.at(0).yCm, 654321.0, 0.01);
            checkNear("round trip z", store.at(0).zCm, -1200.0, 0.01);
            check("round trip label", store.at(0).label == 3);
            check("round trip colour", store.at(1).colour == 5);
        }
    }

    // --- the file's own shape ----------------------------------------------
    {
        const std::string text = readFile(path);
        check("file starts with a header line", text.rfind("{\"v\":1", 0) == 0);
        check("header names the save", text.find("\"save\":\"savegame_0\"") != std::string::npos);
        check("one line per mark", std::count(text.begin(), text.end(), '\n') == 3);
        check("no temporary file left behind", !fileExists(path + L".tmp"));
    }

    // --- a truncated last line costs only that line -------------------------
    {
        const std::wstring truncated = markPath(directory, "truncated");
        writeFile(truncated, "{\"v\":1,\"save\":\"truncated\"}\n"
                             "{\"x\":10.0,\"y\":20.0,\"z\":-5.0,\"label\":1,\"colour\":2}\n"
                             "{\"x\":30.0,\"y\":");
        UserMarkStore store;
        store.bindTo("truncated", directory.c_str());
        check("truncated file keeps the complete mark", store.count() == 1);
        if (store.count() == 1) {
            checkNear("truncated file keeps its x", store.at(0).xCm, 10.0, 0.01);
            check("truncated file keeps its label", store.at(0).label == 1);
        }
    }

    // --- bad indices are clamped, not read out of bounds --------------------
    {
        const std::wstring bad = markPath(directory, "bad");
        writeFile(bad, "{\"v\":1,\"save\":\"bad\"}\n"
                       "{\"x\":1.0,\"y\":2.0,\"z\":0.0,\"label\":9999,\"colour\":-4}\n");
        UserMarkStore store;
        store.bindTo("bad", directory.c_str());
        check("bad indices still load one mark", store.count() == 1);
        if (store.count() == 1) {
            check("label is clamped into range", store.at(0).label == kUserMarkLabelCount - 1);
            check("colour is clamped into range", store.at(0).colour == 0);
        }
    }

    // --- remove keeps the order of what follows ----------------------------
    {
        const std::wstring ordered = markPath(directory, "ordered");
        writeFile(ordered, "{\"v\":1,\"save\":\"ordered\"}\n"
                           "{\"x\":1.0,\"y\":0.0,\"z\":0.0,\"label\":0,\"colour\":0}\n"
                           "{\"x\":2.0,\"y\":0.0,\"z\":0.0,\"label\":0,\"colour\":0}\n"
                           "{\"x\":3.0,\"y\":0.0,\"z\":0.0,\"label\":0,\"colour\":0}\n");
        UserMarkStore store;
        store.bindTo("ordered", directory.c_str());
        check("three marks load", store.count() == 3);
        check("remove the middle one", store.remove(1));
        check("two marks remain", store.count() == 2);
        if (store.count() == 2) {
            checkNear("the first is untouched", store.at(0).xCm, 1.0, 0.01);
            checkNear("the last moved up", store.at(1).xCm, 3.0, 0.01);
        }
        check("out of range remove fails", !store.remove(5));

        UserMarkStore reloaded;
        reloaded.bindTo("ordered", directory.c_str());
        check("the removal was written", reloaded.count() == 2);
    }

    // --- clear drops every mark and writes the header-only file -------------
    {
        UserMarkStore store;
        store.bindTo("cleared", directory.c_str());
        store.add(1.0, 2.0, 0.0);
        store.add(3.0, 4.0, 0.0);
        check("two marks before clear", store.count() == 2);
        check("clear reports the number removed", store.clear() == 2);
        check("clear leaves the list empty", store.count() == 0);
        check("clear on an empty list does nothing", store.clear() == 0);

        UserMarkStore reloaded;
        reloaded.bindTo("cleared", directory.c_str());
        check("clear was written to disk", reloaded.count() == 0);
        const std::string text = readFile(markPath(directory, "cleared"));
        check("the header survives the clear", text.rfind("{\"v\":1", 0) == 0);
        check("no mark lines survive the clear", text.find("\"x\"") == std::string::npos);
    }

    // --- a full list refuses to add ----------------------------------------
    {
        UserMarkStore store;
        store.bindTo("full", directory.c_str());
        for (int i = 0; i < kMaxUserMarks; ++i) {
            store.add(static_cast<double>(i), 0.0, 0.0);
        }
        check("the list fills to its limit", store.count() == kMaxUserMarks);
        check("adding past the limit returns -1", store.add(1.0, 1.0, 1.0) == -1);
        check("the count did not move", store.count() == kMaxUserMarks);
    }

    // --- a different save is a different file ------------------------------
    {
        UserMarkStore store;
        store.bindTo("savegame_1", directory.c_str());
        check("a new save starts empty", store.count() == 0);
        store.add(7.0, 8.0, 0.0);
        check("and writes its own file", fileExists(markPath(directory, "savegame_1")));
        check("without touching the first", fileExists(path));
        check("the first file still has two marks", readFile(path).find("\"x\"") != std::string::npos);
    }

    // --- a pinned save id wins over detection ------------------------------
    {
        UserMarkStore store;
        store.init("pinned-save");
        check("a pinned save id is used verbatim",
              std::strcmp(store.saveId(), "pinned-save") == 0);
    }

    // --- an empty save id falls back rather than making markers_.json ------
    {
        UserMarkStore store;
        store.bindTo("", directory.c_str());
        check("empty save id becomes default", std::strcmp(store.saveId(), "default") == 0);
        store.add(1.0, 2.0, 0.0);
        check("default has its own file", fileExists(markPath(directory, "default")));
    }

    removeDirectory(directory);

    if (g_failures == 0) {
        std::printf("all user mark checks passed\n");
        return 0;
    }
    std::printf("%d user mark check(s) failed\n", g_failures);
    return 1;
}
