// Debug messages, file loading information and ghost mode keyboard controls.

#include "DebugTools.h"

#include <AC4/FastLoadSerializer.h>
#include <AC4/ObjectManager.h>
#include <AC4/PadManager.h>
#include <AC4/Scimitar/LoadingThread.h>
#include <AC4/SharedData.h>

#include <cstring>

namespace
{
	using namespace DebugTools;

	SharedData::LastLoadedFile* LastLoaded = nullptr;
	constexpr uintptr_t DebugLoggingStateAddr = 0x27BF080;

	constexpr uintptr_t DebugPrintAddr = 0x80A063;
	constexpr size_t DebugPrintSize = 5;
	uintptr_t DebugPrintJumpBack = DebugPrintAddr + DebugPrintSize;

	constexpr uintptr_t StreamFileCountAddr = 0xA53CDE;
	constexpr size_t StreamFileCountSize = 6;
	uintptr_t StreamFileCountJumpBack = StreamFileCountAddr + StreamFileCountSize;

	constexpr uintptr_t StreamFileReadAddr = 0xA53DD1;
	constexpr size_t StreamFileReadSize = 6;
	uintptr_t StreamFileReadJumpBack = StreamFileReadAddr + StreamFileReadSize;

	constexpr uintptr_t PrefetchGroupAddr = 0x4DD9BD0;

	constexpr uintptr_t ReadObjectNameAddr = 0xA4B2D8;
	constexpr size_t ReadObjectNameSize = 0xD;
	uintptr_t ReadObjectNameJumpBack = ReadObjectNameAddr + ReadObjectNameSize;

	constexpr uintptr_t PreRegisterObjectAddr = 0xA2026B;
	constexpr size_t PreRegisterObjectSize = 0xA;
	uintptr_t PreRegisterObjectJumpBack = PreRegisterObjectAddr + PreRegisterObjectSize;

	constexpr uintptr_t GhostStickHijackedCallAddr = 0x138E977;
	constexpr uintptr_t GhostVerticalInputAddr = 0x138E980;
	constexpr size_t GhostVerticalInputSize = 7;
	uintptr_t GhostVerticalInputJumpBack = GhostVerticalInputAddr + GhostVerticalInputSize;

	constexpr uintptr_t GhostExitKeyAddr = 0x13C0D42;

	constexpr size_t BinStreamReadBufferIndex = 9;
	constexpr size_t BinStreamSkipIndex = 16;

	volatile int StreamFileCount = 0;
	volatile int StreamFilesRead = 0;

	bool(__thiscall* StickHijackedByOther)(void* controlScheme, int stick) = nullptr;

	alignas(16) float GhostVerticalSpeed[4] = {};

	void __cdecl PrintDebugMessage(const char* message)
	{
		if (message)
		{
			Print("Debug: %s", message);
		}
	}

	void __declspec(naked) DebugPrint()
	{
		__asm
		{
			cmp Toggles.PrintDebugMessages, 0
			je Original

			pushad
			push dword ptr [ebp + 0x8]
			call PrintDebugMessage
			add esp, 0x4
			popad

		Original:
			mov ecx, [ecx + 0x8]
			mov eax, [ecx]
			jmp DebugPrintJumpBack
		}
	}

	void __declspec(naked) StreamFileCountHook()
	{
		__asm
		{
			mov ecx, [esi + 0x3C]
			mov eax, [esi + 0x38]
			mov StreamFileCount, ecx
			mov StreamFilesRead, 0
			jmp StreamFileCountJumpBack
		}
	}

	void __declspec(naked) StreamFileReadHook()
	{
		__asm
		{
			inc dword ptr [ebp - 0x10]
			lock inc StreamFilesRead
			add eax, 0x20
			jmp StreamFileReadJumpBack
		}
	}

	void __cdecl ReadObjectName(void* stream, uint32_t length)
	{
		using ReadBufferFunc = bool(__thiscall*)(void*, void*, uint32_t);
		using SkipFunc = void(__thiscall*)(void*, uint32_t);

		void** vtable = *static_cast<void***>(stream);

		char name[sizeof(SharedData::LastLoadedFile::Name)];
		uint32_t nameLength = length < sizeof(name) - 1 ? length : (uint32_t)sizeof(name) - 1;

		reinterpret_cast<ReadBufferFunc>(vtable[BinStreamReadBufferIndex])(stream, name, nameLength);
		name[nameLength] = '\0';

		if (length > nameLength)
		{
			reinterpret_cast<SkipFunc>(vtable[BinStreamSkipIndex])(stream, length - nameLength);
		}

		if (LastLoaded)
		{
			memcpy(LastLoaded->Name, name, nameLength + 1);
		}
	}

	void __declspec(naked) ReadObjectNameHook()
	{
		__asm
		{
			pushad
			push dword ptr [ebp - 0x4]
			push esi
			call ReadObjectName
			add esp, 0x8
			popad
			jmp ReadObjectNameJumpBack
		}
	}

	void __cdecl LogFileLoad()
	{
		Print("Loading file: 0x%016llX", LastLoaded ? LastLoaded->ID : 0);
	}

