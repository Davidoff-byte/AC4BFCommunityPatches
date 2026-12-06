// Fog distance, clipping, height split and sun tint overrides. Ported from AC4Tweaker's Fog.cpp.

#include <CommunityPatches/Module.h>
#include <Windows.h>
#include <algorithm>

CP_MODULE("Fog", "1.0.0", CP_CATEGORY_GRAPHICS, "Fog distance, clipping, height split and sun tint overrides")

namespace
{
	constexpr uintptr_t FogConstantsAddr = 0x932BBC;
	constexpr size_t FogConstantsSize = 0x6;
	uintptr_t FogConstantsJumpBack = FogConstantsAddr + FogConstantsSize;

	struct
	{
		bool OverrideGlobalDistanceMultiplier = false;
		float GlobalDistanceMultiplier = 0.55f;
		bool OverrideClippingDistances = false;
		float BottomNear = 18.0f;
		float BottomFar = 2700.0f;
		bool OverrideSplit = false;
		float SplitHeight = 0.0f;
		float SplitFalloff = 200.0f;
		bool OverrideSunTintMultiplier = false;
		float SunTintMultiplier = 0.8f;
	} Settings;

	struct
	{
		float GlobalDistanceMultiplier;
		float Near;
		float Far;
		float SplitHeight;
		float SplitFalloff;
		float SunTintMultiplier;
	} volatile GameValues = {};

	bool Seen = false;

	void __stdcall ApplyFog(const uint8_t* source, uint8_t* constants)
	{
		auto in = [source](size_t offset) { return *reinterpret_cast<const float*>(source + offset); };
		auto out = [constants](size_t offset) -> float& { return *reinterpret_cast<float*>(constants + offset); };

		GameValues.GlobalDistanceMultiplier = in(0x60);
		GameValues.Near = in(0x58);
		GameValues.Far = in(0x5C);
		GameValues.SplitHeight = in(0x64);
		GameValues.SplitFalloff = in(0x68);
		GameValues.SunTintMultiplier = in(0x6C);
		Seen = true;

		if (Settings.OverrideGlobalDistanceMultiplier || Settings.OverrideClippingDistances)
		{
			float multiplier = Settings.OverrideGlobalDistanceMultiplier ? Settings.GlobalDistanceMultiplier : in(0x60);
			float nearDistance = (Settings.OverrideClippingDistances ? Settings.BottomNear : in(0x58)) * multiplier;
			float farDistance = (Settings.OverrideClippingDistances ? Settings.BottomFar : in(0x5C)) * multiplier;

			out(0x10) = (std::min)(nearDistance, farDistance);
			out(0x14) = (std::max)(nearDistance, farDistance);
		}

		if (Settings.OverrideSplit)
		{
			out(0x18) = Settings.SplitHeight;
			out(0x1C) = Settings.SplitFalloff;
		}

		if (Settings.OverrideSunTintMultiplier)
		{
			out(0x44) = Settings.SunTintMultiplier;
		}
	}

	void __declspec(naked) FogConstantsStub()
	{
		__asm
		{
			fld dword ptr [edi + 0x6C]
			fstp dword ptr [esi + 0x44]
			pushad
			sub esp, 0x80
			movups xmmword ptr [esp + 0x00], xmm0
			movups xmmword ptr [esp + 0x10], xmm1
			movups xmmword ptr [esp + 0x20], xmm2
			movups xmmword ptr [esp + 0x30], xmm3
			movups xmmword ptr [esp + 0x40], xmm4
			movups xmmword ptr [esp + 0x50], xmm5
			movups xmmword ptr [esp + 0x60], xmm6
			movups xmmword ptr [esp + 0x70], xmm7
			push esi
			push edi
			call ApplyFog
			movups xmm0, xmmword ptr [esp + 0x00]
			movups xmm1, xmmword ptr [esp + 0x10]
			movups xmm2, xmmword ptr [esp + 0x20]
			movups xmm3, xmmword ptr [esp + 0x30]
			movups xmm4, xmmword ptr [esp + 0x40]
			movups xmm5, xmmword ptr [esp + 0x50]
			movups xmm6, xmmword ptr [esp + 0x60]
			movups xmm7, xmmword ptr [esp + 0x70]
			add esp, 0x80
			popad
			jmp FogConstantsJumpBack
		}
	}

	bool OverrideCheckbox(const char* id, const char* key, bool* value)
	{
		bool changed = ImGui::Checkbox(id, value);

		if (changed)
		{
			cp::Config::SetBool("Fog", key, *value);
		}

		cp::Gui::Tooltip("Override the game's value.");
		ImGui::SameLine();

		return changed;
	}

