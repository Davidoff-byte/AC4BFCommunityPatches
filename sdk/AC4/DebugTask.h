#pragma once

#include "Global.h"
#include "Scimitar/Entity/AI/AIEntityHelper.h"
#include "PadManager.h"
#include "Time.h"
#include "Log.h"

enum GhostModeShortcutInfo
{
	GhostModeShortcut_Invalid = 0xFFFFFFFF,
	GhostModeShortcut_AppendToDisplayString = 0x0,
	GhostModeShortcut_Start = 0x1,
	GhostModeShortcut_Repeat = 0x2,
	GhostModeShortcut_Finish = 0x3,
	GhostModeShortcut_Count = 0x4,
};

class DebugShortcut
{
public:
	Timer m_RepeatTimer;
	float m_RepeatTime;
	void (*__ptr32 m_CallbackFunction)(GhostModeShortcutInfo, void*, char**);
	int m_NumButtons;
	Pad::PadButton m_ComboButtons[3];
	String m_DisplayString;
	GhostModeShortcutInfo m_CurrentStep;
	void* m_DataPtr;
	bool m_ExclusiveThreaded;
	bool m_IsActivatingCheat;
};

class DebugTask
{
public:
	uint32_t vtable;
	char padding[0x794];
	SmallArray<SmallArray<DebugShortcut*>> m_DebugShortcuts;
	ComponentCache m_BhvAssassinCache;
	Timer m_NukeDistance;
	bool m_HudHidden;
	bool m_TeleportMode;
	int m_DisplayOffset;
	int m_DebugPageIndex;
	Timer m_DebugPageIndexTimer;
	bool m_Display_CheatCodes;
	bool m_Display_CollideWithZones;
	bool m_Display_MaxRank;
	bool m_UpdateWhenExclusive;
	bool m_SpeedUpdated;

	int __fastcall Enter();
	void __fastcall Exit();
	bool __fastcall SwitchToGameMode();
	int __fastcall GetBhvAssassin();
	int __fastcall UpdateSingleThreaded();
	int __fastcall Nuke();
	void __fastcall ToggleInfiniteBreathMode();
	void __fastcall ToggleGodMode();
	void __fastcall ToggleInvisible();
	void __fastcall UpdateBeaufortScale(float scale);
	int* __fastcall ShowSpeedInfo();
	void __fastcall ChangeDebugDudeType();
	void __fastcall SpawnFollowDude();
	void __fastcall SpawnRedballDude();
	void __fastcall SpawnFightDude();
	void __fastcall SpawnStillDude();
	void __fastcall SpawnShipDude();
	void __fastcall AddCrew();
	void __fastcall RemoveCrew();
};