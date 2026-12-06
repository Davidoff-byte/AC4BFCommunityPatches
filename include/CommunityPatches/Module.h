#pragma once

// C++ helpers for writing a module. A module includes this once per file and uses CP_MODULE in exactly one file:
//
//     CP_MODULE("WindowMode", "1.0.0", CP_CATEGORY_FIXES, "Windowed and borderless window modes")
//
//     bool ModuleLoad()
//     {
//         cp::Log("Loaded");
//         return true;
//     }

#include "API.h"

#include <imgui.h>
#include <cstdint>
#include <filesystem>
#include <initializer_list>
#include <string>

namespace cp
{
	inline const CP_Api* Api = nullptr;
	inline CP_Module* Self = nullptr;

	template <typename... Args>
	void Log(const char* format, Args... args)
	{
		Api->Log(Self, CP_LOG_INFO, format, args...);
	}

	template <typename... Args>
	void LogWarning(const char* format, Args... args)
	{
		Api->Log(Self, CP_LOG_WARNING, format, args...);
	}

	template <typename... Args>
	void LogError(const char* format, Args... args)
	{
		Api->Log(Self, CP_LOG_ERROR, format, args...);
	}

	namespace Config
	{
		inline bool GetBool(const char* section, const char* key, bool defaultValue)
		{
			return Api->GetBool(Self, section, key, defaultValue);
		}

		inline int32_t GetInt(const char* section, const char* key, int32_t defaultValue)
		{
			return Api->GetInt(Self, section, key, defaultValue);
		}

		inline float GetFloat(const char* section, const char* key, float defaultValue)
		{
			return Api->GetFloat(Self, section, key, defaultValue);
		}

		inline std::string GetString(const char* section, const char* key, const char* defaultValue)
		{
			char buffer[1024];
			Api->GetString(Self, section, key, defaultValue, buffer, sizeof(buffer));

			return buffer;
		}

		inline void SetBool(const char* section, const char* key, bool value)
		{
			Api->SetBool(Self, section, key, value);
		}

		inline void SetInt(const char* section, const char* key, int32_t value)
		{
			Api->SetInt(Self, section, key, value);
		}

		inline void SetFloat(const char* section, const char* key, float value)
		{
			Api->SetFloat(Self, section, key, value);
		}

		inline void SetString(const char* section, const char* key, const char* value)
		{
			Api->SetString(Self, section, key, value);
		}
	}

	namespace Patch
	{
		inline bool Bytes(uintptr_t address, std::initializer_list<uint8_t> expected, std::initializer_list<uint8_t> bytes)
		{
			if (expected.size() != 0 && expected.size() != bytes.size())
			{
				LogError("Patch at %08X: expected %u bytes but patching %u", address, (unsigned)expected.size(), (unsigned)bytes.size());

				return false;
			}

			return Api->PatchBytes(Self, address, expected.size() ? expected.begin() : nullptr, bytes.begin(), bytes.size());
		}

		// Returns the original call target as T, nullptr if the patch was refused
		template <typename T>
		T Call(uintptr_t address, T target)
		{
			uintptr_t original = 0;

			if (!Api->PatchCall(Self, address, reinterpret_cast<const void*>(target), &original))
			{
				return nullptr;
			}

			return reinterpret_cast<T>(original);
		}

		inline bool Jump(uintptr_t address, size_t size, const void* target, std::initializer_list<uint8_t> expected = {})
		{
			if (expected.size() != 0 && expected.size() != size)
			{
				LogError("Jump at %08X: expected %u bytes but patching %u", address, (unsigned)expected.size(), (unsigned)size);

				return false;
			}

			return Api->PatchJump(Self, address, size, target, expected.size() ? expected.begin() : nullptr);
		}
	}

	// Path of the CommunityPatches folder, see CP_Api::GetDirectory
	inline std::filesystem::path GetDirectory()
	{
		char buffer[1024];
		Api->GetDirectory(buffer, sizeof(buffer));

		return std::filesystem::path(reinterpret_cast<const char8_t*>(buffer));
	}

	// The game's ID3D11Device, nullptr until the first frame is presented
	inline void* GetD3D11Device()
	{
		return Api->GetD3D11Device();
	}

	// See CP_Api::AddClass, the SDK's CustomClasses::AddClass wraps it with the ClassDescriptor type
	inline bool AddClass(void* classDescriptor)
	{
		return Api->AddClass(Self, classDescriptor);
	}

	// See CP_Api::GetSharedData. T must be trivially constructible, the block starts out zeroed.
	template <typename T>
	T* GetSharedData(const char* name)
	{
		return static_cast<T*>(Api->GetSharedData(Self, name, sizeof(T)));
	}

	namespace Gui
	{
		inline void AddPanel(const char* title, CP_RenderFunc render, void* userData = nullptr)
		{
			Api->AddPanel(Self, title, render, userData);
		}

		inline void AddOverlay(CP_RenderFunc render, void* userData = nullptr)
		{
			Api->AddOverlay(Self, render, userData);
		}

		inline bool IsOpen()
		{
			return Api->IsGuiOpen();
		}

		// See CP_Api::AddKeybind
		inline void AddKeybind(const char* name, int32_t defaultKey, CP_KeybindFunc callback, void* userData = nullptr)
		{
			Api->AddKeybind(Self, name, defaultKey, callback, userData);
		}

		// See CP_Api::AddPresentCallback
		inline void AddPresentCallback(CP_PresentFunc callback, void* userData = nullptr)
		{
			Api->AddPresentCallback(Self, callback, userData);
		}

		// Tooltip on the last item
		inline void Tooltip(const char* text)
		{
			if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort))
			{
				ImGui::BeginTooltip();
				ImGui::PushTextWrapPos(ImGui::GetFontSize() * 35.0f);
				ImGui::TextUnformatted(text);
				ImGui::PopTextWrapPos();
				ImGui::EndTooltip();
			}
		}

		// "(?)" on the same line as the last item, with a tooltip
		inline void HelpMarker(const char* text)
		{
			ImGui::SameLine();
			ImGui::TextDisabled("(?)");
			Tooltip(text);
		}
	}
}

// Implemented by the module
bool ModuleLoad();

// category is the GUI sidebar group the module's panels are listed under, a CP_CATEGORY_ value or any other name
#define CP_MODULE(name, version, category, description) \
	extern "C" __declspec(dllexport) const CP_ModuleInfo* __cdecl CP_GetModuleInfo() \
	{ \
		static const CP_ModuleInfo info = { CP_API_VERSION, name, version, description, category }; \
		return &info; \
	} \
	extern "C" __declspec(dllexport) bool __cdecl CP_ModuleLoad(CP_Module* module, const CP_Api* api) \
	{ \
		cp::Api = api; \
		cp::Self = module; \
		return ModuleLoad(); \
	}
