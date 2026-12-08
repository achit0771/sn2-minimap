// proxy.cpp - the tbs.dll stand-in that gets our code into the game process.
//
// Why tbs.dll
// -----------
// Windows resolves a DLL by searching the directory of the *executable* first.
// Dropping a file named tbs.dll next to Subnautica2-Win64-Test.exe therefore
// means the game loads ours, and our DllMain runs - no UE4SS, no signature
// scanning, no launcher.
//
// tbs.dll was picked over the more common hijack targets because the game
// imports exactly one function from it (Tbsi_GetDeviceInfo) and no other
// component in the process uses it, so we can forward it trivially and stay
// invisible to everything else. dwmapi.dll is unavailable: SN2LAN already
// claims that slot. bcrypt.dll was rejected: EOSSDK and friends also load it
// and would break on our stub.
//
// Everything here runs under the loader lock, so it does nothing but hand the
// call through. Real work starts from DllMain on a worker thread (see mod.cpp).

#include <windows.h>

#include <string>

namespace {

// Resolve the genuine tbs.dll from System32 and cache the pointer. LoadLibrary
// on the full path never re-enters our proxy, because the search stops at the
// explicit directory.
using TbsiGetDeviceInfoFn = HRESULT(WINAPI*)(void*);

HMODULE realTbs() {
    static HMODULE cached = nullptr;
    static bool tried = false;
    if (!tried) {
        tried = true;
        wchar_t systemDir[MAX_PATH] = {0};
        const UINT len = GetSystemDirectoryW(systemDir, MAX_PATH);
        if (len > 0 && len < MAX_PATH) {
            std::wstring path(systemDir, len);
            path += L"\\tbs.dll";
            cached = LoadLibraryW(path.c_str());
        }
    }
    return cached;
}

}  // namespace

// The single export the game actually imports. Forward it verbatim; if the real
// module is somehow missing, report failure rather than lying about device
// state, which would send the game down a different TPM code path.
extern "C" __declspec(dllexport) HRESULT WINAPI Tbsi_GetDeviceInfo(void* info) {
    static TbsiGetDeviceInfoFn real = nullptr;
    if (real == nullptr) {
        HMODULE module = realTbs();
        if (module != nullptr) {
            real = reinterpret_cast<TbsiGetDeviceInfoFn>(GetProcAddress(module, "Tbsi_GetDeviceInfo"));
        }
    }
    if (real == nullptr) {
        return static_cast<HRESULT>(0x8007007E);  // HRESULT_FROM_WIN32(ERROR_MOD_NOT_FOUND)
    }
    return real(info);
}
