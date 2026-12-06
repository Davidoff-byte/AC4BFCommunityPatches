#pragma once

#include "Global.h"

class AbstractInventoryOwner
{
public:
	void __fastcall AddToInventory(int a2, int* inventoryItemSettingsHandle, char a3, char a4);
};