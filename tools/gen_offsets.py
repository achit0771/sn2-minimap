"""Generate src/offsets.h from the game's shipped PDB.

Every RVA the mod needs is resolved here, by exact MSVC decorated name, and
emitted as a C++ header. Re-run after a game update:

    python tools/gen_offsets.py

Exit code is non-zero if any required symbol is missing, so a build script can
refuse to compile against a partially resolved table.
"""
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)

sys.path.insert(0, HERE)
from gamepaths import exe_path, pdb_path

PDB = pdb_path()
EXE = exe_path()
OUT = os.path.join(ROOT, "src", "offsets.h")

S_PUB32 = 0x110E


class Msf:
    def __init__(self, path):
        self.f = open(path, "rb")
        hdr = self.f.read(64)
        if not hdr[:32].startswith(b"Microsoft C/C++ MSF 7.00"):
            raise RuntimeError("not an MSF 7.0 PDB")
        (self.block_size, _, _, self.dir_bytes, _,
         self.block_map_addr) = struct.unpack_from("<IIIIII", hdr, 32)
        nb = (self.dir_bytes + self.block_size - 1) // self.block_size
        self.f.seek(self.block_map_addr * self.block_size)
        db = struct.unpack("<%dI" % nb, self.f.read(nb * 4))
        raw = b"".join(self._block(b) for b in db)[:self.dir_bytes]
        n = struct.unpack_from("<I", raw, 0)[0]
        sizes = struct.unpack_from("<%dI" % n, raw, 4)
        off = 4 + n * 4
        self.streams = []
        for sz in sizes:
            if sz == 0xFFFFFFFF:
                self.streams.append((0, []))
                continue
            k = (sz + self.block_size - 1) // self.block_size
            blocks = struct.unpack_from("<%dI" % k, raw, off) if k else ()
            off += k * 4
            self.streams.append((sz, list(blocks)))

    def _block(self, i):
        self.f.seek(i * self.block_size)
        return self.f.read(self.block_size)

    def read_stream(self, idx):
        size, blocks = self.streams[idx]
        return b"".join(self._block(b) for b in blocks)[:size]


def read_pe_sections(path):
    """Return [(name, virtual_address, virtual_size)] for each PE section."""
    with open(path, "rb") as f:
        data = f.read()
    e = struct.unpack_from("<I", data, 0x3C)[0]
    coff = e + 4
    n = struct.unpack_from("<H", data, coff + 2)[0]
    opt_size = struct.unpack_from("<H", data, coff + 16)[0]
    opt = coff + 20
    secs = []
    s = opt + opt_size
    for i in range(n):
        o = s + i * 40
        name = data[o:o + 8].rstrip(b"\0").decode("ascii", "replace")
        vsize, vaddr = struct.unpack_from("<II", data, o + 8)
        secs.append((name, vaddr, vsize))
    return secs


def iter_public_symbols(msf, secs):
    """Yield (name, rva) for every S_PUB32 in the symbol record stream.

    The S_PUB32 payload carries a section-relative offset plus a 1-based
    section index, so the section's virtual address must be added to obtain a
    true RVA. Getting this wrong shifts every code address by 0x1000 and every
    data address by megabytes - MinHook would then happily hook the wrong
    bytes and freeze the game.
    """
    dbi = msf.read_stream(3)
    symrec_idx = struct.unpack_from("<H", dbi, 20)[0]
    body = msf.read_stream(symrec_idx)
    pos, n = 0, len(body)
    while pos + 4 <= n:
        length = struct.unpack_from("<H", body, pos)[0]
        if length < 2 or pos + 2 + length > n:
            break
        kind = struct.unpack_from("<H", body, pos + 2)[0]
        if kind == S_PUB32 and length > 10:
            off, seg = struct.unpack_from("<IH", body, pos + 8)
            end = body.find(b"\0", pos + 14)
            if end > 0 and 1 <= seg <= len(secs):
                name = body[pos + 14:end].decode("utf-8", "replace")
                yield name, secs[seg - 1][1] + off
        pos += 2 + length


