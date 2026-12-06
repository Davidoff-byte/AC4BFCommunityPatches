// Debug counters for the renderer limits a high loading range runs into. Ported from AC4Tweaker's RenderLimits.cpp.

#include <CommunityPatches/Module.h>
#include <Windows.h>
#include <vector>

CP_MODULE("RenderLimits", "1.0.0", CP_CATEGORY_DEVELOPER, "Debug counters for graphic object ids, occlusion queries and draw lists")

namespace
{
	constexpr uintptr_t IdTableCountAddr = 0x4DD2404;
	constexpr uintptr_t IdFreeStackAddr = 0x4DD240C;
	constexpr uintptr_t IdFreeCountAddr = 0x4DD2410;

	constexpr uintptr_t SlotGroupsAddr = 0x4DD23F0;

	constexpr uintptr_t SlotRequestAddr = 0x92ED42;
	constexpr size_t SlotRequestSize = 0x6;
	uintptr_t SlotRequestJumpBack = SlotRequestAddr + SlotRequestSize;

	constexpr uintptr_t SlotOverflowAddr = 0x92ED57;
	constexpr size_t SlotOverflowSize = 0x5;
	uintptr_t SlotOverflowJumpBack = SlotOverflowAddr + SlotOverflowSize;

	constexpr uintptr_t MainListDropAddr = 0x868D1F;
	constexpr size_t MainListDropSize = 0x7;
	uintptr_t MainListDropJumpBack = 0x868DE2;

	constexpr uintptr_t CascadeListDropAddr = 0x868E9A;
	constexpr size_t CascadeListDropSize = 0x9;
	uintptr_t CascadeListDropJumpBack = 0x868F13;

	constexpr uintptr_t List2D4DropAddr = 0x868F82;
	constexpr size_t List2D4DropSize = 0x9;
	uintptr_t List2D4DropJumpBack = 0x869006;

	constexpr uintptr_t List244DropAddr = 0x86907A;
	constexpr size_t List244DropSize = 0x9;
	uintptr_t List244DropJumpBack = 0x8690FE;

	constexpr uintptr_t List5A4DropAddr = 0x86916B;
	constexpr size_t List5A4DropSize = 0x9;
	uintptr_t List5A4DropJumpBack = 0x8691D5;

	constexpr int DrawableIdLimit = 0x4000;

	constexpr int DrawListCount = 5;
	const char* DrawListNames[DrawListCount] = { "main", "cascades (+0x364)", "+0x2D4", "+0x244", "+0x5A4" };

	struct Stats
	{
		int PoolSize = 0;
		int LiveIds = 0;
		int HighestId = -1;
		int IdsAbove14Bits = 0;

		int SlotCapacity = 0;
		int SlotRequestsPerSecond = 0;
		int SlotOverflowsPerSecond = 0;
		int PeakSlotIndex = 0;

		int ListDropsPerSecond[DrawListCount] = {};
		int ListCapacity[DrawListCount] = {};
	} CurrentStats;

	struct Settings
	{
		bool Enabled = false;
		bool LogToFile = false;
	} Settings;

	volatile LONG SlotRequests = 0;
	volatile LONG SlotOverflows = 0;
	volatile LONG PeakSlot = 0;
	volatile LONG ListDrops[DrawListCount] = {};
	volatile LONG ListCapacity[DrawListCount] = {};

	void __declspec(naked) SlotRequest()
	{
		__asm
		{
			lock inc SlotRequests
			cmp eax, PeakSlot
			jle Skip
			mov PeakSlot, eax

		Skip:
			mov ecx, dword ptr ds:[0x04DD23F0]
			jmp SlotRequestJumpBack
		}
	}

	void __declspec(naked) SlotOverflow()
	{
		__asm
		{
			lock inc SlotOverflows
			mov eax, 0x800
			jmp SlotOverflowJumpBack
		}
	}

	void __declspec(naked) MainListDrop()
	{
		__asm
		{
			lock inc ListDrops[0 * 4]
			mov ListCapacity[0 * 4], ecx
			or edx, 0xFFFFFFFF
			lock xadd [esi], edx
			jmp MainListDropJumpBack
		}
	}

