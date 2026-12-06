// Aspect ratio fixes and render scale. Ported from AC4Tweaker.

#include <CommunityPatches/Module.h>
#include <Windows.h>
#include <intrin.h>
#include <cmath>

CP_MODULE("Resolution", "1.0.0", CP_CATEGORY_GRAPHICS, "Aspect ratio fixes (Hor+, no pillarboxing, 16:9 HUD) and render scale")

namespace
{
	constexpr float Aspect16x9 = 16.0f / 9.0f;
	constexpr float AspectEpsilon = 0.01f;

	constexpr uintptr_t AspectModeAddr = 0x8AB3DD;
	constexpr size_t AspectModeSize = 0x6;
	uintptr_t AspectModeJumpBack = AspectModeAddr + AspectModeSize;

	constexpr size_t OutputWidthOffset = 0x0C;
	constexpr size_t OutputHeightOffset = 0x10;
	constexpr size_t OutputAspectModeOffset = 0xCC;
	constexpr size_t OutputMultiMonitorOffset = 0x14;
	constexpr size_t OutputMonitorWidthOffset = 0x18;

	constexpr uintptr_t DetectMonitorsCallAddrs[] = { 0x94503D, 0x947430 };

	constexpr uintptr_t ProjectionCallAddrs[] = { 0x8AB842, 0x8AB883 };

	constexpr uintptr_t DisplayRectAddr = 0x92C3A0;
	constexpr size_t DisplayRectSize = 0x8;
	constexpr size_t DisplayRectOffset = 0xA8;
	constexpr uintptr_t HUDRectCaller = 0x8B2A31;

	constexpr uintptr_t RenderScaleAddr = 0x8ADC97;
	constexpr size_t RenderScaleSize = 0x6;
	uintptr_t RenderScaleJumpBack = RenderScaleAddr + RenderScaleSize;

	enum HUDLayout
	{
		HUDLayoutGame,
		HUDLayoutCentered,
	};

	struct
	{
		bool RemovePillarbox = true;
		bool KeepHorizontalFOV = true;
		int HUDLayout = HUDLayoutCentered;
		float RenderScale = 1.0f;
	} Settings;

	bool RenderScaleActive = false;
	float RenderScaleValue = 1.0f;

	uint8_t* volatile LastOutput = nullptr;

	using ProjectionFn = int(__cdecl*)(void* matrix, float nearPlane, float farPlane, float fov, float aspect, void* rect, void* frustum);
	ProjectionFn ProjectionOriginal = nullptr;

	using DetectMonitorsFn = int(__fastcall*)(uint8_t* output);
	DetectMonitorsFn DetectMonitorsOriginal = nullptr;

	uint32_t __stdcall FilterAspectMode(uint8_t* output)
	{
		uint32_t mode = *reinterpret_cast<const uint32_t*>(output + OutputAspectModeOffset);
		float width = *reinterpret_cast<const float*>(output + OutputWidthOffset);
		float height = *reinterpret_cast<const float*>(output + OutputHeightOffset);

		LastOutput = output;

		if (mode == 2 && Settings.RemovePillarbox && height > 0.0f && width / height > Aspect16x9 + AspectEpsilon)
		{
			return 0;
		}

		return mode;
	}

	void __declspec(naked) AspectModeStub()
	{
		__asm
		{
			push ecx
			push edx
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
			call FilterAspectMode
			movups xmm0, xmmword ptr [esp + 0x00]
			movups xmm1, xmmword ptr [esp + 0x10]
			movups xmm2, xmmword ptr [esp + 0x20]
			movups xmm3, xmmword ptr [esp + 0x30]
			movups xmm4, xmmword ptr [esp + 0x40]
			movups xmm5, xmmword ptr [esp + 0x50]
			movups xmm6, xmmword ptr [esp + 0x60]
			movups xmm7, xmmword ptr [esp + 0x70]
			add esp, 0x80
			pop edx
			pop ecx
			jmp AspectModeJumpBack
		}
	}

