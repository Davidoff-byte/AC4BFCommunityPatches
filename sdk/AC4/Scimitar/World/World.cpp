#include "World.h"

void World::LoadWorldAsync(uint64_t worldID, bool pauseAfterLoad, int callback, int numberOfFramesToDelay, uint64_t portalID, bool merge)
{
	return Hook::CallCdeclMethod<void, uint64_t, bool, int, int, uint64_t, bool>(0x0055C570, worldID, pauseAfterLoad, callback, numberOfFramesToDelay, portalID, merge);
}

char* World::GetWorldAlternateSourcePrefixName(uint64_t worldID)
{
	return Hook::CallCdeclMethod<char*, uint64_t>(0x718820, worldID);
}

int World::AddEntity(int entity)
{
	return Hook::CallClassMethod<int, World*, int>(0x0070E860, this, entity);
}

WorldComponent* World::GetWorldComponentByType(ClassDescriptor* classDescriptor)
{
	return Hook::CallClassMethod<WorldComponent*, World*, ClassDescriptor*>(0x00718B20, this, classDescriptor);
}

int World::GetHandle()
{
	HandleManager* handleManager = HandleManager::GetInstance();

	if (!handleManager)
	{
		return NULL;
	}

	uint64_t id = ((ManagedObject*)this)->GetObjectID();

	return handleManager->FindContainerNoLock(id, 0);
}

void World::SetSlowdownFactor(float factor)
{
	return Hook::CallClassMethod<void, World*, float>(0x711770, this, factor);
}

FightManager* World::GetFightManagerComponent()
{
	return (FightManager*)GetWorldComponentByType(Global::ClassManager::GetClassByName("FightManagerv2"));
}

NavigationManager* World::GetNavigationManagerComponent()
{
	return (NavigationManager*)GetWorldComponentByType(Global::ClassManager::GetClassByName("NavigationManager"));
}

GameplayCoordinatorWorldComponent* World::GetGameplayCoordinatorWorldComponent()
{
	return (GameplayCoordinatorWorldComponent*)GetWorldComponentByType(Global::ClassManager::GetClassByName("GameplayCoordinatorWorldComponent"));
}

void World::Pause(bool pause)
{
	if (pause)
	{
		PauseWorld(false);
	}
	else
	{
		UnpauseWorld();
	}
}

void World::PauseWorld(bool forMenu)
{
	return Hook::CallClassMethod<void, World*, bool>(0x70E930, this, forMenu);
}

void World::UnpauseWorld()
{
	return Hook::CallClassMethod<void, World*>(0x70E960, this);
}