#pragma once

#include "..\..\..\Global.h"
#include "BoneModifier.h"

class BoneModifier;

class Bone : public Object
{
	enum BoneMirroringType
	{
		BONEMIRRORING_NONE = 0x0,
		BONEMIRRORING_WORLD_TO_WORLD = 0x1,
		BONEMIRRORING_WORLD_TO_PELVIS = 0x2,
		BONEMIRRORING_PELVIS_TO_PELVIS = 0x3,
		BONEMIRRORING_PELVIS_TO_BIPED = 0x4,
		BONEMIRRORING_BIPED_TO_BIPED = 0x5,
		BONEMIRRORING_WEAPONREF = 0x6,
		BONEMIRRORING_HIDDENBLADE = 0x7,
		BONEMIRRORING_COUNT = 0x8,
	};

	enum WrinkleCategory
	{
		Translation = 0x0,
		AxisMagnitude = 0x1,
		RotationDifference_Expensive = 0x2,
		RotationYaw = 0x3,
		RotationPitch = 0x4,
		RotationRoll = 0x5,
		Debug = 0x6,
		None_1 = 0x7,
	};

public:
	HookMath::Vector4 m_GlobalPosition;
	HookMath::Quaternion m_GlobalRotation;
	HookMath::Vector4 m_LocalPosition;
	HookMath::Quaternion m_LocalRotation;
	unsigned int m_BoneID;
	Bone* m_FatherBone;
	Bone* m_MirrorBone;
	Bone::BoneMirroringType m_MirroringType;
	SmallArray<BoneModifier*> m_Modifiers;
	Bone::WrinkleCategory m_WrinkleCategory;
	float m_WrinkleFactor;
	WORD m_Flags;
	BYTE m_SolvingPriority;

	inline static ClassDescriptor* GetStaticClassDescriptor()
	{
		return Hook::CallCdeclMethod<ClassDescriptor*>(0x0061F250);
	}
};
