#pragma once

#include "Global.h"
#include "Scimitar/Entity/Entity.h"

class ActionKit
{
public:
	int* vtable;
	int flags;
	int* ActionBlocks;
	WORD ActionBlocksCount1;
	WORD ActionBlocksCount2;
	int* DynamicActionBlocks;
	WORD DynamicActionBlocksCount1;
	WORD DynamicActionBlocksCount2;
	int* InitialAction;
	int* BodyPartTemplateHandle;
	int* AssociatedActionGroupHandle;
	int* AnimSetLayers;
	WORD AnimSetLayersCount1;
	WORD AnimSetLayersCount2;

public:
	int AddDynamicActionBlock(int* handlePtr);
	int StopAllSecondaryActions(bool clearActions);
	ActionKit* Duplicate();
};
