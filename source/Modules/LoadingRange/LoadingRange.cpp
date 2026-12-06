// Loading range multipliers and the renderer limits a higher range runs into. Ported from AC4Tweaker's LoadingRange.cpp.

#include <CommunityPatches/Module.h>
#include <AC4/Memory.h>
#include <Windows.h>
#include <algorithm>

CP_MODULE("LoadingRange", "1.0.0", CP_CATEGORY_GRAPHICS, "Loading range multipliers and larger draw lists")

namespace
{
	constexpr uintptr_t LoadingDistanceAddr = 0x5D5E5D;
	constexpr size_t LoadingDistanceSize = 0x8;
	uintptr_t LoadingDistanceJumpBack = LoadingDistanceAddr + LoadingDistanceSize;

	constexpr size_t CustomLoadingRangeOffset = 0x6C;
	constexpr size_t MinimumLoadingDistanceOffset = 0x70;
	constexpr size_t AdvisorFlagsOffset = 0xA4;

	constexpr uintptr_t DrawListConstructorCallAddr = 0x8A4C8B;
	constexpr int DrawListCount = 96;
	constexpr int DrawListStride = 6;
	constexpr int DrawListEntrySize = 16;

	constexpr uintptr_t ObjectIdPoolSizeAddr = 0x92EB7B;
	constexpr uintptr_t ObjectIdPoolCheckAddr = 0x92EC23;

	struct
	{
		float NearMultiplier = 1.0f;
		float FarMultiplier = 1.0f;
		int DrawListMultiplier = 1;
		bool RaiseObjectIdLimit = true;
	} Settings;

	bool DistanceInstalled = false;

	struct AdvisorInfo
	{
		uintptr_t Advisor;
		DWORD Time;
		bool LongRange;
		uint32_t Minimum;
		uint32_t GameDistance;
		uint32_t Distance;
	};

	constexpr int MaxAdvisors = 8;
	AdvisorInfo Advisors[MaxAdvisors] = {};
	SRWLOCK AdvisorLock = SRWLOCK_INIT;

	void (__fastcall* DrawListConstructorOriginal)(uint32_t* lists) = nullptr;

	uint32_t __stdcall ScaleLoadingDistance(const uint8_t* advisor, uint32_t distance)
	{
		bool longRange = (advisor[AdvisorFlagsOffset] & 1) != 0;
		float multiplier = longRange ? Settings.FarMultiplier : Settings.NearMultiplier;
		uint32_t scaled = distance;

		if (multiplier != 1.0f && multiplier > 0.0f)
		{
			scaled = (uint32_t)(distance * multiplier + 0.5f);
		}

		DWORD now = GetTickCount();

		AcquireSRWLockExclusive(&AdvisorLock);

		AdvisorInfo* slot = nullptr;

		for (AdvisorInfo& info : Advisors)
		{
			if (info.Advisor == (uintptr_t)advisor)
			{
				slot = &info;
				break;
			}

			if (!slot || info.Time < slot->Time)
			{
				slot = &info;
			}
		}

		*slot = { (uintptr_t)advisor, now, longRange, *reinterpret_cast<const uint32_t*>(advisor + MinimumLoadingDistanceOffset), distance, scaled };

		ReleaseSRWLockExclusive(&AdvisorLock);

		return scaled;
	}

	void __declspec(naked) LoadingDistanceStub()
	{
		__asm
		{
			or eax, ecx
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
			push esi
			call ScaleLoadingDistance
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
			mov cl, [esi + 0xA4]
			jmp LoadingDistanceJumpBack
		}
	}

	void __fastcall DrawListConstructor(uint32_t* lists)
	{
		DrawListConstructorOriginal(lists);

		int resized = 0;

		for (int i = 0; i < DrawListCount; i++)
		{
			uint32_t* list = lists + i * DrawListStride;
			uint32_t capacity = list[2] & 0x7FFFFFFF;

			if (!list[0] || !(list[2] & 0x80000000) || !capacity)
			{
				continue;
			}

			uint32_t newCapacity = capacity * Settings.DrawListMultiplier;
			void* entries = Memory::Allocate(newCapacity * DrawListEntrySize);

			if (!entries)
			{
				continue;
			}

			list[0] = (uint32_t)entries;
			list[2] = newCapacity | 0x80000000;
			resized++;
		}

		cp::Log("Draw lists: %d of %d resized x%d", resized, DrawListCount, Settings.DrawListMultiplier);
	}

	void MultiplierSlider(const char* label, const char* key, float* value, const char* help)
	{
		ImGui::SetNextItemWidth(300.0f);
		ImGui::SliderFloat(label, value, 0.5f, 10.0f, "%.2fx");

		if (ImGui::IsItemDeactivatedAfterEdit())
		{
			cp::Config::SetFloat("LoadingRange", key, *value);
		}

		cp::Gui::HelpMarker(help);
	}

