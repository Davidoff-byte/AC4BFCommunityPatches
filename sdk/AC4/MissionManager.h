#pragma once

#include "ACHook.h"
#include "HandleManager.h"

class Mission {
public:
	void CancelMission(bool reset) {
		Hook::CallClassMethod<void, Mission*, bool>(0x725450, this, reset);
	}
};

class MissionManager {
public:
	inline static MissionManager* GetInstance() {
		return *(MissionManager**)0x02ac1e8c;
	}

	void ClearAllHistoriesAndReset();
	void ClearAllHistories();
	void ClearMissionPortal();
	void ClearReplaySettings();

	void LoadMissionRoot(uint64_t rootID, uint64_t bootNodeID);
	void BootFromStartupNode(Handle&, bool);

	Mission* GetExclusiveMission();
	const Handle& GetMissionRootHandle();

	bool GetMissionsInitialized();
};