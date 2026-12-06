#pragma once

#include "../Global.h"
#include "Entity/Entity.h"

class EntityBuilder
{
public:
	void* vtable;

	void* BuildEntityWithSelector(Entity** entity, void* selector);
};