	void __cdecl RenderPanel(void*)
	{
		ImGui::SeparatorText("Loading range");

		ImGui::BeginDisabled(!DistanceInstalled);
		MultiplierSlider("Near multiplier", "NearMultiplier", &Settings.NearMultiplier,
			"Multiplies each world's own loading distance, used everywhere.\nVery FPS intensive. High values run into the renderer's object limits: objects and trees pop or vanish.");
		MultiplierSlider("Far multiplier", "FarMultiplier", &Settings.FarMultiplier,
			"Multiplies each world's own long range loading distance, used at sea.\nRaise it to reduce island pop-in.");
		ImGui::EndDisabled();

		ImGui::SetNextItemWidth(300.0f);

		if (ImGui::SliderInt("Draw list multiplier", &Settings.DrawListMultiplier, 1, 8))
		{
			cp::Config::SetInt("LoadingRange", "DrawListMultiplier", Settings.DrawListMultiplier);
		}

		cp::Gui::HelpMarker("Multiplies the capacity of the per frame draw lists. Objects past the capacity are not drawn, raise it when using a high loading range.\nRequires a restart.");

		if (ImGui::Checkbox("Raise object id limit", &Settings.RaiseObjectIdLimit))
		{
			cp::Config::SetBool("LoadingRange", "RaiseObjectIdLimit", Settings.RaiseObjectIdLimit);
		}

		cp::Gui::HelpMarker("Raises the graphic object id pool from 16384 to 65534 ids so allocating one doesn't fail.\nRequires a restart.");

		ImGui::SeparatorText("Current advisors");

		if (!ImGui::BeginTable("##Advisors", 5, ImGuiTableFlags_Borders | ImGuiTableFlags_SizingFixedFit))
		{
			return;
		}

		ImGui::TableSetupColumn("Advisor");
		ImGui::TableSetupColumn("Range");
		ImGui::TableSetupColumn("Minimum (m)");
		ImGui::TableSetupColumn("Game (m)");
		ImGui::TableSetupColumn("Used (m)");
		ImGui::TableHeadersRow();

		AdvisorInfo advisors[MaxAdvisors];
		AcquireSRWLockShared(&AdvisorLock);
		std::copy(std::begin(Advisors), std::end(Advisors), advisors);
		ReleaseSRWLockShared(&AdvisorLock);

		DWORD now = GetTickCount();

		for (const AdvisorInfo& info : advisors)
		{
			if (!info.Advisor || now - info.Time > 5000)
			{
				continue;
			}

			ImGui::TableNextColumn();
			ImGui::Text("%08X", (unsigned)info.Advisor);
			ImGui::TableNextColumn();
			ImGui::TextUnformatted(info.LongRange ? "Far" : "Near");
			ImGui::TableNextColumn();
			ImGui::Text("%u", info.Minimum);
			ImGui::TableNextColumn();
			ImGui::Text("%u", info.GameDistance);
			ImGui::TableNextColumn();
			ImGui::Text("%u", info.Distance);
		}

		ImGui::EndTable();
	}
}

bool ModuleLoad()
{
	Settings.NearMultiplier = cp::Config::GetFloat("LoadingRange", "NearMultiplier", 1.0f);
	Settings.FarMultiplier = cp::Config::GetFloat("LoadingRange", "FarMultiplier", 1.0f);
	Settings.DrawListMultiplier = std::clamp(cp::Config::GetInt("LoadingRange", "DrawListMultiplier", 1), 1, 8);
	Settings.RaiseObjectIdLimit = cp::Config::GetBool("LoadingRange", "RaiseObjectIdLimit", true);

	cp::Gui::AddPanel("Loading Range", RenderPanel);

	DistanceInstalled = cp::Patch::Jump(LoadingDistanceAddr, LoadingDistanceSize, &LoadingDistanceStub, { 0x0B, 0xC1, 0x8A, 0x8E, 0xA4, 0x00, 0x00, 0x00 });

	if (!DistanceInstalled)
	{
		cp::LogWarning("Loading range multipliers not installed");
	}

	if (Settings.DrawListMultiplier > 1)
	{
		DrawListConstructorOriginal = cp::Patch::Call(DrawListConstructorCallAddr, &DrawListConstructor);

		if (!DrawListConstructorOriginal)
		{
			cp::LogWarning("Draw list multiplier not installed");
		}
	}

	if (Settings.RaiseObjectIdLimit)
	{
		if (!cp::Patch::Bytes(ObjectIdPoolSizeAddr, { 0xBE, 0xFF, 0x3F, 0x00, 0x00 }, { 0xBE, 0xFD, 0xFF, 0x00, 0x00 }) ||
			!cp::Patch::Bytes(ObjectIdPoolCheckAddr, { 0x81, 0xFF, 0x00, 0x40, 0x00, 0x00 }, { 0x81, 0xFF, 0xFE, 0xFF, 0x00, 0x00 }))
		{
			cp::LogWarning("Object id limit not raised");
		}
	}

	return true;
}
