#pragma once

#include "..\..\..\Global.h"
#include "AbstractEntityAI.h"
#include "..\Entity.h"

namespace AIEntityHelper
{
	AbstractEntityAI* __fastcall GetEntityAI(Entity* entity);
	char __fastcall IsInfiniteBreathMode(int entityai);
	char __fastcall IsGodMode(int entityai);
	int __fastcall GetHuman(int entity);
}
