// offsets.h - GENERATED FILE, DO NOT EDIT.
//
// Produced by tools/gen_offsets.py from the PDB that ships with the game.
// Source: Subnautica2-Win64-Test.pdb (Steam "experimental" branch).
//
// To regenerate after a game update:
//     python tools/gen_offsets.py
//
// Every entry is an image-base-relative address (RVA). Add the module
// base from GetModuleHandleW(nullptr) to get an absolute pointer.
#pragma once

#include <cstdint>

namespace sn2mm::rva {

// start of frame (SN2LAN hooks this)
constexpr uintptr_t RVA_ImGui_NewFrame = 0x06089110;
// hook point: draw before this runs
constexpr uintptr_t RVA_ImGui_Render = 0x06096D70;
// --- ImGui ---------------------------------------------------------
// canvas we paint on
constexpr uintptr_t RVA_ImGui_GetForegroundDrawList = 0x0606E0A0;
// display size
constexpr uintptr_t RVA_ImGui_GetIO = 0x0606E330;
constexpr uintptr_t RVA_ImDrawList_AddLine = 0x05FDF880;
constexpr uintptr_t RVA_ImDrawList_AddCircle = 0x05FDD100;
constexpr uintptr_t RVA_ImDrawList_AddCircleFilled = 0x05FDD1E0;
constexpr uintptr_t RVA_ImDrawList_AddRect = 0x05FE0E40;
constexpr uintptr_t RVA_ImDrawList_AddRectFilled = 0x05FE0F40;
constexpr uintptr_t RVA_ImDrawList_AddTriangleFilled = 0x05FE2A20;
constexpr uintptr_t RVA_ImDrawList_AddPolyline = 0x05FDFEF0;
// filled sector (fog of war wedge)
constexpr uintptr_t RVA_ImDrawList_AddConvexPolyFilled = 0x05FDE160;
constexpr uintptr_t RVA_ImDrawList_AddText = 0x05FE13B0;
// text metrics, used to centre the readout under the disc
constexpr uintptr_t RVA_ImGui_CalcTextSize = 0x05FF2E40;
constexpr uintptr_t RVA_ImDrawList_PathArcTo = 0x0608EBC0;
// start a new draw command (resets the 16-bit vertex index)
constexpr uintptr_t RVA_ImDrawList_AddDrawCmd = 0x05FDE7F0;

// --- game ----------------------------------------------------------
// root of the object graph
constexpr uintptr_t RVA_GEngine = 0x0DC54ED8;
// current world (UWorldProxy)
constexpr uintptr_t RVA_GWorld = 0x0DC51A08;
// set while the engine shuts down; everything else is suspect once it flips
constexpr uintptr_t RVA_GIsRequestingExit = 0x0D9955A4;
// all live UObjects
constexpr uintptr_t RVA_GUObjectArray = 0x0DA89670;
// the loader hooks this; plugin callbacks come via register_world_tick
constexpr uintptr_t RVA_World_Tick = 0x0487FC80;
constexpr uintptr_t RVA_Engine_GetFirstLocalPlayerController = 0x04FC6970;
constexpr uintptr_t RVA_PlayerController_GetLocalPlayer = 0x04B52890;
constexpr uintptr_t RVA_GameplayStatics_GetPlayerPawn = 0x046D7DB0;
constexpr uintptr_t RVA_GameplayStatics_GetPlayerCharacter = 0x046D7890;
constexpr uintptr_t RVA_GameplayStatics_GetAllActorsOfClass = 0x046D4370;
constexpr uintptr_t RVA_Actor_GetActorLocation = 0x041A29C0;
constexpr uintptr_t RVA_Actor_GetActorForwardVector = 0x066FD840;
// eye position; fallback when the actor has no root component
constexpr uintptr_t RVA_Pawn_GetPawnViewLocation = 0x04A69CF0;
constexpr uintptr_t RVA_Actor_StaticClass = 0x03979990;
constexpr uintptr_t RVA_UObject_GetWorld = 0x017B3F60;
// look-input gate: true while a drag on the disc is being swallowed
constexpr uintptr_t RVA_Controller_SetIgnoreLookInput = 0x045846B0;
constexpr uintptr_t RVA_World_LineTraceSingleByChannel = 0x04431800;
constexpr uintptr_t RVA_Canvas_Project = 0x04ECA720;
constexpr uintptr_t RVA_GameplayStatics_ProjectWorldToScreen = 0x046ECE30;

// --- UWE game classes ----------------------------------------------
// proves game-side ImGui is live
constexpr uintptr_t RVA_UWEImGuiWindowManager_Tick = 0x01303EE0;
// FNameEntryId -> FNameEntry*
constexpr uintptr_t RVA_FName_GetEntry = 0x015CE370;
// FNameEntry -> wchar_t[256]
constexpr uintptr_t RVA_FNameEntry_GetName = 0x015D11F0;
// heightfield sample: TOptional<float> out, FVector in centimetres
constexpr uintptr_t RVA_LandscapeProxy_GetHeightAtLocation = 0x03985520;
// textured quad: ImTextureRef by pointer, then pMin/pMax/uvMin/uvMax, col
constexpr uintptr_t RVA_ImDrawList_AddImage = 0x05FDF340;
// build a UTexture2D from pixels: width, height, format, name, TArrayView<const uint8>
constexpr uintptr_t RVA_UTexture2D_CreateTransient = 0x04E3B7A0;
// block until the render thread has drained - needed before the first draw of a new texture
constexpr uintptr_t RVA_FlushRenderingCommands = 0x0390CB30;
// the module singleton that owns the texture id table
constexpr uintptr_t RVA_FImGuiModule_Get = 0x060F2410;
// texture -> FImGuiTextureHandle{Name, TextureId}; the id is what ImTextureRef carries
constexpr uintptr_t RVA_FImGuiModule_RegisterTexture = 0x05E8C730;
// FName from a narrow string, needed to name the texture
constexpr uintptr_t RVA_FName_Construct = 0x015B8440;
// set GC-side flags; RootSet is what keeps a hand-built UObject alive
constexpr uintptr_t RVA_UObjectBaseUtility_SetInternalFlags = 0x01873160;

}  // namespace sn2mm::rva
