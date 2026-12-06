#include "WorldComponent.h"

Entity* FightManager::GetTarget(Entity* entity)
{
	return Hook::CallClassMethod<Entity*, FightManager*, Entity*>(0x015E5020, this, entity);
}