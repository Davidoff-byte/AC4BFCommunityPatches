#pragma once

#include "..\..\..\Global.h"
#include "..\Entity.h"
#include "Component.h"
#include "..\Skeleton\BoneHandle.h"
#include "..\Skeleton\BoneModifier.h"

class BoneModifier;
class BallJointChain;
class SkeletonComponent;

class LookAtSolver
{
public:
	void LookAtSomething(HookMath::Vector4* lookAtPoint, LookAtRoot root);
};

class IKSolver
{
	enum IKSolvedBodyParts
	{
		IKSolveBodyPart_BodyPull = 0x1,
		IKSolveBodyPart_Contact = 0x2,
		IKSolveBodyPart_ContactApprox = 0x4,
		IKSolveBodyPart_LeftShoulder = 0x8,
		IKSolveBodyPart_RightShoulder = 0x10,
		IKSolveBodyPart_LeftArm = 0x20,
		IKSolveBodyPart_RightArm = 0x40,
		IKSolveBodyPart_LeftLeg = 0x80,
		IKSolveBodyPart_RightLeg = 0x100,
		IKSolveBodyPart_LeftHand = 0x200,
		IKSolveBodyPart_RightHand = 0x400,
		IKSolveBodyPart_LeftFoot = 0x800,
		IKSolveBodyPart_RightFoot = 0x1000,
		IKSolveBodyPart_Head = 0x2000,
		IKSolveBodyPart_Spine = 0x4000,
		IKSolveBodyPart_AllParts = 0x7FF8,
		IKSolveBodyPart_UpperBody = 0x6678,
		IKSolveBodyPart_UpperBodyPull = 0x6679,
		IKSolveBodyPartAll = 0x7FFF,
		IKSolveBodyPartAllNoContact = 0x7FF9,
		IKSolveBodyPartDefault = 0x61F8,
	};


public:
	bool m_Bypassed;
	void* m_IKData;
	SkeletonComponent* m_SkeletonComponent;
	float m_ReachThreshold;
	IKSolvedBodyParts m_SolvingSteps;
	void* m_hikCharacterState;
	void* m_hikEffectorSetState;
	void* m_hikPropertyState;
	void* m_hikDataDescription;
	WORD m_DataDescriptionIndexSize;
};

class BVSolver
{
public:
	bool m_BVStored;
	SkeletonComponent* m_SkeletonComponent;
	float m_BVBufferSize;
	SmallArray<BoneHandle> m_ExtentBones;
	HookMath::Vector4 m_OrigBVLocalMin;
	HookMath::Vector4 m_OrigBVLocalMax;
};

class Tweener
{
public:
	void* m_Data;
	SkeletonComponent* m_SkeletonComponent;
};

class SkeletonPoseBlender
{
	class BlendPoseValue
	{
	public:
		float m_Value;
		float m_BaseValue;
		int m_BlendMode : 2;
		int m_BaseMode : 2;
	};


public:
	SkeletonComponent* m_SkeletonComponent;
	void* m_Skeleton;
	void* m_SkeletonPoseGroup;
	BYTE m_BodyPartIndex;
	LODLevel m_LODLevel;
	SmallArray<BYTE> m_SkeletonToComponentBoneMapping;
	SmallArray<BlendPoseValue> m_BlendPoseValues;
};

class SkeletonComponent : public Component
{
public:
	class Flags
	{
	public:
		WORD m_ValidLODLevel : 3;
		WORD m_StoredLODLevel : 3;
		WORD m_ResolveLODLevel : 3;
		WORD m_EnableDisplacement : 1;
		WORD m_DynamicBV : 1;
		WORD m_EnableProceduralBones : 1;
		WORD m_Downgraded : 1;
	};

	class MemberData
	{
	public:
		float m_ReferenceRotationDelay;
		float m_ReferenceRotationDelayTimer;
		HookMath::Vector4 m_ReferenceOffsetStart;
		HookMath::Vector4 m_ReferenceOffsetEnd;
		float m_ReferenceOffsetTimeToReach;
		float m_ReferenceOffsetTimeToReachTimer;
		bool m_ReferenceOffsetActive;
		HookMath::PosQuat m_Owner_GlobalPosQuat_AtUpdate;
		float m_TargetReferenceAdditionalVerticalOffset;
		float m_ReferenceAdditionalVerticalOffset;
		float m_ReferenceAdditionalVerticalOffsetChangeSpeed;
	};

	class SpuExternDataForUpdateJob
	{
	public:
		SkeletonComponent* m_pPrevSkeletonComponent;
		unsigned int m_pBIPEDBONE_SPINES_BoneIndex[3];
		unsigned int m_pSpineFather_BoneIndex[3];
	};

