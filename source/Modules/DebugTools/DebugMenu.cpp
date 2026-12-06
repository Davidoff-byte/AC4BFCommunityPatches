// The game's leftover debug map menu. Ported from AC4Tweaker

#include "DebugTools.h"

#include <AC4/Fire.h>
#include <AC4/HandleManager.h>
#include <AC4/MenuManager.h>
#include <AC4/MissionManager.h>
#include <AC4/SaveGameManager.h>
#include <AC4/SystemStateManager.h>
#include <AC4/WhiteRoomManager.h>
#include <AC4/DirectDataAccess.h>
#include <AC4/Scimitar/GameBootstrap.h>
#include <AC4/Scimitar/Universe/LoadingScreenComponent.h>
#include <AC4/Scimitar/World/World.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cwchar>
#include <string>
#include <vector>

namespace
{
	using namespace DebugTools;

	constexpr uintptr_t UpdateSlotAddr = 0x26E4A28;
	constexpr uintptr_t RegisterCallbacksSlotAddr = 0x26E4A30;
	constexpr uintptr_t OnFlashLoadedSlotAddr = 0x26E4A34;
	constexpr uintptr_t OnIntroCompletedSlotAddr = 0x26E4A3C;
	constexpr uintptr_t OnOutroCompletedSlotAddr = 0x26E4A40;

	constexpr uintptr_t FireItemComponentUpdateFunc = 0x15D1AF0;
	constexpr uintptr_t RegisterCallbacksFunc = 0x7FFA90;
	constexpr uintptr_t OnFlashLoadedFunc = 0x804B40;
	constexpr uintptr_t OnIntroCompletedFunc = 0x7EFAD0;
	constexpr uintptr_t OnOutroCompletedFunc = 0x7EFAE0;

	constexpr uintptr_t RequestLoadFunc = 0x804C40;
	constexpr uintptr_t RequestUnloadFunc = 0x804CC0;
	constexpr uintptr_t RequestShowFunc = 0x7FA4F0;
	constexpr uintptr_t RequestHideFunc = 0x7FA550;
	constexpr uintptr_t RegisterCallbackFunc = 0x7F3820;

	constexpr uintptr_t MakeStringFunctorFunc = 0x805B20;
	constexpr uintptr_t MakeStringArgFunctorFunc = 0x14D0750;
	constexpr uintptr_t MakeThreeStringArgFunctorFunc = 0xFAB8F0;
	constexpr uintptr_t WStringFromStringFunc = 0x9A9610;
	constexpr uintptr_t GetCurrentGameWorldFunc = 0x54D4D0;

	constexpr uintptr_t MenuStringsFreeAddr = 0x102853A;
	constexpr size_t MenuStringsFreeSize = 0x75;

	constexpr uint32_t WorldClassID = 0xFBB63E47;

	constexpr uintptr_t ContentManagerInstanceAddr = 0x2ABE4D4;
	constexpr uintptr_t GetContentPackageOfCompleteWorldFunc = 0x56DBE0;
	std::atomic<DWORD> ToggleRequestTime = 0;

	uint64_t MissionNodeToLoad = 0;

	FireItemComponent* GetFireItemComponent(void* component)
	{
		return static_cast<FireItemComponent*>(component);
	}

	void RequestLoad(void* component)
	{
		Hook::CallClassMethod<void, void*>(RequestLoadFunc, component);

		void* master = *reinterpret_cast<void**>(static_cast<char*>(component) + 0x28);

		Handle masterHandle;
		masterHandle.m_HandleContainer = HandleManager::GetInstance()->CreateHandle(0, master);

		World* world = Hook::CallCdeclMethod<World*>(GetCurrentGameWorldFunc);

		MenuManager::GetInstance()->PauseForMenu(world, masterHandle);
	}

	void RequestUnload(void* component)
	{
		Hook::CallClassMethod<void, void*>(RequestUnloadFunc, component);

		MenuManager::GetInstance()->UnpauseForMenu();
	}

	void RequestShow(void* component)
	{
		Hook::CallClassMethod<void, void*>(RequestShowFunc, component);
	}

	void RequestHide(void* component)
	{
		Hook::CallClassMethod<void, void*>(RequestHideFunc, component);
	}