# ---------------------------------------------------------------------------
# Symbols we need. (macro name, exact decorated name, comment)
# ---------------------------------------------------------------------------
WANTED = [
    # --- ImGui render path ------------------------------------------------
    ("RVA_ImGui_NewFrame", "?NewFrame@ImGui@@YAXXZ", "start of frame (SN2LAN hooks this)"),
    ("RVA_ImGui_Render", "?Render@ImGui@@YAXXZ", "hook point: draw before this runs"),
    ("RVA_ImGui_GetForegroundDrawList",
     "?GetForegroundDrawList@ImGui@@YAPEAUImDrawList@@XZ", "canvas we paint on"),
    ("RVA_ImGui_GetIO", "?GetIO@ImGui@@YAAEAUImGuiIO@@XZ", "display size"),
    ("RVA_ImDrawList_AddLine",
     "?AddLine@ImDrawList@@QEAAXAEBUImVec2@@0IM@Z", None),
    ("RVA_ImDrawList_AddCircle",
     "?AddCircle@ImDrawList@@QEAAXAEBUImVec2@@MIHM@Z", None),
    ("RVA_ImDrawList_AddCircleFilled",
     "?AddCircleFilled@ImDrawList@@QEAAXAEBUImVec2@@MIH@Z", None),
    ("RVA_ImDrawList_AddRect",
     "?AddRect@ImDrawList@@QEAAXAEBUImVec2@@0IMHM@Z", None),
    ("RVA_ImDrawList_AddRectFilled",
     "?AddRectFilled@ImDrawList@@QEAAXAEBUImVec2@@0IMH@Z", None),
    ("RVA_ImDrawList_AddTriangleFilled",
     "?AddTriangleFilled@ImDrawList@@QEAAXAEBUImVec2@@00I@Z", None),
    ("RVA_ImDrawList_AddPolyline",
     "?AddPolyline@ImDrawList@@QEAAXPEBUImVec2@@HIHM@Z", None),
    ("RVA_ImDrawList_AddConvexPolyFilled",
     "?AddConvexPolyFilled@ImDrawList@@QEAAXPEBUImVec2@@HI@Z", "filled sector (fog of war wedge)"),
    ("RVA_ImDrawList_AddText",
     "?AddText@ImDrawList@@QEAAXAEBUImVec2@@IPEBD1@Z", None),
    ("RVA_ImGui_CalcTextSize",
     "?CalcTextSize@ImGui@@YA?AUImVec2@@PEBD0_NM@Z",
     "text metrics, used to centre the readout under the disc"),
    ("RVA_ImDrawList_PathArcTo",
     "?PathArcTo@ImDrawList@@QEAAXAEBUImVec2@@MMMH@Z", None),
    # Splits the batch: everything added before it becomes its own draw command,
    # and the next vertex written starts at index 0 again. Without this a panel
    # whose geometry exceeds 65535 vertices cannot be expressed at all, because
    # ImGui indexes vertices with 16-bit values.
    ("RVA_ImDrawList_AddDrawCmd", "?AddDrawCmd@ImDrawList@@QEAAXXZ",
     "start a new draw command (resets the 16-bit vertex index)"),

    # --- game data --------------------------------------------------------
    ("RVA_GEngine", "?GEngine@@3PEAVUEngine@@EA", "root of the object graph"),
    ("RVA_GWorld", "?GWorld@@3VUWorldProxy@@A", "current world (UWorldProxy)"),
    ("RVA_GIsRequestingExit", "?GIsRequestingExit@@3_NA",
     "set while the engine shuts down; everything else is suspect once it flips"),
    ("RVA_GUObjectArray", "?GUObjectArray@@3VFUObjectArray@@A", "all live UObjects"),
    ("RVA_World_Tick", "?Tick@UWorld@@QEAAXW4ELevelTick@@M@Z",
     "the loader hooks this; plugin callbacks come via register_world_tick"),
    ("RVA_Engine_GetFirstLocalPlayerController",
     "?GetFirstLocalPlayerController@UEngine@@QEAAPEAVAPlayerController@@PEBVUWorld@@@Z", None),
    ("RVA_PlayerController_GetLocalPlayer",
     "?GetLocalPlayer@APlayerController@@QEBAPEAVULocalPlayer@@XZ", None),
    ("RVA_GameplayStatics_GetPlayerPawn",
     "?GetPlayerPawn@UGameplayStatics@@SAPEAVAPawn@@PEBVUObject@@H@Z", None),
    ("RVA_GameplayStatics_GetPlayerCharacter",
     "?GetPlayerCharacter@UGameplayStatics@@SAPEAVACharacter@@PEBVUObject@@H@Z", None),
    ("RVA_GameplayStatics_GetAllActorsOfClass",
     "?GetAllActorsOfClass@UGameplayStatics@@SAXPEBVUObject@@V?$TSubclassOf@VAActor@@@@AEAV?$TArray@PEAVAActor@@V?$TSizedDefaultAllocator@$0CA@@@@@@Z", None),
    ("RVA_Actor_GetActorLocation",
     "?GetActorLocation@AActor@@QEBA?AU?$TVector@N@Math@UE@@XZ", None),
    ("RVA_Actor_GetActorForwardVector",
     "?GetActorForwardVector@AActor@@QEBA?AU?$TVector@N@Math@UE@@XZ", None),
    ("RVA_Pawn_GetPawnViewLocation",
     "?GetPawnViewLocation@APawn@@UEBA?AU?$TVector@N@Math@UE@@XZ",
     "eye position; fallback when the actor has no root component"),
    ("RVA_Actor_StaticClass", "?StaticClass@AActor@@SAPEAVUClass@@XZ", None),
    ("RVA_UObject_GetWorld", "?GetWorld@UObject@@UEBAPEAVUWorld@@XZ", None),
    # Look-input lock. A WH_MOUSE_LL hook cannot stop the camera turning on a
    # drag: the game reads camera deltas from raw input (WM_INPUT), which the OS
    # delivers before WM_MOUSEMOVE, so swallowing the message is too late. What
    # does work is the engine's own gate - APlayerController::AddYawInput calls
    # IsLookInputIgnored() first and drops the delta when it returns true.
    # SetIgnoreLookInput only bumps a counter at AController+0x37a
    # (`movzx eax,[rcx+0x37a] ; ... ; mov [rcx+0x37a],eax`), so it is cheap and
    # re-entrant as long as every set(true) is balanced by a set(false).
    ("RVA_Controller_SetIgnoreLookInput", "?SetIgnoreLookInput@AController@@UEAAX_N@Z",
     "look-input gate: true while a drag on the disc is being swallowed"),
    ("RVA_World_LineTraceSingleByChannel",
     "?LineTraceSingleByChannel@UWorld@@QEBA_NAEAUFHitResult@@AEBU?$TVector@N@Math@UE@@1W4ECollisionChannel@@AEBUFCollisionQueryParams@@AEBUFCollisionResponseParams@@@Z", None),
    ("RVA_Canvas_Project",
     "?Project@UCanvas@@QEBA?AU?$TVector@N@Math@UE@@U234@_N@Z", None),
    ("RVA_GameplayStatics_ProjectWorldToScreen",
     "?ProjectWorldToScreen@UGameplayStatics@@SA_NPEBVAPlayerController@@AEBU?$TVector@N@Math@UE@@AEAU?$TVector2@N@45@_N@Z", None),
    ("RVA_UWEImGuiWindowManager_Tick",
     "?Tick@UUWEImGuiWindowManager@@UEAAXM@Z", "proves game-side ImGui is live"),

    # --- marker layer ------------------------------------------------------
    # The marker layer classifies actors by the *name* of their UClass, because
    # the classes it used to query (UWEPingMarker, ASN2PossessableVehicle,
    # ASN2Trident, ASN2SubmersibleActor, AUWESculpturalBaseActor) all resolve
    # correctly and all have zero instances in the shipped build. Names are read
    # through the engine's own accessors rather than by reimplementing the
    # FNamePool layout: GetEntry takes the 32-bit FNameEntryId stored in
    # UObject::NamePrivate, and GetName copies the entry out as wchar_t[256].
    ("RVA_FName_GetEntry", "?GetEntry@FName@@SAPEBUFNameEntry@@UFNameEntryId@@@Z",
     "FNameEntryId -> FNameEntry*"),
    ("RVA_FNameEntry_GetName", "?GetName@FNameEntry@@QEBAXAEAY0EAA@_W@Z",
     "FNameEntry -> wchar_t[256]"),

    # --- terrain -----------------------------------------------------------
    # The landscape already keeps its heightfield in memory, and this accessor
    # samples it directly. That is what makes a terrain grid affordable: one
    # call per cell instead of one line trace per cell.
    ("RVA_LandscapeProxy_GetHeightAtLocation",
     "?GetHeightAtLocation@ALandscapeProxy@@QEBA?AU?$TOptional@M@@U?$TVector@N@Math@UE@@W4EHeightfieldSource@@@Z",
     "heightfield sample: TOptional<float> out, FVector in centimetres"),

    # --- textures ----------------------------------------------------------
    # The fullscreen map used to be painted as one rectangle per run of equal
    # colour, which capped its detail at the block size the vertex budget could
    # afford (18 px blocks at the default zoom: a 13.9 m square per colour).
    # A texture removes that cap entirely - the same panel becomes four
    # vertices - so the basemap can show the baked map at its own resolution.
    #
    # The game has no ImGui DX12 backend; its ImGui module (FImGuiModule) wraps
    # engine textures. So a texture here means a UTexture2D, registered with the
    # module to get an integer id, and referenced from ImDrawList::AddImage.
    ("RVA_ImDrawList_AddImage",
     "?AddImage@ImDrawList@@QEAAXUImTextureRef@@AEBUImVec2@@111I@Z",
     "textured quad: ImTextureRef by pointer, then pMin/pMax/uvMin/uvMax, col"),
    ("RVA_UTexture2D_CreateTransient",
     "?CreateTransient@UTexture2D@@SAPEAV1@HHW4EPixelFormat@@VFName@@V?$TArrayView@$$CBE_J@@@Z",
     "build a UTexture2D from pixels: width, height, format, name, TArrayView<const uint8>"),
    ("RVA_FlushRenderingCommands",
     "?FlushRenderingCommands@@YAXXZ",
     "block until the render thread has drained - needed before the first draw of a new texture"),
    ("RVA_FImGuiModule_Get",
     "?Get@FImGuiModule@@SAAEAV1@XZ",
     "the module singleton that owns the texture id table"),
    ("RVA_FImGuiModule_RegisterTexture",
     "?RegisterTexture@FImGuiModule@@UEAA?AVFImGuiTextureHandle@@AEBVFName@@PEAVUTexture@@_N@Z",
     "texture -> FImGuiTextureHandle{Name, TextureId}; the id is what ImTextureRef carries"),
    ("RVA_FName_Construct",
     "??0FName@@QEAA@PEBD@Z",
     "FName from a narrow string, needed to name the texture"),
    ("RVA_UObjectBaseUtility_SetInternalFlags",
     "?SetInternalFlags@UObjectBaseUtility@@QEBAXW4EInternalObjectFlags@@@Z",
     "set GC-side flags; RootSet is what keeps a hand-built UObject alive"),
]


