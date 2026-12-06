#pragma once

#include "Global.h"

class PlayerProgressionManager
{
public:
	inline static PlayerProgressionManager* GetInstance()
	{
		return (PlayerProgressionManager*)0x04DEEDDC;
	}

	void RespawnPlayerInternal(int world, bool needFadeFX, int columnTags);
	void RespawnPlayer(bool needFadeFX, int columnTags);
};