	void ToggleMenu(void* component)
	{
		switch (GetFireItemComponent(component)->m_ShowState)
		{
		case FireItemBase::ShowState_Hidden:
		case FireItemBase::ShowState_Hiding:
		case FireItemBase::ShowState_Unloading:
		case FireItemBase::ShowState_Unloaded:
			RequestLoad(component);
			break;

		case FireItemBase::ShowState_Shown:
		case FireItemBase::ShowState_Showing:
			RequestHide(component);
			break;

		default:
			break;
		}
	}

	void LoadPendingMission()
	{
		Handle node;
		node.m_HandleContainer = HandleManager::GetInstance()->CreateHandle(MissionNodeToLoad, nullptr);

		if (!node.m_HandleContainer || !node.m_HandleContainer->m_Object)
		{
			return;
		}

		MissionManager* missionManager = MissionManager::GetInstance();

		if (!missionManager->GetMissionsInitialized() || !WhiteRoomManager::GetInstance()->CanStartLoading())
		{
			return;
		}

		missionManager->ClearAllHistoriesAndReset();
		missionManager->ClearMissionPortal();

		if (Mission* exclusiveMission = missionManager->GetExclusiveMission())
		{
			exclusiveMission->CancelMission(false);
		}

		MenuManager::GetInstance()->ExitReplayMode(false);

		SaveGameDataManager::GetInstance()->SetUseFreeRoamHistoryPortal(true);

		MissionNodeToLoad = 0;

		SaveGameManager::GetInstance()->SetEnabled(false);
		missionManager->BootFromStartupNode(node, true);
		SaveGameManager::GetInstance()->SetEnabled(true);
		SaveGameManager::GetInstance()->ScheduleSaveGame(1, 0xF, 1);

		SaveGameDataManager::GetInstance()->SetUseFreeRoamHistoryPortal(false);

		SystemStateManager::GetInstance()->setIsInNonInteractiveMode(false);
	}


	void __fastcall Update(void* component, void*, World* world)
	{
		DWORD requestTime = ToggleRequestTime.exchange(0);

		if (requestTime && GetTickCount() - requestTime < 1000)
		{
			ToggleMenu(component);
		}

		if (MissionNodeToLoad)
		{
			LoadPendingMission();
		}

		Hook::CallClassMethod<void, void*, World*>(FireItemComponentUpdateFunc, component, world);
	}

	void __fastcall OnFlashLoaded(void* component, void*, void* arg)
	{
		Hook::CallClassMethod<void, void*, void*>(OnFlashLoadedFunc, component, arg);

		RequestShow(component);
	}

	void __fastcall OnIntroCompleted(void* component, void*, void* arg)
	{
		Hook::CallClassMethod<void, void*, void*>(OnIntroCompletedFunc, component, arg);

		GetFireItemComponent(component)->m_FireItem->SetActionScriptInputAware(true);
	}

	void __fastcall OnOutroCompleted(void* component, void*, void* arg)
	{
		Hook::CallClassMethod<void, void*, void*>(OnOutroCompletedFunc, component, arg);

		GetFireItemComponent(component)->m_FireItem->SetActionScriptInputAware(false);
		RequestUnload(component);
	}

	void* ReturnString(void* result, const char* value)
	{
		Hook::CallCdeclMethod<void*, void*, const char*>(WStringFromStringFunc, result, value);

		return result;
	}

	bool IsWorldInContentPackage(uint64_t worldID)
	{
		void* contentManager = *reinterpret_cast<void**>(ContentManagerInstanceAddr);

		if (!contentManager)
		{
			return false;
		}

		return Hook::CallClassMethod<void*, void*, uint64_t>(GetContentPackageOfCompleteWorldFunc, contentManager, worldID) != nullptr;
	}

	void AddExistingWorlds(SmallArray<LoadInfo>* loadInfos, std::vector<std::string>* worlds)
	{
		for (int i = 0; i < loadInfos->GetSize(); i++)
		{
			LoadInfo* info = loadInfos->GetElement(i);

			if (info && info->m_FileClassID == WorldClassID)
			{
				char prefix[256];
				sprintf_s(prefix, "%s%s", "PC", World::GetWorldAlternateSourcePrefixName(info->m_ObjectID));

				if (IsWorldInContentPackage(info->m_ObjectID) || DirectDataAccess::GetInstance()->AlternateSourceExists(prefix, 0))
				{
					worlds->push_back(info->m_FileName.c_str());
				}
			}
		}
	}