	class BoneChildEntity
	{
	public:
		BYTE m_BoneIndex;
		Handle m_Child;
	};

	HookMath::Vector4 m_WindForceValue;
	Reference m_MainSkeleton;
	SmallArray<Reference*> m_AddonSkeletons;
	Reference m_ExpressionPack;
	int m_CurrentActiveExpressionID;
	float m_CurrentExpressionIntensity;
	int m_SkeletonDescKey;
	int m_BoneLODKey;
	Reference m_LookAtDataGeneralDefault;
	void* m_LookAtData;
	void* m_IKGround;
	void* m_BipedFootIK2;
	void* m_MotionSmoother;
	Handle m_SkeletonComponentHandleCache;
	SmallArray<BallJointChain*> m_BallJointChains;
	SmallArray<SkeletonPoseBlender> m_PoseBlenders;
	SmallArray<BoneHandle> m_BoneInstances;
	SmallArray<BoneHandle> m_WrinkleBoneInstances;
	WindForce m_WindForce;
	SkeletonComponent::Flags m_SkeletonComponentFlags;
	SkeletonComponent::MemberData m_MemberData;
	float m_DisplacementScaleFromAI;
	AdaptiveLock m_Lock;
	bool m_Animating;
	Entity* m_RefEntity;
	void* m_SkeletonDescriptor;
	float m_EntityScale;
	void* m_DefaultState;
	void* m_LocalState;
	void* m_GlobalState;
	void* m_GlobalStates[2];
	void* m_UserStatePool;
	HookMath::PosQuat m_ComputedDisplacement;
	float m_StrafingAngleOnDisplacement;
	ComponentCache m_CharacterComponentCache;
	HookMath::PosQuat m_ReferenceRotationDelayStartQuat;
	SmallArray<BoneModifier*> m_BoneModifierCaches[6];
	void* m_LocalIKBoneIDMapping;
	IKSolver m_IKSolver;
	LookAtSolver* m_LookAtSolver;
	BVSolver m_BVSolver;
	Tweener m_Tweener;
	void* m_ExpressionSolver;
	float m_DampSpeed;
	float m_RefZDamping;
	SmoothedGroundPlane m_HeightSmoothingGroundPlane;
	float m_HeightSmoothingOffset;
	unsigned int m_GlobalStateSwapFrame;
	SmallArray<SkeletonComponent::BoneChildEntity> m_BoneChildEntities;
	HookMath::Transform m_DisplacementOrigin;
	float m_IKIntensity;
	unsigned int* m_LODMapping;
	SkeletonComponent::SpuExternDataForUpdateJob m_SpuExternDataForUpdateJob;
	BYTE m_InteractionsRefCount;
	BYTE m_UseDisplacementOrigin : 1;
	BYTE m_DisableLOD : 1;
	BYTE m_Initialized : 1;
	BYTE m_IsInPostUpdateStage1 : 1;
	BYTE m_IsInPostUpdateStage3 : 1;
	BYTE m_BoneHierarchyDirty : 1;
	BYTE m_BoneChildEntitiesDirty : 1;
	BYTE m_DampReferenceEnable : 1;
	BYTE m_ActivateDampReference : 1;
	BYTE m_CurrentlyDampingHips : 1;
	BYTE m_HasBeenTeleported : 1;
	BYTE m_ScaleDisplacement : 1;
	BYTE m_KeepTorsoUpBeforeHierarchy : 1;
	BYTE m_KeepTorsoUpAfterHierarchy : 1;
	BYTE m_CallUpdateIKStepInternalInUpdateIKStep2 : 1;
	BYTE m_HeadPoseBlenderIndex : 4;
	void* m_IKLegsQuadruped;
	void* m_SkeletonPostUpdateJob;
	bool m_AddedToWorldSpuPostUpdate;

	inline static ClassDescriptor* GetStaticClassDescriptor()
	{
		return Hook::CallCdeclMethod<ClassDescriptor*>(0x00423310);
	}

	BoneHandle* GetBoneByID(unsigned int BoneID);
	unsigned int GetBoneID(int boneIndex);
	int GetBoneCount();
	bool GetBonePosition(unsigned int BoneID, bool isGlobal, HookMath::Vector4* output);
	bool GetBoneRotation(unsigned int BoneID, bool isGlobal, HookMath::Quaternion* output);
	void ResolveBoneHierarchy(bool resolveBoneChildEntities, bool isRecursive);
	void LookAtSomething(HookMath::Vector4* lookAtPoint, LookAtRoot root);

	inline int SetEnabled(bool enabled)
	{
		return Component::SetEnabled(enabled);
	}

	inline bool GetEnabled()
	{
		return (m_ObjectFlags & 0x4000000) != 0;
	}
};