	int __cdecl Projection(void* matrix, float nearPlane, float farPlane, float fov, float aspect, void* rect, void* frustum)
	{
		if (Settings.KeepHorizontalFOV && aspect > 0.0f && aspect < Aspect16x9 - AspectEpsilon)
		{
			fov = 2.0f * std::atan(std::tan(fov * 0.5f) * Aspect16x9 / aspect);
		}

		return ProjectionOriginal(matrix, nearPlane, farPlane, fov, aspect, rect, frustum);
	}

	void __fastcall SetDisplayRect(uint8_t* display, void*, float x, float y, float width, float height)
	{
		const uint8_t* output = LastOutput;

		if (reinterpret_cast<uintptr_t>(_ReturnAddress()) == HUDRectCaller && RenderScaleActive && output && output[OutputMultiMonitorOffset])
		{
			width *= RenderScaleValue;
		}

		float* rect = reinterpret_cast<float*>(display + DisplayRectOffset);
		rect[0] = x;
		rect[1] = y;
		rect[2] = width;
		rect[3] = height;
	}

	void ApplyHUDLayout(uint8_t* output)
	{
		if (!output || Settings.HUDLayout == HUDLayoutGame)
		{
			return;
		}

		float width = *reinterpret_cast<float*>(output + OutputWidthOffset);
		float height = *reinterpret_cast<float*>(output + OutputHeightOffset);

		if (height > 0.0f && width / height > Aspect16x9 + AspectEpsilon)
		{
			output[OutputMultiMonitorOffset] = 1;
			*reinterpret_cast<int32_t*>(output + OutputMonitorWidthOffset) = (int32_t)std::floor(height * Aspect16x9 + 0.5f);
		}
		else
		{
			output[OutputMultiMonitorOffset] = 0;
		}
	}

	int __fastcall DetectMonitors(uint8_t* output)
	{
		int result = DetectMonitorsOriginal(output);

		ApplyHUDLayout(output);

		return result;
	}

	void __declspec(naked) RenderScaleStub()
	{
		__asm
		{
			cmp RenderScaleActive, 0
			je Done
			push eax
			mov eax, RenderScaleValue
			mov [ecx + 0x6C], eax
			pop eax

		Done:
			lea eax, [ecx + 0x1D0]
			jmp RenderScaleJumpBack
		}
	}

	void Checkbox(const char* label, const char* key, bool* value, const char* help)
	{
		if (ImGui::Checkbox(label, value))
		{
			cp::Config::SetBool("Resolution", key, *value);
		}

		cp::Gui::HelpMarker(help);
	}