	void __declspec(naked) CascadeListDrop()
	{
		__asm
		{
			lock inc ListDrops[1 * 4]
			mov ListCapacity[1 * 4], edx
			mov eax, esi
			or edx, 0xFFFFFFFF
			lock xadd [eax], edx
			jmp CascadeListDropJumpBack
		}
	}

	void __declspec(naked) List2D4Drop()
	{
		__asm
		{
			lock inc ListDrops[2 * 4]
			mov ListCapacity[2 * 4], esi
			mov eax, edx
			or esi, 0xFFFFFFFF
			lock xadd [eax], esi
			jmp List2D4DropJumpBack
		}
	}

	void __declspec(naked) List244Drop()
	{
		__asm
		{
			lock inc ListDrops[3 * 4]
			mov ListCapacity[3 * 4], esi
			mov eax, edx
			or esi, 0xFFFFFFFF
			lock xadd [eax], esi
			jmp List244DropJumpBack
		}
	}

	void __declspec(naked) List5A4Drop()
	{
		__asm
		{
			lock inc ListDrops[4 * 4]
			mov ListCapacity[4 * 4], ecx
			mov eax, edx
			or ecx, 0xFFFFFFFF
			lock xadd [eax], ecx
			jmp List5A4DropJumpBack
		}
	}

	void SampleIds()
	{
		int poolSize = *reinterpret_cast<int*>(IdTableCountAddr);
		int freeCount = *reinterpret_cast<int*>(IdFreeCountAddr);
		int* freeStack = *reinterpret_cast<int**>(IdFreeStackAddr);
		int liveIds = 0;
		int highestId = -1;
		int above = 0;

		if (freeStack && poolSize > 0 && freeCount <= poolSize)
		{
			std::vector<bool> isFree(poolSize, false);

			for (int i = 0; i < freeCount; i++)
			{
				int id = freeStack[i];

				if (id >= 0 && id < poolSize)
				{
					isFree[id] = true;
				}
			}

			for (int id = 0; id < poolSize; id++)
			{
				if (!isFree[id])
				{
					liveIds++;
					highestId = id;

					if (id >= DrawableIdLimit)
					{
						above++;
					}
				}
			}
		}

		CurrentStats.PoolSize = poolSize;
		CurrentStats.LiveIds = liveIds;
		CurrentStats.HighestId = highestId;
		CurrentStats.IdsAbove14Bits = above;
	}

	DWORD WINAPI SamplerThread(LPVOID)
	{
		while (true)
		{
			Sleep(1000);

			if (!Settings.Enabled)
			{
				InterlockedExchange(&SlotRequests, 0);
				InterlockedExchange(&SlotOverflows, 0);
				InterlockedExchange(&PeakSlot, 0);

				for (int i = 0; i < DrawListCount; i++)
				{
					InterlockedExchange(&ListDrops[i], 0);
				}

				continue;
			}

			SampleIds();

			uintptr_t slotGroups = *reinterpret_cast<uintptr_t*>(SlotGroupsAddr);

			CurrentStats.SlotCapacity = slotGroups ? *reinterpret_cast<uint16_t*>(slotGroups + 6) : 0;
			CurrentStats.SlotRequestsPerSecond = InterlockedExchange(&SlotRequests, 0);
			CurrentStats.SlotOverflowsPerSecond = InterlockedExchange(&SlotOverflows, 0);
			CurrentStats.PeakSlotIndex = InterlockedExchange(&PeakSlot, 0);

			for (int i = 0; i < DrawListCount; i++)
			{
				CurrentStats.ListDropsPerSecond[i] = InterlockedExchange(&ListDrops[i], 0);
				CurrentStats.ListCapacity[i] = ListCapacity[i];
			}

			if (Settings.LogToFile)
			{
				cp::Log("Ids %d live / %d pool, highest %d, %d above 16383 | occlusion queries peak %d / %d, %d requests, %d overflows per second",
					CurrentStats.LiveIds, CurrentStats.PoolSize, CurrentStats.HighestId, CurrentStats.IdsAbove14Bits,
					CurrentStats.PeakSlotIndex, CurrentStats.SlotCapacity, CurrentStats.SlotRequestsPerSecond, CurrentStats.SlotOverflowsPerSecond);

				for (int i = 0; i < DrawListCount; i++)
				{
					if (CurrentStats.ListDropsPerSecond[i] > 0)
					{
						cp::Log("Draw list %s dropped %d entries per second (capacity %d)",
							DrawListNames[i], CurrentStats.ListDropsPerSecond[i], CurrentStats.ListCapacity[i]);
					}
				}
			}
		}

		return 0;
	}