	void* __fastcall ExistingWorlds(void*, void*, void* result)
	{
		GameBootstrap* bootstrap = GameBootstrap::GetInstance();

		if (!bootstrap)
		{
			return ReturnString(result, "");
		}

		std::vector<std::string> worlds;

		AddExistingWorlds(&bootstrap->m_LoadInfo, &worlds);
		AddExistingWorlds(&bootstrap->m_DynamicLoadInfo, &worlds);

		std::sort(worlds.begin(), worlds.end());

		std::string worldNames;

		for (size_t i = 0; i < worlds.size(); i++)
		{
			worldNames += worlds[i];

			if (i < worlds.size() - 1)
			{
				worldNames += ";";
			}
		}

		return ReturnString(result, worldNames.c_str());
	}

	const char* GetMenuManagerString(size_t offset)
	{
		const char* value = *reinterpret_cast<const char**>(reinterpret_cast<char*>(MenuManager::GetInstance()) + offset);

		return value ? value : "";
	}

	void* __fastcall MissionNames(void*, void*, void* result)
	{
		return ReturnString(result, GetMenuManagerString(0x1C));
	}

	void* __fastcall MissionIDs(void*, void*, void* result)
	{
		return ReturnString(result, GetMenuManagerString(0x20));
	}

	void* __fastcall MissionWorlds(void*, void*, void* result)
	{
		return ReturnString(result, GetMenuManagerString(0x24));
	}

	void __fastcall LoadWorld(void* component, void*, const wchar_t* name)
	{
		char worldName[256] = {};
		size_t length = 0;
		wcstombs_s(&length, worldName, sizeof(worldName), name, sizeof(worldName) - 1);

		GameBootstrap* bootstrap = GameBootstrap::GetInstance();
		HandleManager* handleManager = HandleManager::GetInstance();
		LoadingScreenComponent* loadingScreen = LoadingScreenComponent::GetInstance();

		if (!bootstrap || !handleManager || !loadingScreen)
		{
			return;
		}

		uint64_t worldID = bootstrap->GetObjectID(worldName, WorldClassID);

		if (!worldID)
		{
			return;
		}

		HandleContainer* world = handleManager->CreateHandle(worldID, nullptr);
		HandleContainer* invalidHandle = HandleContainer::GetInvalidHandle();

		if (!world)
		{
			return;
		}

		loadingScreen->StartWorldLoading(&world, &invalidHandle, &invalidHandle, 0);

		RequestHide(component);
	}

	void __fastcall LoadGroup(void*, void*, const wchar_t*, const wchar_t*, const wchar_t*)
	{
	}

	void __fastcall LoadMission(void* component, void*, const wchar_t* root, const wchar_t* mission, const wchar_t*)
	{
		RequestHide(component);

		uint64_t missionID = 0;
		swscanf_s(mission, L"%llu", &missionID);
		MissionNodeToLoad = missionID;

		uint64_t rootID = 0;
		swscanf_s(root, L"%llu", &rootID);

		MissionManager* missionManager = MissionManager::GetInstance();
		missionManager->ClearAllHistoriesAndReset();
		missionManager->ClearMissionPortal();

		if (missionManager->GetMissionRootHandle().m_HandleContainer->GetObjectID() != rootID)
		{
			missionManager->LoadMissionRoot(rootID, 0);
		}

		// TODO: This is conditional on m_IsReplayModeActive
		missionManager->ClearReplaySettings();
	}

	void __fastcall LoadMissionWithWorldName(void*, void*, const wchar_t*, const wchar_t*, const wchar_t*)
	{
	}

	void RegisterCallback(void* component, const wchar_t* name, uintptr_t makeFunctor, const void* function)
	{
		void* functor = nullptr;

		Hook::CallCdeclMethod<void**, void**, void*, const void*, int>(makeFunctor, &functor, component, function, 0);
		Hook::CallClassMethod<void, void*, const wchar_t*, void*>(RegisterCallbackFunc, component, name, functor);
	}

