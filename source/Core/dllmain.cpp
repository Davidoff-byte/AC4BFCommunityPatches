#include "Core.h"
#include "CustomClasses.h"
#include "Gui.h"
#include "Log.h"
#include "Modules.h"
#include <Windows.h>

namespace
{
	// AC4BFSP.exe built 2023-07-07 (current Ubisoft Connect build), the build every address in the modules is for
	constexpr DWORD SupportedExeTimestamp = 0x64A813D4;

	HMODULE CoreModule = nullptr;
	std::filesystem::path Directory;
	IniFile Config;

	std::filesystem::path GetModulePath(HMODULE module)
	{
		wchar_t path[MAX_PATH];
		GetModuleFileNameW(module, path, MAX_PATH);

		return path;
	}

	DWORD GetExeTimestamp()
	{
		auto base = reinterpret_cast<BYTE*>(GetModuleHandleW(nullptr));
		auto dos = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
		auto nt = reinterpret_cast<IMAGE_NT_HEADERS*>(base + dos->e_lfanew);

		return nt->FileHeader.TimeDateStamp;
	}
}

namespace Core
{
	const std::filesystem::path& GetDirectory()
	{
		return Directory;
	}

	const IniFile& GetConfig()
	{
		return Config;
	}
}

// Called by the dinput8.dll proxy from the game's CRT entry point, before its static constructors and WinMain
extern "C" __declspec(dllexport) void __cdecl CP_Initialize()
{
	static bool initialized = false;

	if (initialized)
	{
		return;
	}

	initialized = true;

	Directory = GetModulePath(CoreModule).parent_path();
	std::filesystem::path configDirectory = Directory / L"config";

	std::error_code error;
	std::filesystem::create_directories(configDirectory, error);

	Log::Open(Directory / L"CommunityPatches.log");
	Log::Write("Core", CP_LOG_INFO, "Community Patches, API version %u", CP_API_VERSION);

	DWORD timestamp = GetExeTimestamp();

	if (timestamp != SupportedExeTimestamp)
	{
		Log::Write("Core", CP_LOG_ERROR, "Unsupported game exe (timestamp %08X, expected %08X), no modules loaded", timestamp, SupportedExeTimestamp);

		return;
	}

	Config = IniFile(Directory / L"CommunityPatches.ini");

	Gui::Install();
	CustomClasses::Install();
	Modules::LoadAll(Directory / L"modules", configDirectory, Config);
}

BOOL WINAPI DllMain(HMODULE module, DWORD reason, void*)
{
	if (reason == DLL_PROCESS_ATTACH)
	{
		CoreModule = module;
		DisableThreadLibraryCalls(module);
	}

	return TRUE;
}