	void __declspec(naked) PreRegisterObjectHook()
	{
		__asm
		{
			mov [eax], ecx
			mov [eax + 0x4], edx
			push eax
			mov eax, LastLoaded
			test eax, eax
			jz NotRecorded
			mov [eax], ecx
			mov [eax + 0x4], edx

		NotRecorded:
			pop eax

			cmp Toggles.PrintFileLoaderMessages, 0
			je Done

			pushad
			call LogFileLoad
			popad

		Done:
			mov ecx, 0x4DD601C
			jmp PreRegisterObjectJumpBack
		}
	}

	bool __fastcall StickHijackedHook(void* controlScheme, void*, int stick)
	{
		bool hijacked = StickHijackedByOther(controlScheme, stick);

		Pad* pad = PadManager::GetPad();

		if (pad && pad->IsKeyboard())
		{
			return true;
		}

		return hijacked;
	}

	void __cdecl UpdateGhostVerticalSpeed()
	{
		GhostVerticalSpeed[0] = 0.0f;
		GhostVerticalSpeed[1] = 0.0f;

		if (Pad* pad = PadManager::GetPad())
		{
			if (pad->IsQPressed())
			{
				GhostVerticalSpeed[1] += 1.0f;
			}

			if (pad->IsEPressed())
			{
				GhostVerticalSpeed[1] -= 1.0f;
			}
		}
	}

	void __declspec(naked) GhostVerticalInput()
	{
		__asm
		{
			pushad
			call UpdateGhostVerticalSpeed
			popad
			movaps xmm0, xmmword ptr [GhostVerticalSpeed]
			movaps xmmword ptr [ebp - 0x20], xmm0
			jmp GhostVerticalInputJumpBack
		}
	}
}

namespace DebugTools::GameHooks
{
	void Install()
	{
		LastLoaded = SharedData::GetLastLoadedFile();

		if (Toggles.PrintDebugMessages)
		{
			*reinterpret_cast<int*>(DebugLoggingStateAddr) = 2;
		}

		if (!cp::Patch::Jump(DebugPrintAddr, DebugPrintSize, &DebugPrint, { 0x8B, 0x49, 0x08, 0x8B, 0x01 }))
		{
			cp::LogWarning("Game debug messages can't be printed");
		}

		if (!cp::Patch::Jump(StreamFileCountAddr, StreamFileCountSize, &StreamFileCountHook, { 0x8B, 0x4E, 0x3C, 0x8B, 0x46, 0x38 }) ||
			!cp::Patch::Jump(StreamFileReadAddr, StreamFileReadSize, &StreamFileReadHook, { 0xFF, 0x45, 0xF0, 0x83, 0xC0, 0x20 }))
		{
			cp::LogWarning("Data stream file counts not available");
		}

		if (!cp::Patch::Jump(ReadObjectNameAddr, ReadObjectNameSize, &ReadObjectNameHook, {
			0x8B, 0x4D, 0xFC, 0x8B, 0x06, 0x8B, 0x50, 0x40, 0x51, 0x8B, 0xCE, 0xFF, 0xD2 }))
		{
			cp::LogWarning("Loaded file names not available");
		}

		if (!cp::Patch::Jump(PreRegisterObjectAddr, PreRegisterObjectSize, &PreRegisterObjectHook, {
			0x89, 0x08, 0xB9, 0x1C, 0x60, 0xDD, 0x04, 0x89, 0x50, 0x04 }))
		{
			cp::LogWarning("Loaded file ids not available");
		}

		StickHijackedByOther = reinterpret_cast<decltype(StickHijackedByOther)>(cp::Patch::Call(GhostStickHijackedCallAddr, &StickHijackedHook));

		if (!StickHijackedByOther ||
			!cp::Patch::Jump(GhostVerticalInputAddr, GhostVerticalInputSize, &GhostVerticalInput, { 0x0F, 0x57, 0xC0, 0x0F, 0x29, 0x45, 0xE0 }))
		{
			cp::LogWarning("Ghost mode keyboard controls not installed");
		}

		if (!cp::Patch::Bytes(GhostExitKeyAddr,
			{ 0x75, 0x17, 0x6A, 0x7B, 0xFF, 0x15, 0x50, 0xA4, 0xE3, 0x01, 0xB9, 0x01, 0x80, 0x00, 0x00, 0x66, 0x23, 0xC1, 0x8B, 0xD1, 0x66, 0x3B, 0xC2, 0x75, 0x0B },
			{ 0x74, 0x22, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90 }))
		{
			cp::LogWarning("The game's F12 ghost mode exit key is still active");
		}
	}

	void RenderLoadingStatus()
	{
		if (!Toggles.DisplayFileLoadingStatus || !LoadingThread::IsLoading())
		{
			return;
		}

		ImGuiIO& io = ImGui::GetIO();

		ImGui::SetNextWindowPos(ImVec2(0.074218f * io.DisplaySize.x, 0.13888888f * io.DisplaySize.y));
		ImGui::SetNextWindowBgAlpha(0.0f);

		ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoMove |
			ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoFocusOnAppearing |
			ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoNav;

		if (ImGui::Begin("##DebugToolsLoadingStatus", nullptr, flags))
		{
			ImGui::TextUnformatted("Loading");
			ImGui::Text("Stream 0x%016llX", *reinterpret_cast<uint64_t*>(PrefetchGroupAddr));
			ImGui::Text("[%d/%d] 0x%016llX %s", StreamFilesRead, StreamFileCount, LastLoaded ? LastLoaded->ID : 0, LastLoaded ? LastLoaded->Name : "");
		}

		ImGui::End();
	}
}
