#pragma once

#include <AC4/CustomClasses.h>
#include <AC4/Scimitar/Entity/Skeleton/Bone.h>
#include <AC4/Scimitar/Entity/Skeleton/BoneHandle.h>

#include <Windows.h>
#include <cstdint>
#include <new>

namespace BoneModifiers
{
	constexpr unsigned int BoneModifierClassID = 0x8A901914;
	constexpr int BoneModifierVTableSize = 12;
	constexpr uintptr_t BoneModifierVTableAddr = 0x1E5A800;
	constexpr uintptr_t BoneModifierInitAddr = 0x634DC0;

	constexpr float Epsilon = 0.0005f;
	constexpr float HalfPi = 1.5707964f;
	constexpr float ReferenceFrameRate = 30.0f;

	using Matrix44 = BaseTypes::Matrix44;
	using HookMath::PosQuat;
	using HookMath::Dot;
	using HookMath::Cross;
	using HookMath::Length;
	using HookMath::Normalize;
	using HookMath::Negate;
	using HookMath::Copy3;
	using HookMath::QuatMultiply;
	using HookMath::QuatFromAxisAngle;
	using HookMath::QuatRotate;
	using HookMath::QuatInverseRotate;
	using HookMath::QuatNormalize;
	using HookMath::QuatDot;
	using HookMath::QuatSlerp;
	using HookMath::QuatFromBasis;
	using HookMath::QuatFromTo;
	using HookMath::QuatToAngles;
	using HookMath::QuatFromAngles;
	using HookMath::MatrixTransformPoint;
	using HookMath::MatrixTransformVector;
	using HookMath::MatrixInverseRotate;
	using HookMath::MatrixAffineInverse;

	struct BoneModifierData
	{
		uintptr_t* VTable;
		void* Owner;
		float BlendWeight;
		BoneHandle OwnerInstance;
		// bit 0 enabled, bit 1 UseModifiedBoneMatrix
		BYTE Flags;
		BYTE Pad[3];
	};

	struct ModifierClass
	{
		ClassDescriptor Descriptor = {};
		uintptr_t* VTable = nullptr;
	};

	void GetFatherEntitySpaceTransform(BoneHandle* handle, SkeletonComponent* skeletonComponent, PosQuat* transform);
	void ApplyEntitySpaceTransform(BoneModifierData* modifier, SkeletonComponent* skeletonComponent, PosQuat* transform);

	void GetFatherGlobalMatrix(BoneHandle* handle, Matrix44* matrix);
	void GetLocalTransform(BoneHandle* handle, SkeletonComponent* skeletonComponent, PosQuat* local);
	void ApplyLocalTransform(BoneModifierData* modifier, SkeletonComponent* skeletonComponent, PosQuat* local);

	void ReadBonePointer(FastLoadSerializer* serializer, void** field);
	void CopyBonePointer(void** destination, void* source);
	void* DuplicateObject(ModifierClass* modifierClass, void* to);

	void ConstructBase(void* memory, ModifierClass* modifierClass, size_t size);
	void FastLoadBase(BoneModifierData* modifier, FastLoadSerializer* serializer);
	void DuplicateBase(BoneModifierData* source, BoneModifierData* copy, int mode);
	void InitBase(BoneModifierData* modifier, SkeletonComponent* skeletonComponent);
	void* DestroyBase(BoneModifierData* modifier, char flags);

	void RegisterModifier(ModifierClass* modifierClass, const char* className, int classSize, inplaceConstructorMemberPtr constructor, uintptr_t destructor, uintptr_t fastLoad, uintptr_t duplicate, uintptr_t getClassDescriptor, uintptr_t init, uintptr_t update);

	float StepDamping(float perStep, float dt);

	void RegisterBasicModifiers();
	void RegisterPendulumModifier();
	void RegisterPoseModifiers();
	void RegisterDynamicModifiers();
}
