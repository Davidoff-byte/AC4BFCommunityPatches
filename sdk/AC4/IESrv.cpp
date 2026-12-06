#include "IESrv.h"

namespace IESrvInventoryAccess
{
	int __fastcall MethodAddToInventory(int* EntityAI, int a1, int inventoryItemSettingsHandlePtr, int a2, int a3, int a4)
	{
		return Hook::CallClassMethod<int, int*, int, int, int, int, int>(0x019DB2C0, EntityAI, a1, inventoryItemSettingsHandlePtr, a2, a3, a4);
	}
}