#pragma once

#include "..\..\..\Global.h"
#include "LiteRagdollCapsule.h"
#include "LiteRagdollExternalCapsule.h"
#include "..\Entity.h"
#include "..\Components\SkeletonComponent.h"

class SkeletonComponent;
class LiteRagdoll;
class LiteRagdollInstance;

class LiteRagdoll : public ManagedObject
{
public:
	SmallArray<LiteRagdollCapsule> m_Capsules;
	SmallArray<LiteRagdollExternalCapsule> m_ExternalCapsules;

	inline static ClassDescriptor* GetStaticClassDescriptor()
	{
		return Hook::CallCdeclMethod<ClassDescriptor*>(0x005082D0);
	}
};

class LiteRagdollInstance : public Object
{
public:
	Entity* m_Entity;
	SkeletonComponent* m_SkeletonComponent;
	LiteRagdoll* m_Ragdoll;
	SmallArray<LiteRagdollCapsuleInstance*> m_ExternalCapsuleInstances;
	SmallArray<LiteRagdollCapsuleInstance> m_CapsuleInstances;
	SmallArray<LiteRagdollCapsulePreviousPosition> m_CapsulePreviousPositions;
	bool m_InLiteRagdollCapsuleManager;
	int m_UpdatedExternalCapsulesFrameCount;

	inline static ClassDescriptor* GetStaticClassDescriptor()
	{
		return Hook::CallCdeclMethod<ClassDescriptor*>(0x005082F0);
	}
};
