#pragma once

#include "..\..\..\Global.h"
#include "..\..\..\HookMath.h"
#include "..\Skeleton\BoneHandle.h"

class LiteRagdollCapsule
{
public:
	HookMath::Transform m_LocalMatrix;
	unsigned int m_BoneID;
	float m_Height;
	float m_Radius;
	WORD m_GroupFlags;
};

class LiteRagdollCapsuleInstance
{
public:
	HookMath::Vector4 m_GlobalEnd1;
	HookMath::Vector4 m_GlobalEnd2;
	LiteRagdollCapsule* m_Capsule;
	BoneHandle m_BoneInstance;
};

class LiteRagdollCapsulePreviousPosition
{
public:
	HookMath::Vector4 m_GlobalEnd1;
	HookMath::Vector4 m_GlobalEnd2;
};
