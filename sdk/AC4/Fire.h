#pragma once

#include "Global.h"

class FireItem;
class FireItemComponent;

class ActionScriptBridge
{
public:
	void* vtbl;
};

class FireViewportSettings
{
	unsigned int m_MinVertexCountPerCache;
	unsigned int m_MaxVertexCountPerCache;
	WORD m_OriginX;
	WORD m_OriginY;
	bool m_IsFullScreen;
	bool m_EnableTexturedQuadAA;
	bool m_EnableSolidColorQuadAA;
	bool m_EnableShapeAA;
	bool m_EnableVertexCache;
	bool m_EnableAdvanceIfInvisible;
	bool m_RenderedIn3D;
	bool m_RenderedOffscreen;
};

class FirePlayer : public Object
{
	void* m_Unk00;
	FireItem* m_FireItem;
	char* m_Description;
};

class FireItemBase : public ManagedObject
{
public:
	enum ShowState
	{
		ShowState_Uninitialized = 0x0,
		ShowState_Hidden = 0x1,
		ShowState_Showing = 0x2,
		ShowState_Shown = 0x3,
		ShowState_Hiding = 0x4,
		ShowState_Loading = 0x5,
		ShowState_Loaded = 0x6,
		ShowState_Unloading = 0x7,
		ShowState_Unloaded = 0x8,
	};

	ShowState m_ShowState;
	SmallArray<FireItemComponent> m_FireItemComponents;
	Reference m_Data;
	void* m_UIWorldComponent;
	LString m_FlashUniqueID;
	bool m_HideDuringNextUpdate;
	bool m_TransitionSupport;
};

class FireItem : public FireItemBase, public ActionScriptBridge
{
public:
	class DebugDisplayFlags
	{
	public:
		unsigned __int8 m_DisplayProfiling : 1;
		unsigned __int8 m_DisplayMemoryStats : 1;
	};

	EventListener m_EventListener;
	FireViewportSettings m_Viewport;
	DebugDisplayFlags m_DebugDisplayFlags;
	AdaptiveLock m_FirePlayerLock;
	FirePlayer* m_FirePlayer;
	bool m_SendTickEvent;
	bool m_ForceAdvance;
	bool m_SuspendAndHide;
	bool m_LoadMovieOnInit;
	BYTE m_Priority;
	SmallArray<void*> m_DelayedCallbacks;
	char m_FireASBHelper[28];
	char m_ASBHelperMap[28];
	bool m_SimulatePadWithStick[2];
	bool m_ActionScriptInputAware;
	bool m_IsInTickScope;
	SmallArray<void*> m_FireLoadOnDemandEntries;
	char m_LoadOnDemandFunctor[16];

	void* SetActionScriptInputAware(bool value);
};

class FireItemComponent : public FireItemBase
{
public:
	Handle m_ExtraData;
	FireItem* m_FireItem;
	SmallArray<void*> m_DelayedEvents;
};

class FireFunctor
{
public:
	char functor[128];
};

namespace Fire
{
	struct sString {
	};

	typedef sString* (__fastcall tF0StringCallback)(FireItemComponent*, sString*);
	typedef void (__fastcall tF1Callback)(FireItemComponent*, sString*);

	FireFunctor* MakeFunctor0String(FireFunctor* functor, FireItemComponent* component, tF0StringCallback* callback);
}