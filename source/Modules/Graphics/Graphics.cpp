// Render toggles, draw distance and LOD overrides, shadow resolution, depth of field and a HUD toggle. Ported from AC4Tweaker's Graphics.cpp.

#include <CommunityPatches/Module.h>
#include <Windows.h>

CP_MODULE("Graphics", "1.0.0", CP_CATEGORY_GRAPHICS, "Render toggles, draw distance, LOD and shadow resolution overrides")

namespace
{
	constexpr uintptr_t SettingsAddr = 0x8A2713;
	constexpr size_t SettingsSize = 0x8;
	uintptr_t SettingsJumpBack = SettingsAddr + SettingsSize;

	constexpr uintptr_t ShadowResolutionAddr = 0x89CDA2;
	constexpr size_t ShadowResolutionSize = 0x6;
	uintptr_t ShadowResolutionJumpBack = ShadowResolutionAddr + ShadowResolutionSize;

	constexpr uintptr_t ShadowBlurAddr = 0x8CF622;
	constexpr size_t ShadowBlurSize = 0x5;
	uintptr_t ShadowBlurJumpBack = ShadowBlurAddr + ShadowBlurSize;

	constexpr uintptr_t CharacterLODAddr = 0x718ED1;
	constexpr size_t CharacterLODSize = 0x8;
	uintptr_t CharacterLODJumpBack = CharacterLODAddr + CharacterLODSize;

	constexpr uintptr_t DepthOfFieldAddr = 0x90CBB0;
	constexpr size_t DepthOfFieldSize = 0x6;
	uintptr_t DepthOfFieldContinue = 0x90CBB6;
	uintptr_t DepthOfFieldSkip = 0x90CBF3;

	struct Toggle
	{
		const char* Key;
		const char* Label;
		uint32_t Offset;
		bool Default;
		bool Value;
	};

	Toggle Toggles[] =
	{
		{ "Fakes", "Fakes", 0x1C6, true },
		{ "Particles", "Particles", 0x1E9, true },
		{ "CloudShadows", "Cloud shadows", 0x6B, true },
		{ "AmbientOcclusion", "Ambient occlusion", 0x97, false },
		{ "Clutter", "Clutter", 0x91, true },
		{ "Decals", "Decals", 0x92, true },
		{ "NoPostFX", "No post FX", 0x70, false },
		{ "NoTransparency", "No transparency", 0x71, false },
		{ "NoSkybox", "No skybox", 0x72, false },
		{ "NoFog", "No fog", 0x74, false },
		{ "NoAmbientSunBounce", "No ambient sun bounce", 0x82, false },
		{ "NoEarthCurvature", "No earth curvature", 0x94, false },
		{ "NoShadows", "No shadows", 0x69, false },
		{ "CastShadowsUsingBackface", "Cast shadows using backface", 0x6A, false },
		{ "NoWorldLightmap", "No world lightmap", 0x7B, false },
		{ "NoWorldAO", "No world AO", 0x7C, false },
		{ "NoSSAO", "No SSAO", 0x7E, false },
		{ "NoLayers", "No layers", 0x75, false },
		{ "NoScreenSpaceReflections", "No screen space reflections", 0xC5, false },
	};

	constexpr uint32_t NoHUDOffset = 0x73;

	struct Value
	{
		const char* Key;
		const char* Label;
		uint32_t Offset;
		float Default;
		float Min;
		float Max;
		float Value;
	};

	Value Values[] =
	{
		{ "ReflectionCullDistanceScale", "Reflection cull distance scale", 0x84, 0.25f, 0.0f, 4.0f },
		{ "ReflectionMinSize", "Reflection min size", 0x88, 0.1f, 0.0f, 1.0f },
		{ "ReflectionMaxDistance", "Reflection max distance", 0x8C, 300.0f, 0.0f, 2000.0f },
	};

