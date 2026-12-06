#include "AIEntityHelper.h"

namespace AIEntityHelper
{
	AbstractEntityAI* __fastcall GetEntityAI(Entity* entity)
	{
		return Hook::CallCdeclMethod<AbstractEntityAI*, Entity*>(0x006F5F70, entity);
	}

	char __fastcall IsInfiniteBreathMode(int entityai)
	{
		return Hook::CallCdeclMethod<char, int>(0x01310560, entityai);
	}

	char __fastcall IsGodMode(int entityai)
	{
		return Hook::CallCdeclMethod<char, int>(0x01310470, entityai);
	}

	int __fastcall GetHuman(int entity)
	{
		return Hook::CallCdeclMethod<int, int>(0x013905A0, entity);
	}
}