#include "Fire.h"

void* FireItem::SetActionScriptInputAware(bool value)
{
	return Hook::CallClassMethod<void*, FireItem*, bool>(0x7F1A90, this, value);
}

namespace Fire
{
	FireFunctor* MakeFunctor0String(FireFunctor* functor, FireItemComponent* component, tF0StringCallback* callback)
	{
		return *Hook::CallCdeclMethod<FireFunctor**, FireFunctor**, FireItemComponent*, tF0StringCallback*>(0x14D0750, &functor, component, callback);
	}
}