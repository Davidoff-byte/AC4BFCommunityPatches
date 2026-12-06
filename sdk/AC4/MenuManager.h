#pragma once

#include "Global.h"
#include "Scimitar/World/World.h"

class MenuManager {
public:
	inline static MenuManager* GetInstance()
	{
		return *(MenuManager**)0x4DE4D34;
	}

	void PauseForMenu(World* world, Handle menuMaster) {
		Hook::CallClassMethod<void, MenuManager*, World*, Handle>(0x1020130, this, world, menuMaster);
	}

	void UnpauseForMenu() {
		Hook::CallClassMethod<void, MenuManager*>(0x1028020, this);
	}

	void ExitReplayMode(bool arg) {
		Hook::CallClassMethod<void, MenuManager*, bool>(0xfff6b0, this, arg);
	}
};
