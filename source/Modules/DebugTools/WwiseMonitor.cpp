// Lists the Wwise audio files (wem) that are playing.

#include "DebugTools.h"

#include <AC4/ACHook.h>

#include <cstdio>
#include <unordered_map>
#include <vector>

namespace
{
	using namespace DebugTools;

	constexpr uintptr_t EventCallbackAddr = 0x6718E0;
	constexpr size_t EventCallbackSize = 6;

	constexpr uintptr_t CookieCheckAddr = 0x671BC5;

	constexpr uintptr_t CallbackFlagsAddr = 0x671BCA;

	constexpr uintptr_t GetSoundIDCallAddr = 0xD26808;

	constexpr uintptr_t HandleWwiseCallbackFunc = 0x54AD60;

	constexpr unsigned int AkEndOfEvent = 1;
	constexpr unsigned int AkDuration = 8;

	struct PlayingWem
	{
		uint32_t PlayingID;
		uint32_t EventID;
		uint32_t MediaID;
		float Duration;
		uint32_t GameObjectID;
		DWORD StartTime;
		bool Ended;
	};

	struct WemKey
	{
		uint32_t PlayingID;
		uint32_t MediaID;

		bool operator==(const WemKey& other) const
		{
			return PlayingID == other.PlayingID && MediaID == other.MediaID;
		}
	};

	struct WemKeyHash
	{
		size_t operator()(const WemKey& key) const
		{
			return std::hash<uint64_t>()(((uint64_t)key.PlayingID << 32) | key.MediaID);
		}
	};

	CRITICAL_SECTION Lock;
	std::unordered_map<WemKey, PlayingWem, WemKeyHash> Playing;

	uint32_t(__thiscall* GetSoundID)(void* pbi) = nullptr;

	// 32-bit AkDurationCallbackInfo layout:
	// +0x00: pCookie      (DWORD)
	// +0x04: eventID      (DWORD)
	// +0x08: playingID    (DWORD)
	// +0x0C: gameObjID    (DWORD)
	// +0x10: fDuration    (float)
	// +0x14: fEstDuration (float)
	// +0x18: audioNodeID  (DWORD) = the wem id
	void Record(unsigned int type, uint32_t* info)
	{
		if (type == AkDuration)
		{
			PlayingWem wem = {};
			wem.PlayingID = info[2];
			wem.EventID = info[1];
			wem.GameObjectID = info[3];
			wem.Duration = *reinterpret_cast<float*>(&info[4]);
			wem.MediaID = info[6];
			wem.StartTime = GetTickCount();
			wem.Ended = false;

			if (wem.MediaID != 0)
			{
				EnterCriticalSection(&Lock);
				Playing[{ wem.PlayingID, wem.MediaID }] = wem;
				LeaveCriticalSection(&Lock);
			}
		}
		else if (type == AkEndOfEvent)
		{
			uint32_t playingID = info[2];

			EnterCriticalSection(&Lock);

			for (auto& [key, entry] : Playing)
			{
				if (key.PlayingID == playingID)
				{
					entry.Ended = true;
				}
			}

			LeaveCriticalSection(&Lock);
		}
	}

	void __cdecl EventCallback(unsigned int type, uint32_t* info)
	{
		if (!info)
		{
			return;
		}

		Record(type, info);

		void* cookie = reinterpret_cast<void*>(info[0]);

		if (!cookie)
		{
			return;
		}

		if (type == AkDuration)
		{
			*reinterpret_cast<float*>(static_cast<char*>(cookie) + 0x24) = *reinterpret_cast<float*>(&info[4]);
		}

		Hook::CallClassMethod<void, void*, unsigned int>(HandleWwiseCallbackFunc, cookie, type);
	}

	uint32_t __fastcall GetMediaID(void* pbi, void*)
	{
		uint32_t* media = *reinterpret_cast<uint32_t**>(static_cast<char*>(pbi) + 0x64);

		if (!media)
		{
			return GetSoundID(pbi);
		}

		return *media;
	}

	std::vector<PlayingWem> GetPlayingWems()
	{
		std::vector<PlayingWem> result;
		DWORD now = GetTickCount();

		EnterCriticalSection(&Lock);

		for (auto it = Playing.begin(); it != Playing.end(); )
		{
			PlayingWem& wem = it->second;
			float elapsedMs = (float)(now - wem.StartTime);
			bool ended = wem.Ended && now - wem.StartTime > 30000;
			bool stale = !wem.Ended && wem.Duration > 0.0f && elapsedMs > wem.Duration + 10000.0f;

			if (ended || stale)
			{
				it = Playing.erase(it);
			}
			else
			{
				++it;
			}
		}

		result.reserve(Playing.size());

		for (auto& [key, wem] : Playing)
		{
			result.push_back(wem);
		}

		LeaveCriticalSection(&Lock);

		return result;
	}

	bool IsStale(const PlayingWem& wem, float elapsed)
	{
		float duration = wem.Duration / 1000.0f;

		return !wem.Ended && duration > 0.0f && elapsed > duration + 1.0f;
	}

