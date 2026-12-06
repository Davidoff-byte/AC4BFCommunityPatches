#pragma once
#include "..\..\Global.h"
#include "NavMeshManager.h"

class NavInfoManager
{
public:
	SmallArray<Handle> m_NavZoneEntitiesToSync;
	SmallArray<void*> m_CombinationMultiStateToSync;
	void* m_World;
	BigArray<NavMeshManager*> m_StaticNavMeshManagers;
	BigArray<NavMeshManager*> m_MovingNavMeshManagers;
	SmallArray<void*> m_ReservedPositions;
	WORD m_NextMovingManagerIndex;
	AdaptiveLock m_Lock;
	WORD m_ManagerIndexRelativeTable[9];
	WORD m_GridSize;
	bool m_MustUpdateMultiState;
	void* m_MovingManagerAbsoluteIndexMap;
};