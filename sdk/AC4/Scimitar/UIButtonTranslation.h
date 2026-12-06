#pragma once

#include "../Global.h"

class UIButtonTranslation : public Object
{
public:
	void* m_LogicalDefinitionList[33];
	SmallArray<void*> m_ButtonTranslations;
	SmallArray<void*> m_KeyboardButtonsDisplayInfo;
	SmallArray<void*> m_MouseButtonsDisplayInfo;
};