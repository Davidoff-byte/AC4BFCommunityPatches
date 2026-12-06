#include "AbstractInventoryOwner.h"

void __fastcall AbstractInventoryOwner::AddToInventory(int a2, int* inventoryItemSettingsHandle, char a3, char a4)
{
	Hook::CallClassMethod<void, AbstractInventoryOwner*, int, int*, char, char>(0x01B19C80, this, a2, inventoryItemSettingsHandle, a3, a4);
}