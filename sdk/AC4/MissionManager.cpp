#include "MissionManager.h"
#include "SaveGameManager.h"

void MissionManager::ClearAllHistories() {
	Hook::CallClassMethod<void, MissionManager*>(0x623c30, this);
}

void MissionManager::ClearAllHistoriesAndReset() {
	ClearAllHistories();

	SaveGameManager::GetInstance()->ScheduleSaveGame(2, 0xF, 0);
	SaveGameManager::GetInstance()->ScheduleSaveGame(0x20, 0xF, 0);
}

void MissionManager::ClearMissionPortal() {
	Hook::CallClassMethod<void, MissionManager*>(0x621f40, this);
}

void MissionManager::ClearReplaySettings() {
	Hook::CallClassMethod<void, MissionManager*>(0x6286a0, this);
}

void MissionManager::LoadMissionRoot(uint64_t rootID, uint64_t bootNodeID) {
	Hook::CallClassMethod<void, MissionManager*, uint64_t, uint64_t>(0x628570, this, rootID, bootNodeID);
}

void MissionManager::BootFromStartupNode(Handle& startupPointHdl, bool clearDataLayers) {
	Hook::CallClassMethod<void, MissionManager*, Handle, bool>(0x62a930, this, startupPointHdl, clearDataLayers);
}

Mission* MissionManager::GetExclusiveMission() {
	return Hook::CallClassMethod<Mission*, MissionManager*>(0x623c90, this);
}

const Handle& MissionManager::GetMissionRootHandle() {
	return *(Handle*)((char*)this + 0xC);
}

bool MissionManager::GetMissionsInitialized() {
	return *((uint8_t*)this + 0x130) & 0x40;
}

