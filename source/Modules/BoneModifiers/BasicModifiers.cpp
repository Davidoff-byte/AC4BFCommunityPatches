#include "BoneModifiers.h"

#include <cmath>
#include <cstring>

namespace BoneModifiers
{
	namespace
	{
		struct RotationPasteModifier : BoneModifierData
		{
			void* LinkedBone;
			BoneHandle LinkedBoneInstance;
		};

		struct FollowBoneModifier : BoneModifierData
		{
			void* AssociatedBone;
			BoneHandle AssociatedBoneInstance;
		};

		struct StretchBoneModifier : BoneModifierData
		{
			void* ParentBone;
			void* TargetBone;
			float DistanceToTarget;
			BoneHandle ParentBoneInstance;
			BoneHandle TargetBoneInstance;
		};

		ModifierClass RotationPasteClass;
		ModifierClass FollowClass;
		ModifierClass StretchClass;
		ModifierClass FXClass;

		void __cdecl RotationPasteConstructor(void* memory)
		{
			ConstructBase(memory, &RotationPasteClass, sizeof(RotationPasteModifier));
			new (&((RotationPasteModifier*)memory)->LinkedBoneInstance) BoneHandle();
		}

		void* __fastcall RotationPasteDestructor(RotationPasteModifier* modifier, void* edx, char flags)
		{
			modifier->LinkedBoneInstance.~BoneHandle();

			return DestroyBase(modifier, flags);
		}

		void __fastcall RotationPasteFastLoad(RotationPasteModifier* modifier, void* edx, FastLoadSerializer* serializer)
		{
			FastLoadBase(modifier, serializer);
			ReadBonePointer(serializer, &modifier->LinkedBone);
		}

		void* __fastcall RotationPasteDuplicate(RotationPasteModifier* modifier, void* edx, void* to, int mode)
		{
			RotationPasteModifier* copy = (RotationPasteModifier*)DuplicateObject(&RotationPasteClass, to);

			DuplicateBase(modifier, copy, mode);
			CopyBonePointer(&copy->LinkedBone, modifier->LinkedBone);

			return copy;
		}

		ClassDescriptor* __cdecl RotationPasteGetClassDescriptor()
		{
			return &RotationPasteClass.Descriptor;
		}

		void __fastcall RotationPasteInit(RotationPasteModifier* modifier, void* edx, SkeletonComponent* skeletonComponent)
		{
			InitBase(modifier, skeletonComponent);
			modifier->LinkedBoneInstance.InitFromBone(skeletonComponent, (Bone*)modifier->LinkedBone);
		}

		void __fastcall RotationPasteUpdate(RotationPasteModifier* modifier, void* edx, const float* entityMatrix, unsigned int index, SkeletonComponent* skeletonComponent, float dt, unsigned int flags)
		{
			if (!modifier->Owner || !modifier->LinkedBone)
			{
				return;
			}

			PosQuat own;
			PosQuat linked;
			PosQuat result;

			modifier->OwnerInstance.GetEntitySpaceTransform(skeletonComponent, &own.m_Pos, &own.m_Quat);
			modifier->LinkedBoneInstance.GetEntitySpaceTransform(skeletonComponent, &linked.m_Pos, &linked.m_Quat);

			memcpy(result.m_Pos.Data(), own.m_Pos.Data(), sizeof(result.m_Pos));
			memcpy(result.m_Quat.Data(), linked.m_Quat.Data(), sizeof(result.m_Quat));

			ApplyEntitySpaceTransform(modifier, skeletonComponent, &result);
		}

		void __cdecl FollowConstructor(void* memory)
		{
			ConstructBase(memory, &FollowClass, sizeof(FollowBoneModifier));
			new (&((FollowBoneModifier*)memory)->AssociatedBoneInstance) BoneHandle();
		}

		void* __fastcall FollowDestructor(FollowBoneModifier* modifier, void* edx, char flags)
		{
			modifier->AssociatedBoneInstance.~BoneHandle();

			return DestroyBase(modifier, flags);
		}

		void __fastcall FollowFastLoad(FollowBoneModifier* modifier, void* edx, FastLoadSerializer* serializer)
		{
			FastLoadBase(modifier, serializer);
			ReadBonePointer(serializer, &modifier->AssociatedBone);
		}

