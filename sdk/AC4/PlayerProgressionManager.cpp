#include "PlayerProgressionManager.h"
#include "Scimitar/Entity/Entity.h"
#include "Scimitar/World/World.h"

void PlayerProgressionManager::RespawnPlayerInternal(int world, bool needFadeFX, int columnTags)
{
	Hook::CallStdMethod<void, int, bool, int>(0x012F2D30, world, needFadeFX, columnTags);
}

void PlayerProgressionManager::RespawnPlayer(bool needFadeFX, int columnTags)
{
	// Player::GetPlayer() of the tweaker, inlined to not depend on the Player feature
	World* world = World::GetCurrentWorld();

	if (!world)
	{
		return;
	}

	Entity* player = Hook::CallClassMethod<Entity*, World*>(0x0070E810, world);

	if (!player)
	{
		return;
	}

	Hook::CallStdMethod<void, void*, bool, int>(0x012F2D30, player->m_AssociatedWorld, needFadeFX, columnTags);
}