	struct Override
	{
		const char* Key;
		const char* Label;
		const char* Help;
		uint32_t Offset;
		uintptr_t WriteAddr;
		float Default;
		float Min;
		float Max;
		bool Enabled;
		float Value;
	};

	enum OverrideIndex
	{
		LODScale,
		CharacterCullDistance,
		DynamicPropsDistance,
		DynamicPropShadowsDistance,
		StaticPropsDistance,
		StaticPropShadowsDistance,
		OverrideCount
	};

	Override Overrides[OverrideCount] =
	{
		{ "LODScale", "LOD scale", "Lower is more detail, 0 is the highest.", 0x1A4, 0x82BB60, 0.5f, 0.0f, 10.0f },
		{ "CharacterCullDistance", "Character cull distance", "Higher draws characters further away.", 0x184, 0, 100.0f, 0.0f, 1000.0f },
		{ "DynamicPropsDistance", "Dynamic props distance", nullptr, 0x170, 0x82BAEC, 75.0f, 0.0f, 1000.0f },
		{ "DynamicPropShadowsDistance", "Dynamic prop shadows distance", nullptr, 0x174, 0x82BB18, 30.0f, 0.0f, 1000.0f },
		{ "StaticPropsDistance", "Static props distance", nullptr, 0x178, 0x82BB02, 110.0f, 0.0f, 1000.0f },
		{ "StaticPropShadowsDistance", "Static prop shadows distance", nullptr, 0x17C, 0x82BB2E, 60.0f, 0.0f, 1000.0f },
	};

	uintptr_t WriteJumpBacks[OverrideCount] = {};

	struct
	{
		bool OverrideShadowResolution = false;
		float ShadowResolutionMultiplier = 2.0f;
		bool OverrideCharacterLOD = true;
		float CharacterLOD = 1.0f;
		bool NoDepthOfField = false;
	} Settings;

	bool ShadowResolutionActive = false;
	bool CharacterLODActive = false;
	bool DepthOfFieldOff = false;
	bool WriteSkipped[OverrideCount] = {};

	uint8_t* volatile RendererSettings = nullptr;
	volatile LONG PendingNoHUD = -1;
	bool NoHUD = false;

	void UpdateFlags()
	{
		ShadowResolutionActive = Settings.OverrideShadowResolution;
		CharacterLODActive = Settings.OverrideCharacterLOD;
		DepthOfFieldOff = Settings.NoDepthOfField;

		for (int i = 0; i < OverrideCount; i++)
		{
			WriteSkipped[i] = Overrides[i].Enabled;
		}
	}

	void __stdcall ApplySettings(uint8_t* settings)
	{
		RendererSettings = settings;

		if (!settings)
		{
			return;
		}

		for (const Toggle& toggle : Toggles)
		{
			settings[toggle.Offset] = toggle.Value;
		}

		for (const Value& value : Values)
		{
			*reinterpret_cast<float*>(settings + value.Offset) = value.Value;
		}

		for (const Override& entry : Overrides)
		{
			if (entry.Enabled)
			{
				*reinterpret_cast<float*>(settings + entry.Offset) = entry.Value;
			}
		}

		LONG noHUD = InterlockedExchange(&PendingNoHUD, -1);

		if (noHUD != -1)
		{
			settings[NoHUDOffset] = (uint8_t)noHUD;
		}
	}

	void __declspec(naked) SettingsStub()
	{
		__asm
		{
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
			push eax
			call ApplySettings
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
			movss xmm1, dword ptr [eax + 0x188]
			jmp SettingsJumpBack
		}
	}

	void __declspec(naked) ShadowResolutionStub()
	{
		__asm
		{
			cmp ShadowResolutionActive, 0
			je Original
			fmul dword ptr [Settings.ShadowResolutionMultiplier]
			jmp Done

		Original:
			fmul dword ptr [eax + 0x48]

		Done:
			fnstcw word ptr [ebp - 0x2]
			jmp ShadowResolutionJumpBack
		}
	}

