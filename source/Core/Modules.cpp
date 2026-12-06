#include "Modules.h"
#include "Core.h"
#include "CustomClasses.h"
#include "Gui.h"
#include "Log.h"
#include "Patch.h"
#include <Windows.h>
#include <algorithm>
#include <cstdlib>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

struct CP_Module
{
	std::string Name;
	HMODULE Handle = nullptr;
	const CP_ModuleInfo* Info = nullptr;
	IniFile Config;
};

namespace Modules
{
	namespace
	{
		// Modules stay loaded for the lifetime of the game
		std::vector<std::unique_ptr<CP_Module>> Loaded;
		std::vector<Entry> Entries;

		void __cdecl ApiLog(CP_Module* module, CP_LogLevel level, const char* format, ...)
		{
			va_list args;
			va_start(args, format);
			Log::WriteV(module->Name.c_str(), level, format, args);
			va_end(args);
		}

		bool __cdecl ApiGetBool(CP_Module* module, const char* section, const char* key, bool defaultValue)
		{
			return module->Config.GetBool(section, key, defaultValue);
		}

		int32_t __cdecl ApiGetInt(CP_Module* module, const char* section, const char* key, int32_t defaultValue)
		{
			return module->Config.GetInt(section, key, defaultValue);
		}

		float __cdecl ApiGetFloat(CP_Module* module, const char* section, const char* key, float defaultValue)
		{
			return module->Config.GetFloat(section, key, defaultValue);
		}

		size_t __cdecl ApiGetString(CP_Module* module, const char* section, const char* key, const char* defaultValue, char* output, size_t outputSize)
		{
			std::string value = module->Config.GetString(section, key, defaultValue);

			if (output && outputSize)
			{
				size_t length = std::min(value.size(), outputSize - 1);
				memcpy(output, value.data(), length);
				output[length] = '\0';
			}

			return value.size();
		}

		void __cdecl ApiSetBool(CP_Module* module, const char* section, const char* key, bool value)
		{
			module->Config.SetBool(section, key, value);
		}

		void __cdecl ApiSetInt(CP_Module* module, const char* section, const char* key, int32_t value)
		{
			module->Config.SetInt(section, key, value);
		}

		void __cdecl ApiSetFloat(CP_Module* module, const char* section, const char* key, float value)
		{
			module->Config.SetFloat(section, key, value);
		}

		void __cdecl ApiSetString(CP_Module* module, const char* section, const char* key, const char* value)
		{
			module->Config.SetString(section, key, value);
		}

		bool __cdecl ApiPatchBytes(CP_Module* module, uintptr_t address, const void* expected, const void* bytes, size_t size)
		{
			return Patch::Bytes(module->Name.c_str(), address, expected, bytes, size);
		}

		bool __cdecl ApiPatchCall(CP_Module* module, uintptr_t address, const void* target, uintptr_t* originalTarget)
		{
			return Patch::Call(module->Name.c_str(), address, target, originalTarget);
		}

		bool __cdecl ApiPatchJump(CP_Module* module, uintptr_t address, size_t size, const void* target, const void* expected)
		{
			return Patch::Jump(module->Name.c_str(), address, size, target, expected);
		}

		void __cdecl ApiAddPanel(CP_Module* module, const char* title, CP_RenderFunc render, void* userData)
		{
			Gui::AddPanel(module->Name.c_str(), module->Info->Category, title, render, userData);
		}

		void __cdecl ApiAddOverlay(CP_Module* module, CP_RenderFunc render, void* userData)
		{
			Gui::AddOverlay(module->Name.c_str(), render, userData);
		}

		bool __cdecl ApiIsGuiOpen()
		{
			return Gui::IsOpen();
		}

		void* __cdecl ApiGetD3D11Device()
		{
			return Gui::GetDevice();
		}

		size_t __cdecl ApiGetDirectory(char* output, size_t outputSize)
		{
			std::u8string directory = Core::GetDirectory().u8string();

			if (output && outputSize)
			{
				size_t length = std::min(directory.size(), outputSize - 1);
				memcpy(output, directory.data(), length);
				output[length] = '\0';
			}

			return directory.size();
		}

		void __cdecl ApiAddKeybind(CP_Module* module, const char* name, int32_t defaultKey, CP_KeybindFunc callback, void* userData)
		{
			Gui::AddKeybind(module->Name.c_str(), name, defaultKey, callback, userData);
		}

		void __cdecl ApiAddPresentCallback(CP_Module* module, CP_PresentFunc callback, void* userData)
		{
			Gui::AddPresentCallback(module->Name.c_str(), callback, userData);
		}

		bool __cdecl ApiAddClass(CP_Module* module, void* classDescriptor)
		{
			return CustomClasses::Add(module->Name.c_str(), classDescriptor);
		}

		struct SharedBlock
		{
			void* Data;
			size_t Size;
		};

		std::mutex SharedDataMutex;
		std::map<std::string, SharedBlock> SharedData;