		void* __fastcall FollowDuplicate(FollowBoneModifier* modifier, void* edx, void* to, int mode)
		{
			FollowBoneModifier* copy = (FollowBoneModifier*)DuplicateObject(&FollowClass, to);

			DuplicateBase(modifier, copy, mode);
			CopyBonePointer(&copy->AssociatedBone, modifier->AssociatedBone);

			return copy;
		}

		ClassDescriptor* __cdecl FollowGetClassDescriptor()
		{
			return &FollowClass.Descriptor;
		}

		void __fastcall FollowInit(FollowBoneModifier* modifier, void* edx, SkeletonComponent* skeletonComponent)
		{
			InitBase(modifier, skeletonComponent);
			modifier->AssociatedBoneInstance.InitFromBone(skeletonComponent, (Bone*)modifier->AssociatedBone);
		}

		void __fastcall FollowUpdate(FollowBoneModifier* modifier, void* edx, const float* entityMatrix, unsigned int index, SkeletonComponent* skeletonComponent, float dt, unsigned int flags)
		{
			if (!modifier->Owner)
			{
				return;
			}

			PosQuat own;
			PosQuat source;
			PosQuat result;

			modifier->OwnerInstance.GetEntitySpacePosition(skeletonComponent, &own.m_Pos);

			if (modifier->AssociatedBone)
			{
				modifier->AssociatedBoneInstance.GetEntitySpaceTransform(skeletonComponent, &source.m_Pos, &source.m_Quat);
			}
			else
			{
				GetFatherEntitySpaceTransform(&modifier->OwnerInstance, skeletonComponent, &source);
			}

			memcpy(result.m_Pos.Data(), own.m_Pos.Data(), sizeof(result.m_Pos));
			memcpy(result.m_Quat.Data(), source.m_Quat.Data(), sizeof(result.m_Quat));

			ApplyEntitySpaceTransform(modifier, skeletonComponent, &result);
		}


		void __cdecl StretchConstructor(void* memory)
		{
			StretchBoneModifier* modifier = (StretchBoneModifier*)memory;

			ConstructBase(memory, &StretchClass, sizeof(StretchBoneModifier));
			new (&modifier->ParentBoneInstance) BoneHandle();
			new (&modifier->TargetBoneInstance) BoneHandle();
		}

		void* __fastcall StretchDestructor(StretchBoneModifier* modifier, void* edx, char flags)
		{
			modifier->ParentBoneInstance.~BoneHandle();
			modifier->TargetBoneInstance.~BoneHandle();

			return DestroyBase(modifier, flags);
		}

		void __fastcall StretchFastLoad(StretchBoneModifier* modifier, void* edx, FastLoadSerializer* serializer)
		{
			CustomClasses::StreamReader reader(serializer);

			FastLoadBase(modifier, serializer);
			ReadBonePointer(serializer, &modifier->ParentBone);
			ReadBonePointer(serializer, &modifier->TargetBone);
			modifier->DistanceToTarget = reader.ReadFloat();
		}

		void* __fastcall StretchDuplicate(StretchBoneModifier* modifier, void* edx, void* to, int mode)
		{
			StretchBoneModifier* copy = (StretchBoneModifier*)DuplicateObject(&StretchClass, to);

			DuplicateBase(modifier, copy, mode);
			CopyBonePointer(&copy->ParentBone, modifier->ParentBone);
			CopyBonePointer(&copy->TargetBone, modifier->TargetBone);
			copy->DistanceToTarget = modifier->DistanceToTarget;

			return copy;
		}

		ClassDescriptor* __cdecl StretchGetClassDescriptor()
		{
			return &StretchClass.Descriptor;
		}

		void __fastcall StretchInit(StretchBoneModifier* modifier, void* edx, SkeletonComponent* skeletonComponent)
		{
			InitBase(modifier, skeletonComponent);

			if (modifier->Owner)
			{
				modifier->ParentBone = ((Bone*)modifier->Owner)->m_FatherBone;
			}

			modifier->ParentBoneInstance.InitFromBone(skeletonComponent, (Bone*)modifier->ParentBone);
			modifier->TargetBoneInstance.InitFromBone(skeletonComponent, (Bone*)modifier->TargetBone);
		}