	void __cdecl DumpToLog(void*)
	{
		std::vector<PlayingWem> wems = GetPlayingWems();
		DWORD now = GetTickCount();

		int active = 0;
		int ended = 0;

		for (const PlayingWem& wem : wems)
		{
			if (wem.Ended)
			{
				ended++;
			}
			else
			{
				active++;
			}
		}

		Print("=== Wwise WEM Tracker: %d active, %d ended, %d total ===", active, ended, (int)wems.size());

		for (const PlayingWem& wem : wems)
		{
			float elapsed = (now - wem.StartTime) / 1000.0f;
			const char* status = wem.Ended ? "ENDED" : (IsStale(wem, elapsed) ? "STALE" : "PLAYING");

			Print("  [%s] wem=%-12u dur=%.1fs elapsed=%.1fs obj=%u", status, wem.MediaID, wem.Duration / 1000.0f, elapsed, wem.GameObjectID);
		}

		Print("===================================================");
	}
}

namespace DebugTools::WwiseMonitor
{
	void Install()
	{
		InitializeCriticalSection(&Lock);

		if (!cp::Patch::Jump(EventCallbackAddr, EventCallbackSize, &EventCallback, { 0x55, 0x8B, 0xEC, 0x8B, 0x55, 0x08 }))
		{
			cp::LogWarning("Wwise monitor not installed");
			return;
		}

		bool installed = cp::Patch::Bytes(CookieCheckAddr, { 0x74, 0x0B }, { 0x90, 0x90 });
		installed &= cp::Patch::Bytes(CallbackFlagsAddr, { 0x01 }, { 0x09 });

		GetSoundID = reinterpret_cast<decltype(GetSoundID)>(cp::Patch::Call(GetSoundIDCallAddr, &GetMediaID));
		installed &= GetSoundID != nullptr;

		if (!installed)
		{
			cp::LogWarning("Wwise monitor only partly installed");
		}

		cp::Gui::AddKeybind("PrintCurrentlyPlayingWems", VK_F11, DumpToLog);
	}

	void RenderPanel()
	{
		std::vector<PlayingWem> wems = GetPlayingWems();
		DWORD now = GetTickCount();

		int active = 0;
		int ended = 0;

		for (const PlayingWem& wem : wems)
		{
			if (wem.Ended)
			{
				ended++;
			}
			else
			{
				active++;
			}
		}

		ImGui::Text("Active: %d  |  Recently Ended: %d  |  Total tracked: %d", active, ended, (int)wems.size());
		ImGui::Separator();

		ImGuiTableFlags flags = ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY;

		if (ImGui::BeginTable("##WemTable", 5, flags, ImVec2(0.0f, ImGui::GetContentRegionAvail().y)))
		{
			ImGui::TableSetupScrollFreeze(0, 1);
			ImGui::TableSetupColumn("Status", ImGuiTableColumnFlags_WidthFixed, 60.0f);
			ImGui::TableSetupColumn("WEM ID", ImGuiTableColumnFlags_WidthFixed, 110.0f);
			ImGui::TableSetupColumn("Duration", ImGuiTableColumnFlags_WidthFixed, 70.0f);
			ImGui::TableSetupColumn("Elapsed", ImGuiTableColumnFlags_WidthFixed, 70.0f);
			ImGui::TableSetupColumn("Game Obj", ImGuiTableColumnFlags_WidthFixed, 90.0f);
			ImGui::TableHeadersRow();

			for (int i = 0; i < (int)wems.size(); i++)
			{
				const PlayingWem& wem = wems[i];
				float elapsed = (now - wem.StartTime) / 1000.0f;

				ImGui::TableNextRow();
				ImGui::TableNextColumn();

				char rowId[32];
				sprintf_s(rowId, "##wem_%d", i);
				ImGui::Selectable(rowId, false, ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowOverlap);

				if (ImGui::BeginPopupContextItem())
				{
					char label[64];
					sprintf_s(label, "Copy WEM ID (%u)", wem.MediaID);

					if (ImGui::MenuItem(label))
					{
						char id[16];
						sprintf_s(id, "%u", wem.MediaID);
						ImGui::SetClipboardText(id);
					}

					ImGui::EndPopup();
				}

				ImGui::SameLine();

				if (wem.Ended)
				{
					ImGui::TextColored(ImVec4(0.5f, 0.5f, 0.5f, 1.0f), "ENDED");
				}
				else if (IsStale(wem, elapsed))
				{
					ImGui::TextColored(ImVec4(1.0f, 0.6f, 0.0f, 1.0f), "STALE");
				}
				else
				{
					ImGui::TextColored(ImVec4(0.2f, 1.0f, 0.2f, 1.0f), "PLAYING");
				}

				ImGui::TableNextColumn();
				ImGui::Text("%u", wem.MediaID);

				ImGui::TableNextColumn();
				ImGui::Text("%.1fs", wem.Duration / 1000.0f);

				ImGui::TableNextColumn();
				ImGui::Text("%.1fs", elapsed);

				ImGui::TableNextColumn();
				ImGui::Text("%u", wem.GameObjectID);
			}

			ImGui::EndTable();
		}
	}
}
