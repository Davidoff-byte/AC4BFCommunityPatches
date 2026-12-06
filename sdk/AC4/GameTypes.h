#pragma once

#include "CoreTypes.h"
#include "GameEnums.h"
#include "HookMath.h"

class VectorSpringDamper
{
public:
	HookMath::Vector4 m_pos;
	HookMath::Vector4 m_vel;
};

class VectorDoubleSpringDamper
{
public:
	VectorSpringDamper m_IntermediateSpringDamper;
	VectorSpringDamper m_FinalSpringDamper;
};

class FloatDoubleSpringDamper
{
public:
	HookMath::Vector4 m_Data;
};

class SmoothedGroundPlane
{
public:
	VectorDoubleSpringDamper m_NormalDamper;
	FloatDoubleSpringDamper m_VerticalReferencePositionDamper;
	HookMath::Vector4 m_ReferencePoint;
};

class WindForce
{
public:

	float m_Scale;
	bool m_Active;
	bool m_EntityWind;
	bool m_EntityWindExclusive;
	Handle m_Owner;
	ComponentCache m_WindComponentCache;
};

class CollisionReport
{
public:
	SmallArray<void> m_ContactPoints;
};

class GapInfo
{
public:
	HookMath::Vector4 m_HolePosition;
	HookMath::Vector4 m_EdgePosition;
	HookMath::Vector4 m_EdgeNormal;
	Handle m_Entity;
	float m_Depth;
	float m_Distance;
	GuidanceObjectSubType m_EdgeSubType;
	bool m_NoEdge;
	bool m_SlopeDetected;
	HookMath::Vector4 m_LastRayEndPosition;
	bool m_LastRayHitGround;
};

class JumpActionSequence
{
	float m_TimeScale;
	SmallArray<void*> m_Items;
	FreeStepEndPose m_EndPose;
};

class GameplaySurfaceNavType
{
	BYTE m_GameplaySurfaceNavType_Difficult : 1;
	BYTE m_GameplaySurfaceNavType_CrowdSpawn : 1;
	BYTE m_GameplaySurfaceNavType_NoNPCHorse : 1;
	BYTE m_GameplaySurfaceNavType_NoDynamicSpawn : 1;
	BYTE m_GameplaySurfaceNavType_FreeRunStarter : 1;
};