	void FloatDrag(const char* label, const char* key, float* value, float speed, const char* format = "%.3f")
	{
		ImGui::SetNextItemWidth(150.0f);
		ImGui::DragFloat(label, value, speed, 0.0f, 0.0f, format);

		if (ImGui::IsItemDeactivatedAfterEdit())
		{
			cp::Config::SetFloat("Fog", key, *value);
		}
	}

	void __cdecl RenderPanel(void*)
	{
		ImGui::SeparatorText("Fog");

		OverrideCheckbox("##OverrideGlobalDistanceMultiplier", "OverrideGlobalDistanceMultiplier", &Settings.OverrideGlobalDistanceMultiplier);
		ImGui::BeginDisabled(!Settings.OverrideGlobalDistanceMultiplier);
		FloatDrag("Global distance multiplier", "GlobalDistanceMultiplier", &Settings.GlobalDistanceMultiplier, 0.01f);
		ImGui::EndDisabled();
		cp::Gui::HelpMarker("Scales both clipping distances, higher pushes the fog further away.");

		OverrideCheckbox("##OverrideClippingDistances", "OverrideClippingDistances", &Settings.OverrideClippingDistances);
		ImGui::BeginDisabled(!Settings.OverrideClippingDistances);
		FloatDrag("##BottomNear", "BottomNear", &Settings.BottomNear, 1.0f, "Near: %.1f");
		ImGui::SameLine();
		FloatDrag("Clipping distances", "BottomFar", &Settings.BottomFar, 1.0f, "Far: %.1f");
		ImGui::EndDisabled();

		OverrideCheckbox("##OverrideSplit", "OverrideSplit", &Settings.OverrideSplit);
		ImGui::BeginDisabled(!Settings.OverrideSplit);
		FloatDrag("##SplitHeight", "SplitHeight", &Settings.SplitHeight, 0.1f, "Height: %.1f");
		ImGui::SameLine();
		FloatDrag("Split", "SplitFalloff", &Settings.SplitFalloff, 0.1f, "Falloff: %.1f");
		ImGui::EndDisabled();
		cp::Gui::HelpMarker("Height of the split between the bottom and top fog and how far it fades.");

		OverrideCheckbox("##OverrideSunTintMultiplier", "OverrideSunTintMultiplier", &Settings.OverrideSunTintMultiplier);
		ImGui::BeginDisabled(!Settings.OverrideSunTintMultiplier);
		FloatDrag("Sun tint multiplier", "SunTintMultiplier", &Settings.SunTintMultiplier, 0.01f);
		ImGui::EndDisabled();

		ImGui::SeparatorText("Game values");

		if (!Seen)
		{
			ImGui::TextDisabled("No fog rendered yet.");

			return;
		}

		ImGui::Text("Global distance multiplier: %.3f", GameValues.GlobalDistanceMultiplier);
		ImGui::Text("Clipping distances: %.1f - %.1f", GameValues.Near, GameValues.Far);
		ImGui::Text("Split height: %.1f, falloff: %.1f", GameValues.SplitHeight, GameValues.SplitFalloff);
		ImGui::Text("Sun tint multiplier: %.3f", GameValues.SunTintMultiplier);
	}
}

bool ModuleLoad()
{
	Settings.OverrideGlobalDistanceMultiplier = cp::Config::GetBool("Fog", "OverrideGlobalDistanceMultiplier", false);
	Settings.GlobalDistanceMultiplier = cp::Config::GetFloat("Fog", "GlobalDistanceMultiplier", 0.55f);
	Settings.OverrideClippingDistances = cp::Config::GetBool("Fog", "OverrideClippingDistances", false);
	Settings.BottomNear = cp::Config::GetFloat("Fog", "BottomNear", 18.0f);
	Settings.BottomFar = cp::Config::GetFloat("Fog", "BottomFar", 2700.0f);
	Settings.OverrideSplit = cp::Config::GetBool("Fog", "OverrideSplit", false);
	Settings.SplitHeight = cp::Config::GetFloat("Fog", "SplitHeight", 0.0f);
	Settings.SplitFalloff = cp::Config::GetFloat("Fog", "SplitFalloff", 200.0f);
	Settings.OverrideSunTintMultiplier = cp::Config::GetBool("Fog", "OverrideSunTintMultiplier", false);
	Settings.SunTintMultiplier = cp::Config::GetFloat("Fog", "SunTintMultiplier", 0.8f);

	cp::Gui::AddPanel("Fog", RenderPanel);

	if (!cp::Patch::Jump(FogConstantsAddr, FogConstantsSize, &FogConstantsStub, { 0xD9, 0x47, 0x6C, 0xD9, 0x5E, 0x44 }))
	{
		cp::LogWarning("Fog overrides not installed");
	}

	return true;
}
