#pragma once

#include "..\..\Global.h"
#include "..\Entity\Entity.h"
#include "..\..\AbstractGameplayCoordinator.h"
#include "..\Navigation\NavFlowManager.h"
#include "..\Navigation\NavInfoManager.h"
#include "World.h"

class World;

class WorldComponent : public ManagedObject
{
public:
	World* m_Owner;
	bool m_WasSetBySubWorld;
};

class MandatoryWorldComponent : public WorldComponent
{
public:

};

class AbstractGameplayCoordinatorWorldComponent : public WorldComponent
{
public:
	char padding_0000[100];
	AbstractGameplayCoordinator* m_Coordinator;
};

class GameplayCoordinatorWorldComponent : public AbstractGameplayCoordinatorWorldComponent
{
public:

};

class FightManager : public WorldComponent
{
public:
	Entity* GetTarget(Entity* entity);
};

class NavigationManager : public MandatoryWorldComponent
{
public:
	SmallArray<Handle> m_MetalinkCongestionNPCs;
	SmallArray<void*> m_Combinations;
	void* m_AvoidanceSystem;
	Timer m_MetalinkCongestionTestTimer;
	AdaptiveLock m_Lock;
	NavFlowManager m_NavFlowManager;
	NavInfoManager m_NavInfoManager;
};