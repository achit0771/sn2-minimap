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
constexpr uintptr_t RVA_ImGui_NewFrame = 0x060830D0;
// hook point: draw before this runs
constexpr uintptr_t RVA_ImGui_Render = 0x06090D30;
// --- ImGui ---------------------------------------------------------
// canvas we paint on
constexpr uintptr_t RVA_ImGui_GetForegroundDrawList = 0x06068060;
// display size
constexpr uintptr_t RVA_ImGui_GetIO = 0x060682F0;
constexpr uintptr_t RVA_ImDrawList_AddLine = 0x05FD9C80;
constexpr uintptr_t RVA_ImDrawList_AddCircle = 0x05FD7500;
constexpr uintptr_t RVA_ImDrawList_AddCircleFilled = 0x05FD75E0;
constexpr uintptr_t RVA_ImDrawList_AddRect = 0x05FDB240;
constexpr uintptr_t RVA_ImDrawList_AddRectFilled = 0x05FDB340;
constexpr uintptr_t RVA_ImDrawList_AddTriangleFilled = 0x05FDCE20;
constexpr uintptr_t RVA_ImDrawList_AddPolyline = 0x05FDA2F0;
// filled sector (fog of war wedge)
constexpr uintptr_t RVA_ImDrawList_AddConvexPolyFilled = 0x05FD8560;
constexpr uintptr_t RVA_ImDrawList_AddText = 0x05FDB7B0;
// text metrics, used to centre the readout under the disc
constexpr uintptr_t RVA_ImGui_CalcTextSize = 0x05FED240;
constexpr uintptr_t RVA_ImDrawList_PathArcTo = 0x06088B80;

// --- game ----------------------------------------------------------
// root of the object graph
constexpr uintptr_t RVA_GEngine = 0x0DC4AED8;
// current world (UWorldProxy)
constexpr uintptr_t RVA_GWorld = 0x0DC47A08;
// set while the engine shuts down; everything else is suspect once it flips
constexpr uintptr_t RVA_GIsRequestingExit = 0x0D98B5A4;
// all live UObjects
constexpr uintptr_t RVA_GUObjectArray = 0x0DA7F670;
// SN2LAN hooks this - do not use
constexpr uintptr_t RVA_World_Tick = 0x0487FCE0;
// game-thread hook point for sampling player state
constexpr uintptr_t RVA_GameViewportClient_Tick = 0x046F7AB0;
constexpr uintptr_t RVA_Engine_GetFirstLocalPlayerController = 0x04FC69D0;
constexpr uintptr_t RVA_PlayerController_GetLocalPlayer = 0x04B528F0;
constexpr uintptr_t RVA_GameplayStatics_GetPlayerPawn = 0x046D7E10;
constexpr uintptr_t RVA_GameplayStatics_GetPlayerCharacter = 0x046D78F0;
constexpr uintptr_t RVA_GameplayStatics_GetAllActorsOfClass = 0x046D43D0;
constexpr uintptr_t RVA_Actor_GetActorLocation = 0x041A2A20;
constexpr uintptr_t RVA_Actor_GetActorForwardVector = 0x066F72B0;
// eye position; fallback when the actor has no root component
constexpr uintptr_t RVA_Pawn_GetPawnViewLocation = 0x04A69D50;
constexpr uintptr_t RVA_Actor_StaticClass = 0x039799C0;
constexpr uintptr_t RVA_UObject_GetWorld = 0x017B3F60;
constexpr uintptr_t RVA_World_LineTraceSingleByChannel = 0x04431860;
constexpr uintptr_t RVA_Canvas_Project = 0x04ECA780;
constexpr uintptr_t RVA_GameplayStatics_ProjectWorldToScreen = 0x046ECE90;

// --- UWE game classes ----------------------------------------------
// proves game-side ImGui is live
constexpr uintptr_t RVA_UWEImGuiWindowManager_Tick = 0x01303EE0;

}  // namespace sn2mm::rva
