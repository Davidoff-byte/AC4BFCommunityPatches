#pragma once

#include "Global.h"
#include "ACHook.h"

class DisplayOptions
{
public:
};

class ViewSurface
{
public:
	void* vftable;
	Rect m_SurfaceArea;
	SmallArray<void*> m_Unk00;
	SmallArray<void*> m_Views;
	SmallArray<void*> m_Consoles;
	uint32_t m_NumSplitsX;
	uint32_t m_NumSplitsY;
	uint32_t m_NumSplitscreenViews;
	char padding_0000[8];
	DisplayOptions m_DisplayOptions;

	static ViewSurface* GetInstance()
	{
		return *(ViewSurface**)(GameModuleBase + 0x26BE4C8);
	}
};