	void __cdecl RenderPanel(void*)
	{
		ImGui::SeparatorText("Render limits");

		if (ImGui::Checkbox("Count render limits", &Settings.Enabled))
		{
			cp::Config::SetBool("RenderLimits", "Enabled", Settings.Enabled);
		}

		cp::Gui::HelpMarker("Counts graphic object ids and occlusion queries, updated once per second.");

		if (ImGui::Checkbox("Log render limits", &Settings.LogToFile))
		{
			cp::Config::SetBool("RenderLimits", "LogToFile", Settings.LogToFile);
		}

		cp::Gui::HelpMarker("Also writes the counts to CommunityPatches.log once per second.");

		ImGui::BeginDisabled(!Settings.Enabled);

		ImGui::Text("Graphic object ids: %d live / %d pool, highest %d", CurrentStats.LiveIds, CurrentStats.PoolSize, CurrentStats.HighestId);
		ImGui::Text("Ids above 16383 (not drawn): %d", CurrentStats.IdsAbove14Bits);
		ImGui::Text("Occlusion queries: peak %d / %d", CurrentStats.PeakSlotIndex, CurrentStats.SlotCapacity);
		ImGui::Text("Slot requests per second: %d, overflows per second: %d", CurrentStats.SlotRequestsPerSecond, CurrentStats.SlotOverflowsPerSecond);

		for (int i = 0; i < DrawListCount; i++)
		{
			ImGui::Text("Draw list %s: %d dropped per second (capacity %d)", DrawListNames[i], CurrentStats.ListDropsPerSecond[i], CurrentStats.ListCapacity[i]);
		}

		ImGui::EndDisabled();
	}
}

bool ModuleLoad()
{
	Settings.Enabled = cp::Config::GetBool("RenderLimits", "Enabled", false);
	Settings.LogToFile = cp::Config::GetBool("RenderLimits", "LogToFile", false);

	if (!cp::Patch::Jump(SlotRequestAddr, SlotRequestSize, &SlotRequest, { 0x8B, 0x0D, 0xF0, 0x23, 0xDD, 0x04 }))
	{
		return false;
	}

	if (!cp::Patch::Jump(SlotOverflowAddr, SlotOverflowSize, &SlotOverflow, { 0xB8, 0x00, 0x08, 0x00, 0x00 }))
	{
		cp::LogWarning("Occlusion query overflows are not counted");
	}

	const bool lists[] =
	{
		cp::Patch::Jump(MainListDropAddr, MainListDropSize, &MainListDrop, { 0x83, 0xCA, 0xFF, 0xF0, 0x0F, 0xC1, 0x16 }),
		cp::Patch::Jump(CascadeListDropAddr, CascadeListDropSize, &CascadeListDrop, { 0x8B, 0xC6, 0x83, 0xCA, 0xFF, 0xF0, 0x0F, 0xC1, 0x10 }),
		cp::Patch::Jump(List2D4DropAddr, List2D4DropSize, &List2D4Drop, { 0x8B, 0xC2, 0x83, 0xCE, 0xFF, 0xF0, 0x0F, 0xC1, 0x30 }),
		cp::Patch::Jump(List244DropAddr, List244DropSize, &List244Drop, { 0x8B, 0xC2, 0x83, 0xCE, 0xFF, 0xF0, 0x0F, 0xC1, 0x30 }),
		cp::Patch::Jump(List5A4DropAddr, List5A4DropSize, &List5A4Drop, { 0x8B, 0xC2, 0x83, 0xC9, 0xFF, 0xF0, 0x0F, 0xC1, 0x08 }),
	};

	for (int i = 0; i < DrawListCount; i++)
	{
		if (!lists[i])
		{
			cp::LogWarning("Drops of draw list %s are not counted", DrawListNames[i]);
		}
	}

	HANDLE thread = CreateThread(nullptr, 0, SamplerThread, nullptr, 0, nullptr);

	if (thread)
	{
		CloseHandle(thread);
	}
	else
	{
		cp::LogError("Couldn't start the sampler thread, the counts are not updated");
	}

	cp::Gui::AddPanel("Render Limits", RenderPanel);

	return true;
}