		void* __cdecl ApiGetSharedData(CP_Module* module, const char* name, size_t size)
		{
			if (!name || !size)
			{
				return nullptr;
			}

			std::lock_guard lock(SharedDataMutex);

			auto found = SharedData.find(name);

			if (found != SharedData.end())
			{
				if (found->second.Size < size)
				{
					Log::Write(module->Name.c_str(), CP_LOG_ERROR, "Shared data %s is %u bytes, %u requested", name, (unsigned)found->second.Size, (unsigned)size);

					return nullptr;
				}

				return found->second.Data;
			}

			// Never freed, modules can keep the pointer
			void* data = calloc(1, size);

			if (data)
			{
				SharedData[name] = { data, size };
			}

			return data;
		}

		const CP_Api Api =
		{
			CP_API_VERSION,
			sizeof(CP_Api),
			ApiLog,
			ApiGetBool,
			ApiGetInt,
			ApiGetFloat,
			ApiGetString,
			ApiSetBool,
			ApiSetInt,
			ApiSetFloat,
			ApiSetString,
			ApiPatchBytes,
			ApiPatchCall,
			ApiPatchJump,
			ApiAddPanel,
			ApiAddOverlay,
			ApiIsGuiOpen,
			ApiGetD3D11Device,
			ApiGetDirectory,
			ApiAddKeybind,
			ApiAddPresentCallback,
			ApiAddClass,
			ApiGetSharedData,
		};

		void Load(const std::filesystem::path& path, const std::filesystem::path& configDirectory, Entry& entry)
		{
			std::string fileName = path.filename().string();
			HMODULE handle = LoadLibraryExW(path.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);

			if (!handle)
			{
				Log::Write("Core", CP_LOG_ERROR, "Failed to load %s (error %lu)", fileName.c_str(), GetLastError());

				return;
			}

			auto getModuleInfo = reinterpret_cast<CP_GetModuleInfoFunc>(GetProcAddress(handle, "CP_GetModuleInfo"));
			auto moduleLoad = reinterpret_cast<CP_ModuleLoadFunc>(GetProcAddress(handle, "CP_ModuleLoad"));
			const CP_ModuleInfo* info = getModuleInfo ? getModuleInfo() : nullptr;

			if (!info || !moduleLoad || !info->Name)
			{
				Log::Write("Core", CP_LOG_ERROR, "%s is not a Community Patches module, skipped", fileName.c_str());
				FreeLibrary(handle);

				return;
			}

			if (info->ApiVersion > CP_API_VERSION)
			{
				Log::Write("Core", CP_LOG_ERROR, "%s needs API version %u, this core only has %u. Update CommunityPatches.dll.", fileName.c_str(), info->ApiVersion, CP_API_VERSION);
				FreeLibrary(handle);

				return;
			}

			auto module = std::make_unique<CP_Module>();
			module->Name = info->Name;
			module->Handle = handle;
			module->Info = info;
			module->Config = IniFile(configDirectory / (module->Name + ".ini"));

			entry.Name = info->Name;
			entry.Version = info->Version ? info->Version : "";
			entry.Description = info->Description ? info->Description : "";

			if (!moduleLoad(module.get(), &Api))
			{
				Log::Write("Core", CP_LOG_WARNING, "%s %s did not load", info->Name, entry.Version.c_str());
				Gui::RemoveOwner(module->Name.c_str());
				FreeLibrary(handle);

				return;
			}

			Log::Write("Core", CP_LOG_INFO, "Loaded %s %s", info->Name, entry.Version.c_str());
			entry.Loaded = true;

			Loaded.push_back(std::move(module));
		}
	}

	void LoadAll(const std::filesystem::path& directory, const std::filesystem::path& configDirectory, const IniFile& coreConfig)
	{
		std::error_code error;
		std::vector<std::filesystem::path> paths;

		for (const auto& entry : std::filesystem::directory_iterator(directory, error))
		{
			if (entry.is_regular_file() && _wcsicmp(entry.path().extension().c_str(), L".dll") == 0)
			{
				paths.push_back(entry.path());
			}
		}

		if (error)
		{
			Log::Write("Core", CP_LOG_WARNING, "No modules folder at %s", directory.string().c_str());

			return;
		}

		// Load order is alphabetical until modules can declare dependencies
		std::sort(paths.begin(), paths.end());

		for (const auto& path : paths)
		{
			Entry& entry = Entries.emplace_back();
			entry.Key = path.stem().string();
			entry.Name = entry.Key;
			entry.Enabled = coreConfig.GetBool("Modules", entry.Key.c_str(), true);

			if (!entry.Enabled)
			{
				Log::Write("Core", CP_LOG_INFO, "%s is disabled in CommunityPatches.ini", entry.Key.c_str());

				continue;
			}

			Load(path, configDirectory, entry);
		}
	}

	const std::vector<Entry>& GetEntries()
	{
		return Entries;
	}
}