	void __declspec(naked) ShadowBlurStub()
	{
		__asm
		{
			cmp ShadowResolutionActive, 0
			je Original
			movss xmm1, Settings.ShadowResolutionMultiplier
			jmp ShadowBlurJumpBack

		Original:
			movss xmm1, dword ptr [eax + 0x48]
			jmp ShadowBlurJumpBack
		}
	}

	void __declspec(naked) CharacterLODStub()
	{
		__asm
		{
			cmp CharacterLODActive, 0
			je Original
			movss xmm0, Settings.CharacterLOD
			jmp CharacterLODJumpBack

		Original:
			movss xmm0, dword ptr [esi + 0x728]
			jmp CharacterLODJumpBack
		}
	}

	void __declspec(naked) DepthOfFieldStub()
	{
		__asm
		{
			cmp DepthOfFieldOff, 0
			jne Skip
			cmp byte ptr [ecx + 0x4], 0
			je Skip
			jmp DepthOfFieldContinue

		Skip:
			jmp DepthOfFieldSkip
		}
	}

	void __declspec(naked) OptionWriteStub0()
	{
		__asm
		{
			cmp WriteSkipped[LODScale], 0
			jne Skip
			fstp dword ptr [esi + 0x164]
			jmp dword ptr [WriteJumpBacks + LODScale * 4]

		Skip:
			fstp st(0)
			jmp dword ptr [WriteJumpBacks + LODScale * 4]
		}
	}

	void __declspec(naked) OptionWriteStub2()
	{
		__asm
		{
			cmp WriteSkipped[DynamicPropsDistance], 0
			jne Skip
			fstp dword ptr [esi + 0x130]
			jmp dword ptr [WriteJumpBacks + DynamicPropsDistance * 4]

		Skip:
			fstp st(0)
			jmp dword ptr [WriteJumpBacks + DynamicPropsDistance * 4]
		}
	}

	void __declspec(naked) OptionWriteStub3()
	{
		__asm
		{
			cmp WriteSkipped[DynamicPropShadowsDistance], 0
			jne Skip
			fstp dword ptr [esi + 0x134]
			jmp dword ptr [WriteJumpBacks + DynamicPropShadowsDistance * 4]

		Skip:
			fstp st(0)
			jmp dword ptr [WriteJumpBacks + DynamicPropShadowsDistance * 4]
		}
	}

	void __declspec(naked) OptionWriteStub4()
	{
		__asm
		{
			cmp WriteSkipped[StaticPropsDistance], 0
			jne Skip
			fstp dword ptr [esi + 0x138]
			jmp dword ptr [WriteJumpBacks + StaticPropsDistance * 4]

		Skip:
			fstp st(0)
			jmp dword ptr [WriteJumpBacks + StaticPropsDistance * 4]
		}
	}

	void __declspec(naked) OptionWriteStub5()
	{
		__asm
		{
			cmp WriteSkipped[StaticPropShadowsDistance], 0
			jne Skip
			fstp dword ptr [esi + 0x13C]
			jmp dword ptr [WriteJumpBacks + StaticPropShadowsDistance * 4]

		Skip:
			fstp st(0)
			jmp dword ptr [WriteJumpBacks + StaticPropShadowsDistance * 4]
		}
	}

	void* const OptionWriteStubs[OverrideCount] =
	{
		&OptionWriteStub0, nullptr, &OptionWriteStub2, &OptionWriteStub3, &OptionWriteStub4, &OptionWriteStub5
	};

	void SetNoHUD(bool value)
	{
		NoHUD = value;
		InterlockedExchange(&PendingNoHUD, value ? 1 : 0);
	}

	void __cdecl ToggleHUDKey(void*)
	{
		SetNoHUD(!NoHUD);
	}

