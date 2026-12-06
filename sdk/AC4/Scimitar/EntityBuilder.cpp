#include "EntityBuilder.h"

void* EntityBuilder::BuildEntityWithSelector(Entity** entity, void* selector)
{
	return Hook::CallClassMethod<void*, EntityBuilder*, Entity**, void*>(0x5FAC00, this, entity, selector);
}