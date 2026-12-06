#pragma once

#include "ACHook.h"

class WhiteRoomManager {
public:
	inline static WhiteRoomManager* GetInstance()
	{
		return (WhiteRoomManager*)0x02ac1e7c;
	}

	bool CanStartLoading() {
		return Hook::CallClassMethod<bool, WhiteRoomManager*>(0x017d5ff0, this);
	}
};