	void __cdecl RenderPanel(void*)
	{
		if (!RendererSettings)
		{
			ImGui::TextDisabled("Applied once the game renders a world.");
		}

		ImGui::SeparatorText("Render toggles");

		if (ImGui::BeginTable("##Toggles", 2))
		{
			for (Toggle& toggle : Toggles)
			{
				ImGui::TableNextColumn();

				if (ImGui::Checkbox(toggle.Label, &toggle.Value))
				{
					cp::Config::SetBool("Graphics", toggle.Key, toggle.Value);
				}
			}

			ImGui::TableNextColumn();

			if (ImGui::Checkbox("No HUD", &NoHUD))
			{
				SetNoHUD(NoHUD);
			}

			cp::Gui::Tooltip("Not saved, also toggled with the ToggleHUD key.");

			ImGui::TableNextColumn();

			if (ImGui::Checkbox("No depth of field", &Settings.NoDepthOfField))
			{
				cp::Config::SetBool("Graphics", "NoDepthOfField", Settings.NoDepthOfField);
				UpdateFlags();
			}

			ImGui::EndTable();
		}

		ImGui::SeparatorText("Reflections");

		for (Value& value : Values)
		{
			ImGui::SetNextItemWidth(300.0f);
			ImGui::SliderFloat(value.Label, &value.Value, value.Min, value.Max);

			if (ImGui::IsItemDeactivatedAfterEdit())
			{
				cp::Config::SetFloat("Graphics", value.Key, value.Value);
			}
		}

		ImGui::SeparatorText("Draw distance and LOD");

		for (Override& entry : Overrides)
		{
			ImGui::PushID(entry.Key);

			if (ImGui::Checkbox("##Override", &entry.Enabled))
			{
				cp::Config::SetBool("Graphics", (std::string("Override") + entry.Key).c_str(), entry.Enabled);
				UpdateFlags();
			}

			cp::Gui::Tooltip("Override the game's value.");
			ImGui::SameLine();
			ImGui::BeginDisabled(!entry.Enabled);
			ImGui::SetNextItemWidth(300.0f);
			ImGui::SliderFloat(entry.Label, &entry.Value, entry.Min, entry.Max);

			if (ImGui::IsItemDeactivatedAfterEdit())
			{
				cp::Config::SetFloat("Graphics", entry.Key, entry.Value);
			}

			ImGui::EndDisabled();

			if (entry.Help)
			{
				cp::Gui::HelpMarker(entry.Help);
			}

			ImGui::PopID();
		}

		ImGui::TextDisabled("Turning an override off keeps its value until the graphics options are applied again.");

		if (ImGui::Checkbox("##OverrideCharacterLOD", &Settings.OverrideCharacterLOD))
		{
			cp::Config::SetBool("Graphics", "OverrideCharacterLOD", Settings.OverrideCharacterLOD);
			UpdateFlags();
		}

		cp::Gui::Tooltip("Override the game's value.");
		ImGui::SameLine();
		ImGui::BeginDisabled(!Settings.OverrideCharacterLOD);
		ImGui::SetNextItemWidth(300.0f);
		ImGui::SliderFloat("Character LOD", &Settings.CharacterLOD, 0.0f, 10.0f);

		if (ImGui::IsItemDeactivatedAfterEdit())
		{
			cp::Config::SetFloat("Graphics", "CharacterLOD", Settings.CharacterLOD);
		}

		ImGui::EndDisabled();
		cp::Gui::HelpMarker("Lower is more detail, 0 is the highest.");

		ImGui::SeparatorText("Shadows");

		if (ImGui::Checkbox("##OverrideShadowResolution", &Settings.OverrideShadowResolution))
		{
			cp::Config::SetBool("Graphics", "OverrideShadowResolution", Settings.OverrideShadowResolution);
			UpdateFlags();
		}

		cp::Gui::Tooltip("Override the game's value.");
		ImGui::SameLine();
		ImGui::BeginDisabled(!Settings.OverrideShadowResolution);
		ImGui::SetNextItemWidth(300.0f);
		ImGui::SliderFloat("Shadow resolution multiplier", &Settings.ShadowResolutionMultiplier, 0.25f, 4.0f);

		if (ImGui::IsItemDeactivatedAfterEdit())
		{
			cp::Config::SetFloat("Graphics", "ShadowResolutionMultiplier", Settings.ShadowResolutionMultiplier);
		}

		ImGui::EndDisabled();
		cp::Gui::HelpMarker("Multiplies the shadow map resolution of the shadow quality setting. Above 4 (4096) the game crashes.\nApplied when the graphics options are applied.");
	}