		void __fastcall StretchUpdate(StretchBoneModifier* modifier, void* edx, const float* entityMatrix, unsigned int index, SkeletonComponent* skeletonComponent, float dt, unsigned int flags)
		{
			if (!modifier->Owner || !modifier->ParentBone || !modifier->TargetBone)
			{
				return;
			}

			PosQuat parent;
			PosQuat target;
			PosQuat own;
			PosQuat result;

			modifier->ParentBoneInstance.GetEntitySpacePosition(skeletonComponent, &parent.m_Pos);
			modifier->TargetBoneInstance.GetEntitySpacePosition(skeletonComponent, &target.m_Pos);
			modifier->OwnerInstance.GetEntitySpaceTransform(skeletonComponent, &own.m_Pos, &own.m_Quat);

			float direction[3] =
			{
				parent.m_Pos[0] - target.m_Pos[0],
				parent.m_Pos[1] - target.m_Pos[1],
				parent.m_Pos[2] - target.m_Pos[2]
			};

			float distance = Length(direction);
			float offset = modifier->DistanceToTarget < distance ? modifier->DistanceToTarget : distance;

			memcpy(result.m_Pos.Data(), target.m_Pos.Data(), sizeof(result.m_Pos));

			if (fabsf(offset) > Epsilon && distance > Epsilon)
			{
				for (int i = 0; i < 3; i++)
				{
					result.m_Pos[i] += direction[i] / distance * offset;
				}
			}

			memcpy(result.m_Quat.Data(), own.m_Quat.Data(), sizeof(result.m_Quat));

			ApplyEntitySpaceTransform(modifier, skeletonComponent, &result);
		}

		struct FXBoneModifier : BoneModifierData
		{
		};

		void __cdecl FXConstructor(void* memory)
		{
			ConstructBase(memory, &FXClass, sizeof(FXBoneModifier));
		}

		void* __fastcall FXDestructor(FXBoneModifier* modifier, void* edx, char flags)
		{
			return DestroyBase(modifier, flags);
		}

		void __fastcall FXFastLoad(FXBoneModifier* modifier, void* edx, FastLoadSerializer* serializer)
		{
			FastLoadBase(modifier, serializer);
		}

		void* __fastcall FXDuplicate(FXBoneModifier* modifier, void* edx, void* to, int mode)
		{
			FXBoneModifier* copy = (FXBoneModifier*)DuplicateObject(&FXClass, to);

			DuplicateBase(modifier, copy, mode);

			return copy;
		}

		ClassDescriptor* __cdecl FXGetClassDescriptor()
		{
			return &FXClass.Descriptor;
		}
	}

	void RegisterBasicModifiers()
	{
		RegisterModifier(&RotationPasteClass, "RotationPasteModifier", sizeof(RotationPasteModifier), RotationPasteConstructor,
			(uintptr_t)RotationPasteDestructor, (uintptr_t)RotationPasteFastLoad, (uintptr_t)RotationPasteDuplicate, (uintptr_t)RotationPasteGetClassDescriptor, (uintptr_t)RotationPasteInit, (uintptr_t)RotationPasteUpdate);

		RegisterModifier(&FollowClass, "FollowBoneModifier", sizeof(FollowBoneModifier), FollowConstructor,
			(uintptr_t)FollowDestructor, (uintptr_t)FollowFastLoad, (uintptr_t)FollowDuplicate, (uintptr_t)FollowGetClassDescriptor, (uintptr_t)FollowInit, (uintptr_t)FollowUpdate);

		RegisterModifier(&StretchClass, "StretchBoneModifier", sizeof(StretchBoneModifier), StretchConstructor,
			(uintptr_t)StretchDestructor, (uintptr_t)StretchFastLoad, (uintptr_t)StretchDuplicate, (uintptr_t)StretchGetClassDescriptor, (uintptr_t)StretchInit, (uintptr_t)StretchUpdate);

		RegisterModifier(&FXClass, "FXBoneModifier", sizeof(FXBoneModifier), FXConstructor,
			(uintptr_t)FXDestructor, (uintptr_t)FXFastLoad, (uintptr_t)FXDuplicate, (uintptr_t)FXGetClassDescriptor, BoneModifierInitAddr, reinterpret_cast<uintptr_t*>(BoneModifierVTableAddr)[11]);
	}
}
