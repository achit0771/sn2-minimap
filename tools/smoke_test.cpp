// smoke_test.cpp - loads the built proxy DLL outside the game and exercises
// its export.
//
// This catches the failures that would otherwise only show up as a game crash:
// a missing import, a dependency on libstdc++/winpthread, or an export that
// does not forward to the real tbs.dll. Run it before dropping the DLL into the
// game directory.
//
//   cmake --build build --target smoke_test
//   build/smoke_test.exe build/tbs.dll

#include <windows.h>

#include <cstdio>

int main(int argc, char** argv) {
    const char* dllPath = argc > 1 ? argv[1] : "build\\tbs.dll";

    std::printf("loading %s\n", dllPath);
    HMODULE module = LoadLibraryA(dllPath);
    if (module == nullptr) {
        std::printf("FAIL: LoadLibrary error %lu\n", GetLastError());
        return 1;
    }
    std::printf("ok: DLL loaded at %p\n", static_cast<void*>(module));

    auto getDeviceInfo = reinterpret_cast<HRESULT(WINAPI*)(void*)>(
        GetProcAddress(module, "Tbsi_GetDeviceInfo"));
    if (getDeviceInfo == nullptr) {
        std::printf("FAIL: Tbsi_GetDeviceInfo not exported (error %lu)\n", GetLastError());
        return 1;
    }
    std::printf("ok: Tbsi_GetDeviceInfo resolved\n");

    // A zeroed buffer is fine: the real API only writes into it. We are not
    // checking the result value, just that the call does not fault - a
    // crash here means the forward to System32\tbs.dll is broken.
    unsigned char buffer[256] = {0};
    const HRESULT hr = getDeviceInfo(buffer);
    std::printf("ok: Tbsi_GetDeviceInfo returned 0x%08lX (call did not fault)\n",
                static_cast<unsigned long>(hr));

    // The mod spawns a worker thread from DllMain, so give it a moment to run
    // and write its log before the process tears down.
    Sleep(1500);

    std::printf("PASS\n");
    return 0;
}
