#include "BoneModifiers.h"

#include <cmath>
#include <cstring>

namespace BoneModifiers
{
	namespace
	{
		constexpr uintptr_t BoneModifierConstructorAddr = 0x635DE0;
		constexpr uintptr_t BoneModifierDestructorAddr = 0x635E10;
		constexpr uintptr_t BoneModifierFastLoadAddr = 0x638F50;
		constexpr uintptr_t BoneModifierDuplicateAddr = 0x635E50;
		constexpr uintptr_t ApplyEntitySpaceTransformToBoneAddr = 0x63EAC0;

		// scimitar::ClassManager::DuplicateObject and ObjectPtr copy
		constexpr uintptr_t DuplicateObjectAddr = 0xA38120;
		constexpr uintptr_t ObjectPtrCopyAddr = 0xA2B6C0;

		constexpr uintptr_t ReadObjectPtrAddr = 0x9FDB00;
		constexpr uintptr_t BonePointerPropertyDescriptorAddr = 0x2780DDC;

	}

	void GetFatherEntitySpaceTransform(BoneHandle* handle, SkeletonComponent* skeletonComponent, PosQuat* transform)
	{
		BoneHandle father;
		handle->GetFather(&father);

		father.GetEntitySpaceTransform(skeletonComponent, &transform->m_Pos, &transform->m_Quat);
	}

	void ApplyEntitySpaceTransform(BoneModifierData* modifier, SkeletonComponent* skeletonComponent, PosQuat* transform)
	{
		Hook::CallClassMethod<void, BoneModifierData*, void*, PosQuat*>(ApplyEntitySpaceTransformToBoneAddr, modifier, skeletonComponent, transform);
	}

	void ReadBonePointer(FastLoadSerializer* serializer, void** field)
	{
		void* propertyDescriptor = *(void**)BonePointerPropertyDescriptorAddr;

		Hook::CallClassMethod<void, FastLoadSerializer*, void**, void*>(ReadObjectPtrAddr, serializer, field, propertyDescriptor);
	}

	void CopyBonePointer(void** destination, void* source)
	{
		Hook::CallCdeclMethod<void, void**, void*, int>(ObjectPtrCopyAddr, destination, source, 0);
	}

	void* DuplicateObject(ModifierClass* modifierClass, void* to)
	{
		return Hook::CallCdeclMethod<void*, ClassDescriptor*, void*>(DuplicateObjectAddr, &modifierClass->Descriptor, to);
	}

	void ConstructBase(void* memory, ModifierClass* modifierClass, size_t size)
	{
		memset((BYTE*)memory + sizeof(BoneModifierData), 0, size - sizeof(BoneModifierData));

		Hook::CallClassMethod<void, void*>(BoneModifierConstructorAddr, memory);

		((BoneModifierData*)memory)->VTable = modifierClass->VTable;
	}

	void FastLoadBase(BoneModifierData* modifier, FastLoadSerializer* serializer)
	{
		Hook::CallClassMethod<void, BoneModifierData*, FastLoadSerializer*>(BoneModifierFastLoadAddr, modifier, serializer);
	}

	void DuplicateBase(BoneModifierData* source, BoneModifierData* copy, int mode)
	{
		Hook::CallClassMethod<BoneModifierData*, BoneModifierData*, BoneModifierData*, int>(BoneModifierDuplicateAddr, source, copy, mode);
	}

	void InitBase(BoneModifierData* modifier, SkeletonComponent* skeletonComponent)
	{
		Hook::CallClassMethod<void, BoneModifierData*, void*>(BoneModifierInitAddr, modifier, skeletonComponent);
	}

	void* DestroyBase(BoneModifierData* modifier, char flags)
	{
		return Hook::CallClassMethod<void*, BoneModifierData*, char>(BoneModifierDestructorAddr, modifier, flags);
	}

	void GetFatherGlobalMatrix(BoneHandle* handle, Matrix44* matrix)
	{
		BoneHandle father;
		handle->GetFather(&father);

		father.GetTransform(matrix);
	}

	void GetLocalTransform(BoneHandle* handle, SkeletonComponent* skeletonComponent, PosQuat* local)
	{
		PosQuat father;
		PosQuat own;

		GetFatherEntitySpaceTransform(handle, skeletonComponent, &father);
		handle->GetEntitySpaceTransform(skeletonComponent, &own.m_Pos, &own.m_Quat);

		float offset[3] =
		{
			own.m_Pos[0] - father.m_Pos[0],
			own.m_Pos[1] - father.m_Pos[1],
			own.m_Pos[2] - father.m_Pos[2]
		};

		float fatherInverse[4] = { -father.m_Quat[0], -father.m_Quat[1], -father.m_Quat[2], father.m_Quat[3] };

		QuatInverseRotate(father.m_Quat.Data(), offset, local->m_Pos.Data());
		local->m_Pos[3] = 0.0f;
		QuatMultiply(fatherInverse, own.m_Quat.Data(), local->m_Quat.Data());
	}

	void ApplyLocalTransform(BoneModifierData* modifier, SkeletonComponent* skeletonComponent, PosQuat* local)
	{
		PosQuat father;
		PosQuat result;
		float offset[3];

		GetFatherEntitySpaceTransform(&modifier->OwnerInstance, skeletonComponent, &father);

		QuatRotate(father.m_Quat.Data(), local->m_Pos.Data(), offset);

		result.m_Pos[0] = father.m_Pos[0] + offset[0];
		result.m_Pos[1] = father.m_Pos[1] + offset[1];
		result.m_Pos[2] = father.m_Pos[2] + offset[2];
		result.m_Pos[3] = 0.0f;

		QuatMultiply(father.m_Quat.Data(), local->m_Quat.Data(), result.m_Quat.Data());

		ApplyEntitySpaceTransform(modifier, skeletonComponent, &result);
	}

	void RegisterModifier(ModifierClass* modifierClass, const char* className, int classSize, inplaceConstructorMemberPtr constructor, uintptr_t destructor, uintptr_t fastLoad, uintptr_t duplicate, uintptr_t getClassDescriptor, uintptr_t init, uintptr_t update)
	{
		modifierClass->VTable = CustomClasses::CreateVTable(BoneModifierVTableAddr, BoneModifierVTableSize);
		modifierClass->VTable[0] = destructor;
		modifierClass->VTable[2] = fastLoad;
		modifierClass->VTable[3] = duplicate;
		modifierClass->VTable[5] = getClassDescriptor;
		modifierClass->VTable[9] = init;
		modifierClass->VTable[11] = update;

		CustomClasses::InitClassDescriptor(&modifierClass->Descriptor, className, BoneModifierClassID, classSize, 0, 16, constructor);

		CustomClasses::AddClass(&modifierClass->Descriptor);
	}

	float StepDamping(float perStep, float dt)
	{
		if (perStep <= 0.0f)
		{
			return 1.0f;
		}

		if (perStep >= 1.0f)
		{
			return 0.0f;
		}

		return powf(1.0f - perStep, dt * 30.0f);
	}
}
