#pragma once

#include "..\..\..\Global.h"
#include "Bone.h"
#include "BoneHandle.h"
#include "..\LiteRagdoll\LiteRagdoll.h"

class Bone;
class BoneModifier;
class BallJointChain;
class BallJointBoneModifier;
class LiteRagdollInstance;

class BallJointChain : public Object
{
public:
	class MemberData
	{
	public:
		bool m_Updated;
		bool m_FirstUpate;
		bool m_LastTeleported;
		HookMath::Vector4 m_LastVDt;
		HookMath::PosQuat m_LastFatherPosQuat;
	};

	SmallArray<BallJointBoneModifier*> m_BallJointChain;
	LiteRagdollInstance* m_LiteRagdollInstance;
	BallJointChain::MemberData m_MemberData;
	float m_DistanceToBlendInitPoseMassFactor;

	inline static ClassDescriptor* GetStaticClassDescriptor()
	{
		return Hook::CallCdeclMethod<ClassDescriptor*>(0x006DD130);
	}
};

class BoneModifier : public Object
{
public:
	Bone* m_Owner;
	float m_BlendWeight;
	BoneHandle m_OwnerInstance;
	BYTE m_Flags;

	inline static ClassDescriptor* GetStaticClassDescriptor()
	{
		return Hook::CallCdeclMethod<ClassDescriptor*>(0x00634D40);
	}
};

class BallJointBoneModifier : public BoneModifier
{
public:
	enum GravityMode
	{
		GlobalGravity = 0x0,
		LocalGravity = 0x1,
		GlobalOwnGravity = 0x2,
		LocalOwnGravity = 0x3,
	};

	class MemberData
	{
		HookMath::Vector4 m_CurrentPos;
		HookMath::Vector4 m_LastPos;
		HookMath::Vector4 m_MassPos[2];
		HookMath::Quaternion m_GlobalFatherRotation;
		HookMath::Quaternion m_LocalDefaultRotation;
		HookMath::Quaternion m_PhysicLocalRotation;
		bool m_Initialized;
	};

	HookMath::Vector4 m_OwnGravity;
	float m_Mass;
	float m_CollisionRadius;
	float m_ConstraintAngle;
	float m_ConstraintScaleY;
	float m_ConstraintScaleZ;
	float m_MechanicalFriction;
	float m_AirFriction;
	float m_WindScale;
	float m_WindRandomFactor;
	BallJointBoneModifier::GravityMode m_GravityMode;
	float m_LocalYawOft;
	float m_LocalPitchOft;
	float m_LocalRollOft;
	BallJointChain* m_Chain;
	Reference m_CommonData;
	BallJointBoneModifier::MemberData m_MemberData;
	float m_Length;

	inline static ClassDescriptor* GetStaticClassDescriptor()
	{
		return Hook::CallCdeclMethod<ClassDescriptor*>(0x006DD120);
	}
};
