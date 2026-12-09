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

// --- game ----------------------------------------------------------
// root of the object graph
constexpr uintptr_t RVA_GEngine = 0x0DC54ED8;
// current world (UWorldProxy)
constexpr uintptr_t RVA_GWorld = 0x0DC51A08;
// set while the engine shuts down; everything else is suspect once it flips
constexpr uintptr_t RVA_GIsRequestingExit = 0x0D9955A4;
// all live UObjects
constexpr uintptr_t RVA_GUObjectArray = 0x0DA89670;
// SN2LAN hooks this - do not use
constexpr uintptr_t RVA_World_Tick = 0x0487FC80;
// game-thread hook point for sampling player state
constexpr uintptr_t RVA_GameViewportClient_Tick = 0x046F7A50;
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
constexpr uintptr_t RVA_World_LineTraceSingleByChannel = 0x04431800;
constexpr uintptr_t RVA_Canvas_Project = 0x04ECA720;
constexpr uintptr_t RVA_GameplayStatics_ProjectWorldToScreen = 0x046ECE30;

// --- UWE game classes ----------------------------------------------
// proves game-side ImGui is live
constexpr uintptr_t RVA_UWEImGuiWindowManager_Tick = 0x01303EE0;

// --- marker layer ---------------------------------------------------
// class accessor: beacons and signals
constexpr uintptr_t RVA_Class_AUWEPingMarker = 0x069E9370;
// class accessor: Tadpole and friends
constexpr uintptr_t RVA_Class_ASN2PossessableVehicle = 0x078D2150;
// class accessor: the big submarine
constexpr uintptr_t RVA_Class_ASN2Trident = 0x078FE3A0;
// class accessor: standalone submersibles
constexpr uintptr_t RVA_Class_ASN2SubmersibleActor = 0x078F7440;
// class accessor: one actor per base
constexpr uintptr_t RVA_Class_AUWESculpturalBaseActor = 0x06A030C0;
// engine array disposal
constexpr uintptr_t RVA_FMemory_Free = 0x013E6B70;

}  // namespace sn2mm::rva
