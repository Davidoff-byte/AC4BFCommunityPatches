#include "DebugTask.h"

int __fastcall DebugTask::Enter()
{
	return Hook::CallClassMethod<int, DebugTask*>(0x013CB6A0, this);
}

void __fastcall DebugTask::Exit()
{
	return Hook::CallClassMethod<void, DebugTask*>(0x013CB770, this);
}

bool __fastcall DebugTask::SwitchToGameMode()
{
	return Hook::CallClassMethod<bool, DebugTask*>(0x0138E7A0, this);
}

int __fastcall DebugTask::GetBhvAssassin()
{
	return Hook::CallClassMethod<int, DebugTask*>(0x013B78C0, this);
}

int __fastcall DebugTask::UpdateSingleThreaded()
{
	return Hook::CallClassMethod<int, DebugTask*>(0x013C87E0, this);
}

int __fastcall DebugTask::Nuke()
{
	return Hook::CallCdeclMethod<int, int, DebugTask*, int>(0x013C8650, 2, this, 1);
}

void __fastcall DebugTask::ToggleInfiniteBreathMode()
{
	unsigned int i = 0;
	unsigned int* j = &i;

	Hook::CallCdeclMethod<void, int, DebugTask*, unsigned int*>(0x013BFED0, 1, this, j);
	Log::WriteLog("Infinite Breath Mode:%s", (const char*)i);
}

void __fastcall DebugTask::ToggleGodMode()
{
	unsigned int i = 0;
	unsigned int* j = &i;

	Hook::CallCdeclMethod<void, int, DebugTask*, unsigned int*>(0x013CB5B0, 1, this, j);
	Hook::CallCdeclMethod<void, int, DebugTask*, unsigned int*>(0x013CB5B0, 0, this, j);

	Log::WriteLog("God Mode:%s", (const char*)i);
}

void __fastcall DebugTask::ToggleInvisible()
{
	unsigned int i = 0;
	unsigned int* j = &i;

	Hook::CallCdeclMethod<void, int, DebugTask*, unsigned int*>(0x013C8730, 1, this, j);
	Hook::CallCdeclMethod<void, int, DebugTask*, unsigned int*>(0x013C8730, 0, this, j);

	Log::WriteLog("Invisible:%s", (const char*)i);
}

void __fastcall DebugTask::UpdateBeaufortScale(float scale)
{
	unsigned int i = 0;
	unsigned int* j = &i;

	Hook::CallCdeclMethod<void, int, DebugTask*, unsigned int*, float>(0x013AA460, 1, this, j, scale);
	Hook::CallCdeclMethod<void, int, DebugTask*, unsigned int*, float>(0x013AA460, 0, this, j, scale);

	Log::WriteLog("Beaufort Scale:%s", (const char*)i);
}

int* __fastcall DebugTask::ShowSpeedInfo()
{
	return Hook::CallCdeclMethod<int*, int, DebugTask*>(0x01398A00, 1, this);
}

void __fastcall DebugTask::ChangeDebugDudeType()
{
	Hook::CallCdeclMethod<void, int, DebugTask*>(0x013A2260, 1, this);
}

void __fastcall DebugTask::SpawnFollowDude()
{
	Hook::CallCdeclMethod<void, int>(0x013BF9D0, 1);
}

void __fastcall DebugTask::SpawnRedballDude()
{
	Hook::CallCdeclMethod<void, int>(0x013BFAE0, 1);
}

void __fastcall DebugTask::SpawnFightDude()
{
	Hook::CallCdeclMethod<void, int>(0x013BFA00, 1);
}

void __fastcall DebugTask::SpawnStillDude()
{
	Hook::CallCdeclMethod<void, int>(0x013BFB10, 1);
}

void __fastcall DebugTask::SpawnShipDude()
{
	int i = 1;
	int* j = &i;

	Hook::CallCdeclMethod<void, int*, DebugTask*>(0x013BFA30, j, this);
}

void __fastcall DebugTask::AddCrew()
{
	Hook::CallCdeclMethod<void, int>(0x013C08A0, 1);
}

void __fastcall DebugTask::RemoveCrew()
{
	Hook::CallCdeclMethod<void, int>(0x013C08D0, 1);
}