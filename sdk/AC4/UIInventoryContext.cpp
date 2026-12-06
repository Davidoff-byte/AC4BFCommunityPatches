#include "UIInventoryContext.h"

int __fastcall UIInventoryContext::Find(int category)
{
	return Hook::CallClassMethod<int, UIInventoryContext*, int>(0x01B0C1B0, this, category);
}