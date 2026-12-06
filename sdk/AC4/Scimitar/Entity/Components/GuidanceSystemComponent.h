#pragma once

#include "..\..\..\Global.h"
#include "Component.h"

class EdgeFilter
{
public:
	class FilterFlags
	{
	public:
		BYTE m_EdgeWallWall : 1;
		BYTE m_EdgeWallGround : 1;
		BYTE m_EdgeWallCeiling : 1;
		BYTE m_EdgeWallVoid : 1;
		BYTE m_EdgeGroundCeiling : 1;
		BYTE m_EdgeGroundVoid : 1;
		BYTE m_EdgeCeilingVoid : 1;
	};

	float m_SlopeCosAngle;
	float m_WallAngle;
	float m_MinZDiffAngle;
	FilterFlags m_Filter;
};

class PartNode
{
public:
	class PackingFlags
	{
	public:
		BYTE m_NodeType : 2;
	};

	float m_Middle;
	WORD m_Index0;
	WORD m_Index1;
	PackingFlags m_Packing;
};

class Partitioner
{
public:
	SmallArray<WORD> m_LeafsIndex;
	HookMath::Vector3 m_Min;
	HookMath::Vector3 m_Max;
	SmallArray<PartNode> m_ListNodes;
	WORD m_RootIndex;
};

class GuidanceObject
{
public:
	class Flags
	{
	public:
		uint32_t m_Valid : 1;
		uint32_t m_SubType : 5;
		uint32_t m_Index0 : 13;
		uint32_t m_Index1 : 13;
	};

	class CompressedNormal
	{
	public:
		int w : 2;
		int z : 10;
		int y : 10;
		int x : 10;
	};

	Flags m_Flags;
	CompressedNormal m_Normal0;
	CompressedNormal m_Normal1;

	inline GuidanceObjectSubType GetType()
	{
		return (GuidanceObjectSubType)m_Flags.m_SubType;
	}

	HookMath::Vector4* GetNormal0(HookMath::Vector4* output);
	HookMath::Vector4* GetNormal1(HookMath::Vector4* output);
};

class GuidanceSystemComponent : public Component
{
public:
	SmallArray<WORD> m_CompressPoints;
	SmallArray<GuidanceObject> m_GuidanceObjects;
	EdgeFilter m_EdgeFilter;
	WORD m_FirstParallelIndex;
	bool m_Dynamic;

	inline static ClassDescriptor* GetStaticClassDescriptor()
	{
		return Hook::CallCdeclMethod<ClassDescriptor*>(0x45B9D0);
	}
};

class GuidanceSystem : public GuidanceSystemComponent
{
public:
	Partitioner* m_Partitioner;
	bool m_IsOmniDirectionalGuidance;

	inline static ClassDescriptor* GetStaticClassDescriptor()
	{
		return Hook::CallCdeclMethod<ClassDescriptor*>(0x507910);
	}
};