def main():
    if not os.path.exists(PDB):
        print("PDB not found: %s" % PDB, file=sys.stderr)
        return 1
    msf = Msf(PDB)
    secs = read_pe_sections(EXE)
    print("scanning public symbols...")
    found = {}
    total = 0
    for name, rva in iter_public_symbols(msf, secs):
        total += 1
        if name in found:
            continue
        for macro, decorated, _ in WANTED:
            if decorated == name:
                found[macro] = rva
                break
    print("scanned %d public symbols, matched %d / %d required"
          % (total, len(found), len(WANTED)))

    missing = [m for m, d, _ in WANTED if m not in found]
    if missing:
        print("\nMISSING SYMBOLS:", file=sys.stderr)
        for m in missing:
            print("  %s" % m, file=sys.stderr)
        return 2

    lines = [
        "// offsets.h - GENERATED FILE, DO NOT EDIT.",
        "//",
        "// Produced by tools/gen_offsets.py from the PDB that ships with the game.",
        "// Source: Subnautica2-Win64-Test.pdb (Steam \"experimental\" branch).",
        "//",
        "// To regenerate after a game update:",
        "//     python tools/gen_offsets.py",
        "//",
        "// Every entry is an image-base-relative address (RVA). Add the module",
        "// base from GetModuleHandleW(nullptr) to get an absolute pointer.",
        "#pragma once",
        "",
        "#include <cstdint>",
        "",
        "namespace sn2mm::rva {",
        "",
    ]
    group = None
    for macro, decorated, comment in WANTED:
        if comment in ("hook point: draw after this returns", "canvas we paint on", "display size"):
            if group != "imgui":
                lines.append("// --- ImGui ---------------------------------------------------------")
                group = "imgui"
        elif comment in ("root of the object graph", "all live UObjects", "current world (UWorldProxy)",
                         "hook point: captures the world pointer"):
            if group != "game":
                lines.append("")
                lines.append("// --- game ----------------------------------------------------------")
                group = "game"
        elif comment == "proves game-side ImGui is live":
            if group != "uwe":
                lines.append("")
                lines.append("// --- UWE game classes ----------------------------------------------")
                group = "uwe"
        elif comment and (comment.startswith("class accessor:") or
                          comment == "engine array disposal"):
            if group != "markers":
                lines.append("")
                lines.append("// --- marker layer ---------------------------------------------------")
                group = "markers"
        if comment:
            lines.append("// %s" % comment)
        lines.append("constexpr uintptr_t %s = 0x%08X;" % (macro, found[macro]))
    lines.append("")
    lines.append("}  // namespace sn2mm::rva")
    lines.append("")

    os.makedirs(os.path.dirname(OUT), exist_ok=True)
    with open(OUT, "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(lines))
    print("wrote %s" % OUT)
    return 0


if __name__ == "__main__":
    sys.exit(main())
