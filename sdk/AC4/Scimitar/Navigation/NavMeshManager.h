#pragma once
#include "..\..\Global.h"

class NavMeshManager;
class NavMesh;

enum NavMeshType
{
	NavMeshType_HumanGround = 0x0,
	NavMeshType_Water = 0x1,
	NavMeshType_AnimalGround = 0x2,
	NavMeshType_UnderwaterLayer = 0x3,
	NavMeshType_MAXTYPE = 0x4,
	NavMeshType_Invalid = 0x5,
};

class SpatialReferential
{
public:
	HookMath::Transform m_ReferentialMatrix;
	Handle m_ReferentialEntity;
	uint32_t m_UpdatedEngineFrame;
	bool m_IsValid;
};

class NavMeshRef
{
public:
	WORD m_ManagerIndex;
	BYTE m_NavMeshIndex;
};

class NavMeshTriangle
{
public:
	NavMesh* m_ParentMesh;
};

class NavLinkManager
{
public:
	NavMesh* m_ParentMesh;
	BigArray<WORD> m_OutgoingMetaLinks;
	BigArray<WORD> m_OutgoingMetaLinkEndIndexPerTriangle;
	BigArray<WORD> m_IncomingMetaLinkIndices;
	BigArray<BYTE> m_IncomingMetaLinkRelativeMgrIndices;
	BigArray<WORD> m_IncomingMetaLinkEndIndexPerTriangle;
};

class NavMesh
{
public:
	HookMath::Vector4 m_LocalBVMin;
	HookMath::Vector4 m_LocalBVMax;
	HookMath::Vector4 m_MoppOffsetAndScale;
	NavMeshManager* m_ParentManager;
	NavMeshType m_NavMeshType;
	BigArray<HookMath::Vector3> m_VertexList;
	BigArray<WORD> m_TriangleVertex;
	BigArray<WORD> m_TriangleNeighbors;
	BigArray<BYTE> m_GameplaySurfaceNavTypes;
	BigArray<BYTE> m_IsTriangleSubmerged;
	BigArray<WORD> m_AdjacentTriangleGroupIndices;
	SmallArray<WORD> m_ExternalNeighborOwners0;
	SmallArray<WORD> m_ExternalNeighborOwners1;
	SmallArray<WORD> m_ExternalNeighborOwners2;
	BigArray<BYTE> m_MoppCode;
	NavLinkManager m_NavLinkMgr;
	BigArray<NavMeshTriangle> m_Triangles;
	BigArray<void*> m_ExternalATG;
	SmallArray<void*> m_ExternalNeighbors0;
	SmallArray<void*> m_ExternalNeighbors1;
	SmallArray<void*> m_ExternalNeighbors2;
	SmallArray<void*> m_NavZoneData;
	BigArray<BYTE> m_RuntimeTriangleData;
	void* m_MoppShape;
	NavMeshRef m_CachedRef;
};

class NavMeshManager : public ObjectAllocator
{
public:
	Handle m_ParentWorld;
	SmallArray<void*> m_LinkedEntitiesData;
	SmallArray<NavMesh> m_NavigationMeshes;
	SmallArray<void*> m_MetaLinks;
	SmallArray<void*> m_MultiStates;
	BoundingVolume m_AABV;
	WORD m_Index;
	SpatialReferential m_SpatialReferential;
	void* m_NavInfoManagerCache;
};