	bool InstallJump(uintptr_t address, size_t size, const void* target, std::initializer_list<uint8_t> expected, const char* name)
	{
		if (cp::Patch::Jump(address, size, target, expected))
		{
			return true;
		}

		cp::LogWarning("%s not installed", name);

		return false;
	}
}

bool ModuleLoad()
{
	for (Toggle& toggle : Toggles)
	{
		toggle.Value = cp::Config::GetBool("Graphics", toggle.Key, toggle.Default);
	}

	for (Value& value : Values)
	{
		value.Value = cp::Config::GetFloat("Graphics", value.Key, value.Default);
	}

	for (Override& entry : Overrides)
	{
		entry.Enabled = cp::Config::GetBool("Graphics", (std::string("Override") + entry.Key).c_str(), false);
		entry.Value = cp::Config::GetFloat("Graphics", entry.Key, entry.Default);
	}

	Settings.OverrideShadowResolution = cp::Config::GetBool("Graphics", "OverrideShadowResolution", false);
	Settings.ShadowResolutionMultiplier = cp::Config::GetFloat("Graphics", "ShadowResolutionMultiplier", 2.0f);

	if (Settings.ShadowResolutionMultiplier > 4.0f)
	{
		Settings.ShadowResolutionMultiplier = 4.0f;
	}

	Settings.OverrideCharacterLOD = cp::Config::GetBool("Graphics", "OverrideCharacterLOD", true);
	Settings.CharacterLOD = cp::Config::GetFloat("Graphics", "CharacterLOD", 1.0f);
	Settings.NoDepthOfField = cp::Config::GetBool("Graphics", "NoDepthOfField", false);

	UpdateFlags();

	cp::Gui::AddPanel("Graphics", RenderPanel);
	cp::Gui::AddKeybind("ToggleHUD", VK_F4, ToggleHUDKey);

	InstallJump(SettingsAddr, SettingsSize, &SettingsStub, { 0xF3, 0x0F, 0x10, 0x88, 0x88, 0x01, 0x00, 0x00 }, "Render toggles");
	InstallJump(ShadowResolutionAddr, ShadowResolutionSize, &ShadowResolutionStub, { 0xD8, 0x48, 0x48, 0xD9, 0x7D, 0xFE }, "Shadow resolution override");
	InstallJump(ShadowBlurAddr, ShadowBlurSize, &ShadowBlurStub, { 0xF3, 0x0F, 0x10, 0x48, 0x48 }, "Shadow blur override");
	InstallJump(CharacterLODAddr, CharacterLODSize, &CharacterLODStub, { 0xF3, 0x0F, 0x10, 0x86, 0x28, 0x07, 0x00, 0x00 }, "Character LOD override");
	InstallJump(DepthOfFieldAddr, DepthOfFieldSize, &DepthOfFieldStub, { 0x80, 0x79, 0x04, 0x00, 0x74, 0x3D }, "Depth of field toggle");

	for (int i = 0; i < OverrideCount; i++)
	{
		const Override& entry = Overrides[i];

		if (!entry.WriteAddr)
		{
			continue;
		}

		uint32_t offset = entry.Offset - 0x40;
		WriteJumpBacks[i] = entry.WriteAddr + 6;
		InstallJump(entry.WriteAddr, 6, OptionWriteStubs[i],
			{ 0xD9, 0x9E, (uint8_t)offset, (uint8_t)(offset >> 8), 0x00, 0x00 }, entry.Key);
	}

	return true;
}