	void __cdecl RenderPanel(void*)
	{
		ImGui::SeparatorText("Aspect ratio");

		Checkbox("Remove pillarboxing", "RemovePillarbox", &Settings.RemovePillarbox,
			"Cutscenes and menus fill the whole width of screens wider than 16:9 instead of having black bars at the sides.\nThe game keeps the vertical field of view, so they show more at the sides (Hor+).");
		Checkbox("Keep 16:9 horizontal FOV", "KeepHorizontalFOV", &Settings.KeepHorizontalFOV,
			"On screens narrower than 16:9 (16:10, 4:3) the vertical field of view is widened so the sides aren't cut off.");

		const char* layouts[] = { "Game (multi monitor detection)", "Centered 16:9" };
		ImGui::SetNextItemWidth(300.0f);

		if (ImGui::Combo("HUD layout", &Settings.HUDLayout, layouts, IM_ARRAYSIZE(layouts)))
		{
			cp::Config::SetInt("Resolution", "HUDLayout", Settings.HUDLayout);
			ApplyHUDLayout(LastOutput);
		}

		cp::Gui::HelpMarker("Where the HUD and menus go on screens wider than 16:9.\nGame: the game takes any screen wider than ~1.89:1 for three monitors and puts the HUD on the middle third.\nCentered 16:9: a 16:9 area in the middle.\nIf it doesn't change right away, apply the resolution again in the game's options.");

		ImGui::SeparatorText("Render scale");

		ImGui::SetNextItemWidth(300.0f);
		ImGui::SliderFloat("Render scale", &Settings.RenderScale, 0.5f, 2.0f, "%.2fx");

		if (ImGui::IsItemDeactivatedAfterEdit())
		{
			Settings.RenderScale = std::round(Settings.RenderScale * 20.0f) / 20.0f;
			cp::Config::SetFloat("Resolution", "RenderScale", Settings.RenderScale);
		}

		cp::Gui::HelpMarker("Renders the 3D scene at this multiple of the screen resolution and scales it to the screen.\nAbove 1 is supersampling (sharper, much slower), below 1 renders at a lower resolution.\nThe game's SSAO gets stronger and shows artifacts at higher scales, HBAO+ works at any scale.\nRequires a restart.");

		float currentScale = RenderScaleActive ? RenderScaleValue : 1.0f;

		if (std::fabs(Settings.RenderScale - currentScale) > 0.001f)
		{
			ImGui::TextDisabled("Restart the game to apply %.2fx (currently %.2fx).", Settings.RenderScale, currentScale);
		}
	}
}

bool ModuleLoad()
{
	Settings.RemovePillarbox = cp::Config::GetBool("Resolution", "RemovePillarbox", true);
	Settings.KeepHorizontalFOV = cp::Config::GetBool("Resolution", "KeepHorizontalFOV", true);
	Settings.HUDLayout = cp::Config::GetInt("Resolution", "HUDLayout", HUDLayoutCentered);

	if (Settings.HUDLayout < HUDLayoutGame || Settings.HUDLayout > HUDLayoutCentered)
	{
		Settings.HUDLayout = HUDLayoutCentered;
	}

	Settings.RenderScale = cp::Config::GetFloat("Resolution", "RenderScale", 1.0f);

	if (Settings.RenderScale < 0.5f || Settings.RenderScale > 2.0f)
	{
		Settings.RenderScale = 1.0f;
	}

	RenderScaleValue = Settings.RenderScale;
	RenderScaleActive = std::fabs(Settings.RenderScale - 1.0f) > 0.001f;

	cp::Gui::AddPanel("Resolution", RenderPanel);

	if (!cp::Patch::Jump(AspectModeAddr, AspectModeSize, &AspectModeStub, { 0x8B, 0x80, 0xCC, 0x00, 0x00, 0x00 }))
	{
		cp::LogWarning("Pillarbox removal not installed");
	}

	for (uintptr_t address : ProjectionCallAddrs)
	{
		if (ProjectionFn original = cp::Patch::Call(address, &Projection))
		{
			ProjectionOriginal = original;
		}
		else
		{
			cp::LogWarning("Projection hook at %08X not installed", (unsigned)address);
		}
	}

	for (uintptr_t address : DetectMonitorsCallAddrs)
	{
		if (DetectMonitorsFn original = cp::Patch::Call(address, &DetectMonitors))
		{
			DetectMonitorsOriginal = original;
		}
		else
		{
			cp::LogWarning("HUD layout hook at %08X not installed", (unsigned)address);
		}
	}

	if (!cp::Patch::Jump(DisplayRectAddr, DisplayRectSize, &SetDisplayRect, { 0x55, 0x8B, 0xEC, 0xF3, 0x0F, 0x10, 0x45, 0x08 }))
	{
		cp::LogWarning("HUD rect hook not installed");
	}

	if (!cp::Patch::Jump(RenderScaleAddr, RenderScaleSize, &RenderScaleStub, { 0x8D, 0x81, 0xD0, 0x01, 0x00, 0x00 }))
	{
		cp::LogWarning("Render scale not installed");
	}

	return true;
}
