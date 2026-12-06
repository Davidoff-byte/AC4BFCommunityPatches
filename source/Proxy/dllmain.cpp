// dinput8.dll proxy. Forwards DirectInput to the system dinput8.dll and loads CommunityPatches\CommunityPatches.dll.

#include <Windows.h>
#include <string>

namespace
{
	HMODULE ProxyModule = nullptr;
	HMODULE SystemDInput8 = nullptr;

	void** HookedImportSlot = nullptr;
	void* OriginalImport = nullptr;
	volatile LONG CoreLoaded = 0;

	std::wstring GetModuleDirectory(HMODULE module)
	{
		wchar_t path[MAX_PATH];
		DWORD length = GetModuleFileNameW(module, path, MAX_PATH);
		std::wstring directory(path, length);

		return directory.substr(0, directory.find_last_of(L"\\/") + 1);
	}

	FARPROC GetSystemExport(const char* name)
	{
		if (!SystemDInput8)
		{
			wchar_t path[MAX_PATH];
			GetSystemDirectoryW(path, MAX_PATH);
			wcscat_s(path, L"\\dinput8.dll");

			SystemDInput8 = LoadLibraryW(path);
		}

		return SystemDInput8 ? GetProcAddress(SystemDInput8, name) : nullptr;
	}

	void LoadCore()
	{
		if (InterlockedExchange(&CoreLoaded, 1))
		{
			return;
		}

		std::wstring path = GetModuleDirectory(ProxyModule) + L"CommunityPatches\\CommunityPatches.dll";
		HMODULE core = LoadLibraryExW(path.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);

		if (!core)
		{
			std::wstring message = L"Failed to load " + path + L" (error " + std::to_wstring(GetLastError()) + L").\nThe game will start without Community Patches.";
			MessageBoxW(nullptr, message.c_str(), L"Community Patches", MB_ICONWARNING);

			return;
		}

		auto initialize = reinterpret_cast<void(__cdecl*)()>(GetProcAddress(core, "CP_Initialize"));

		if (!initialize)
		{
			MessageBoxW(nullptr, L"CommunityPatches.dll has no CP_Initialize export.\nThe game will start without Community Patches.", L"Community Patches", MB_ICONWARNING);

			return;
		}

		initialize();
	}

	void WriteImportSlot(void** slot, void* value)
	{
		DWORD oldProtect;
		VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &oldProtect);
		*slot = value;
		VirtualProtect(slot, sizeof(void*), oldProtect, &oldProtect);
	}

	void** FindImportSlot(HMODULE module, const char* dllName, const char* functionName)
	{
		auto base = reinterpret_cast<BYTE*>(module);
		auto dos = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
		auto nt = reinterpret_cast<IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
		IMAGE_DATA_DIRECTORY& directory = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];

		if (!directory.VirtualAddress)
		{
			return nullptr;
		}

		for (auto descriptor = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(base + directory.VirtualAddress); descriptor->Name; descriptor++)
		{
			if (_stricmp(reinterpret_cast<char*>(base + descriptor->Name), dllName) != 0 || !descriptor->OriginalFirstThunk)
			{
				continue;
			}

			auto names = reinterpret_cast<IMAGE_THUNK_DATA*>(base + descriptor->OriginalFirstThunk);
			auto addresses = reinterpret_cast<IMAGE_THUNK_DATA*>(base + descriptor->FirstThunk);

			for (; names->u1.AddressOfData; names++, addresses++)
			{
				if (IMAGE_SNAP_BY_ORDINAL(names->u1.Ordinal))
				{
					continue;
				}

				auto import = reinterpret_cast<IMAGE_IMPORT_BY_NAME*>(base + names->u1.AddressOfData);

				if (strcmp(import->Name, functionName) == 0)
				{
					return reinterpret_cast<void**>(&addresses->u1.Function);
				}
			}
		}

		return nullptr;
	}

	void WINAPI GetSystemTimeAsFileTimeHook(LPFILETIME systemTime)
	{
		WriteImportSlot(HookedImportSlot, OriginalImport);

		LoadCore();

		reinterpret_cast<decltype(&GetSystemTimeAsFileTime)>(OriginalImport)(systemTime);
	}

	void WINAPI GetStartupInfoWHook(LPSTARTUPINFOW startupInfo)
	{
		WriteImportSlot(HookedImportSlot, OriginalImport);

		LoadCore();

		reinterpret_cast<decltype(&GetStartupInfoW)>(OriginalImport)(startupInfo);
	}

	bool HookImport(const char* functionName, void* hook)
	{
		void** slot = FindImportSlot(GetModuleHandleW(nullptr), "kernel32.dll", functionName);

		if (!slot)
		{
			return false;
		}

		HookedImportSlot = slot;
		OriginalImport = *slot;
		WriteImportSlot(slot, hook);

		return true;
	}
}

extern "C"
{
	HRESULT WINAPI Proxy_DirectInput8Create(HINSTANCE instance, DWORD version, const IID& riid, void** output, void* outer)
	{
		auto function = reinterpret_cast<decltype(&Proxy_DirectInput8Create)>(GetSystemExport("DirectInput8Create"));

		return function ? function(instance, version, riid, output, outer) : E_FAIL;
	}

	HRESULT WINAPI Proxy_DllCanUnloadNow()
	{
		auto function = reinterpret_cast<decltype(&Proxy_DllCanUnloadNow)>(GetSystemExport("DllCanUnloadNow"));

		return function ? function() : S_FALSE;
	}

	HRESULT WINAPI Proxy_DllGetClassObject(const CLSID& clsid, const IID& riid, void** output)
	{
		auto function = reinterpret_cast<decltype(&Proxy_DllGetClassObject)>(GetSystemExport("DllGetClassObject"));

		return function ? function(clsid, riid, output) : E_FAIL;
	}

	HRESULT WINAPI Proxy_DllRegisterServer()
	{
		auto function = reinterpret_cast<decltype(&Proxy_DllRegisterServer)>(GetSystemExport("DllRegisterServer"));

		return function ? function() : E_FAIL;
	}

	HRESULT WINAPI Proxy_DllUnregisterServer()
	{
		auto function = reinterpret_cast<decltype(&Proxy_DllUnregisterServer)>(GetSystemExport("DllUnregisterServer"));

		return function ? function() : E_FAIL;
	}
}

BOOL WINAPI DllMain(HMODULE module, DWORD reason, void*)
{
	if (reason == DLL_PROCESS_ATTACH)
	{
		ProxyModule = module;
		DisableThreadLibraryCalls(module);

		if (!HookImport("GetSystemTimeAsFileTime", GetSystemTimeAsFileTimeHook) && !HookImport("GetStartupInfoW", GetStartupInfoWHook))
		{
			OutputDebugStringW(L"CommunityPatches: no import to start from, the core will not be loaded\n");
		}
	}

	return TRUE;
}
