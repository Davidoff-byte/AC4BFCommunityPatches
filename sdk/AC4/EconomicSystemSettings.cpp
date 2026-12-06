#include "EconomicSystemSettings.h"

void __fastcall EconomicSystemSettings::GetInventoryItemSettingsFromRepositoryByCategory(int category, uint64_t* arrayPtr)
{
	Hook::CallClassMethod<void, EconomicSystemSettings*, int, uint64_t*>(0x01C2F520, this, category, arrayPtr);
}