	void __fastcall RegisterCallbacks(void* component, void*, void* arg)
	{
		Hook::CallClassMethod<void, void*, void*>(RegisterCallbacksFunc, component, arg);

		RegisterCallback(component, L"ExistingWorlds", MakeStringFunctorFunc, reinterpret_cast<const void*>(&ExistingWorlds));
		RegisterCallback(component, L"MissionNames", MakeStringFunctorFunc, reinterpret_cast<const void*>(&MissionNames));
		RegisterCallback(component, L"MissionIDs", MakeStringFunctorFunc, reinterpret_cast<const void*>(&MissionIDs));
		RegisterCallback(component, L"MissionWorlds", MakeStringFunctorFunc, reinterpret_cast<const void*>(&MissionWorlds));
		RegisterCallback(component, L"LoadWorld", MakeStringArgFunctorFunc, reinterpret_cast<const void*>(&LoadWorld));
		RegisterCallback(component, L"LoadGroup", MakeThreeStringArgFunctorFunc, reinterpret_cast<const void*>(&LoadGroup));
		RegisterCallback(component, L"LoadMission", MakeThreeStringArgFunctorFunc, reinterpret_cast<const void*>(&LoadMission));
		RegisterCallback(component, L"LoadStep", MakeThreeStringArgFunctorFunc, reinterpret_cast<const void*>(&LoadMission));
		RegisterCallback(component, L"LoadMissionWithWorldName", MakeThreeStringArgFunctorFunc, reinterpret_cast<const void*>(&LoadMissionWithWorldName));
	}

	bool PatchSlot(uintptr_t slot, uintptr_t original, const void* replacement)
	{
		uintptr_t value = reinterpret_cast<uintptr_t>(replacement);

		return cp::Api->PatchBytes(cp::Self, slot, &original, &value, sizeof(value));
	}

	void __cdecl OnToggleMapMenu(void*)
	{
		DWORD now = GetTickCount();

		ToggleRequestTime = now ? now : 1;
	}
}

namespace DebugTools::DebugMenu
{
	void Install()
	{
		if (!PatchSlot(RegisterCallbacksSlotAddr, RegisterCallbacksFunc, reinterpret_cast<const void*>(&RegisterCallbacks)))
		{
			cp::LogWarning("Debug menu not installed");
			return;
		}

		bool installed = PatchSlot(OnFlashLoadedSlotAddr, OnFlashLoadedFunc, reinterpret_cast<const void*>(&OnFlashLoaded));
		installed &= PatchSlot(OnIntroCompletedSlotAddr, OnIntroCompletedFunc, reinterpret_cast<const void*>(&OnIntroCompleted));
		installed &= PatchSlot(OnOutroCompletedSlotAddr, OnOutroCompletedFunc, reinterpret_cast<const void*>(&OnOutroCompleted));

		std::vector<uint8_t> nops(MenuStringsFreeSize, 0x90);

		static const uint8_t menuStringsFree[MenuStringsFreeSize] = {
			0x8B, 0x77, 0x1C, 0x3B, 0xF3, 0x74, 0x1D, 0x8B, 0x0D, 0xF4, 0x40, 0xAC, 0x02, 0x56, 0xE8, 0xE3,
			0x26, 0x7E, 0xFF, 0x8B, 0x15, 0xF0, 0x40, 0xAC, 0x02, 0x8B, 0x0A, 0x8B, 0x11, 0x50, 0x8B, 0x42,
			0x14, 0x56, 0xFF, 0xD0, 0x89, 0x5F, 0x1C, 0x8B, 0x77, 0x20, 0x3B, 0xF3, 0x74, 0x1D, 0x8B, 0x0D,
			0xF4, 0x40, 0xAC, 0x02, 0x56, 0xE8, 0xBC, 0x26, 0x7E, 0xFF, 0x8B, 0x0D, 0xF0, 0x40, 0xAC, 0x02,
			0x8B, 0x09, 0x8B, 0x11, 0x50, 0x8B, 0x42, 0x14, 0x56, 0xFF, 0xD0, 0x89, 0x5F, 0x20, 0x8B, 0x77,
			0x24, 0x3B, 0xF3, 0x74, 0x1D, 0x8B, 0x0D, 0xF4, 0x40, 0xAC, 0x02, 0x56, 0xE8, 0x95, 0x26, 0x7E,
			0xFF, 0x8B, 0x0D, 0xF0, 0x40, 0xAC, 0x02, 0x8B, 0x09, 0x8B, 0x11, 0x50, 0x8B, 0x42, 0x14, 0x56,
			0xFF, 0xD0, 0x89, 0x5F, 0x24 };

		installed &= cp::Api->PatchBytes(cp::Self, MenuStringsFreeAddr, menuStringsFree, nops.data(), nops.size());

		installed &= PatchSlot(UpdateSlotAddr, FireItemComponentUpdateFunc, reinterpret_cast<const void*>(&Update));

		if (!installed)
		{
			cp::LogWarning("Debug menu only partly installed");
		}

		cp::Gui::AddKeybind("ToggleMapMenu", VK_F10, OnToggleMapMenu);
	}
}
