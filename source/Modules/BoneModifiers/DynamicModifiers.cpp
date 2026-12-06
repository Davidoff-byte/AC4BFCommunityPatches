// Mostly copied from the Mirage build. The code for these modifiers hasn't changed since AC1

#include "BoneModifiers.h"

#include <cmath>
#include <cstring>

namespace BoneModifiers
{
	namespace
	{
		ModifierClass SpringBoxClass;
		ModifierClass RotationConstraintClass;

		const float SpringBoxTeleportSpeed = 30.0f;

		struct SpringBoxModifier : BoneModifierData
		{
			float SpringConstant;
			float DampingConstant;
			float WindScale;
			float Gravity[4];
			float BoxMin[4];
			float BoxMax[4];

			float InitLocalPosChild[3];
			float CurrPosChild[3];
			float PrevPosChild[3];
			float PrevPosVirtualChild[3];
			float PrevPosFather[3];
			float PrevDT;
			BYTE FirstUpdate;
			BYTE TeleportedLastFrame;
			BYTE Pad[2];
		};

		void __cdecl SpringBoxConstructor(void* memory)
		{
			SpringBoxModifier* modifier = (SpringBoxModifier*)memory;

			ConstructBase(memory, &SpringBoxClass, sizeof(SpringBoxModifier));
			modifier->SpringConstant = 15.0f;
			modifier->DampingConstant = 0.8f;
			modifier->WindScale = 1.0f;
			modifier->PrevDT = 1.0f / 30.0f;
			modifier->FirstUpdate = 1;
		}

		void* __fastcall SpringBoxDestructor(SpringBoxModifier* modifier, void* edx, char flags)
		{
			return DestroyBase(modifier, flags);
		}

		void __fastcall SpringBoxFastLoad(SpringBoxModifier* modifier, void* edx, FastLoadSerializer* serializer)
		{
			CustomClasses::StreamReader reader(serializer);

			FastLoadBase(modifier, serializer);
			modifier->SpringConstant = reader.ReadFloat();
			modifier->DampingConstant = reader.ReadFloat();
			modifier->WindScale = reader.ReadFloat();
			reader.ReadBytes(modifier->Gravity, sizeof(modifier->Gravity));
			reader.ReadBytes(modifier->BoxMin, sizeof(modifier->BoxMin));
			reader.ReadBytes(modifier->BoxMax, sizeof(modifier->BoxMax));
		}

		void* __fastcall SpringBoxDuplicate(SpringBoxModifier* modifier, void* edx, void* to, int mode)
		{
			SpringBoxModifier* copy = (SpringBoxModifier*)DuplicateObject(&SpringBoxClass, to);

			DuplicateBase(modifier, copy, mode);
			copy->SpringConstant = modifier->SpringConstant;
			copy->DampingConstant = modifier->DampingConstant;
			copy->WindScale = modifier->WindScale;
			memcpy(copy->Gravity, modifier->Gravity, sizeof(copy->Gravity));
			memcpy(copy->BoxMin, modifier->BoxMin, sizeof(copy->BoxMin));
			memcpy(copy->BoxMax, modifier->BoxMax, sizeof(copy->BoxMax));

			return copy;
		}

		ClassDescriptor* __cdecl SpringBoxGetClassDescriptor()
		{
			return &SpringBoxClass.Descriptor;
		}

		void __fastcall SpringBoxInit(SpringBoxModifier* modifier, void* edx, SkeletonComponent* skeletonComponent)
		{
			InitBase(modifier, skeletonComponent);

			modifier->PrevDT = 1.0f / 30.0f;
			modifier->FirstUpdate = 1;
			modifier->TeleportedLastFrame = 0;
		}

		void ClampToBox(const float* boxMin, const float* boxMax, float* position)
		{
			for (int i = 0; i < 3; i++)
			{
				if (position[i] < boxMin[i])
				{
					position[i] = boxMin[i];
				}
				else if (position[i] > boxMax[i])
				{
					position[i] = boxMax[i];
				}
			}
		}

		void __fastcall SpringBoxUpdate(SpringBoxModifier* modifier, void* edx, const float* boneMatrix, unsigned int index, SkeletonComponent* skeletonComponent, float dt, unsigned int flags)
		{
			if (!modifier->Owner || dt < 0.001f)
			{
				return;
			}

			Matrix44 father;
			Matrix44 fatherInverse;
			PosQuat local;

			GetFatherGlobalMatrix(&modifier->OwnerInstance, &father);
			MatrixAffineInverse(father.Data(), fatherInverse.Data());
			GetLocalTransform(&modifier->OwnerInstance, skeletonComponent, &local);

			const float* fatherPosition = father.Data() + 12;
			bool firstUpdate = modifier->FirstUpdate != 0;

			if (firstUpdate)
			{
				memcpy(modifier->InitLocalPosChild, local.m_Pos.Data(), sizeof(modifier->InitLocalPosChild));
				memcpy(modifier->PrevPosFather, fatherPosition, sizeof(modifier->PrevPosFather));
			}

			float target[3];
			MatrixTransformPoint(father.Data(), modifier->InitLocalPosChild, target);

			float fatherMove[3] =
			{
				fatherPosition[0] - modifier->PrevPosFather[0],
				fatherPosition[1] - modifier->PrevPosFather[1],
				fatherPosition[2] - modifier->PrevPosFather[2]
			};

			bool teleport = firstUpdate || Length(fatherMove) / dt > SpringBoxTeleportSpeed;

			float force[3] = { modifier->Gravity[0], modifier->Gravity[1], modifier->Gravity[2] };
			float position[3];

			if (teleport || modifier->TeleportedLastFrame || modifier->SpringConstant <= 0.0f)
			{
				float stiffness = modifier->SpringConstant > 0.0f ? modifier->SpringConstant : 1.0f;

				for (int i = 0; i < 3; i++)
				{
					position[i] = target[i] + force[i] / stiffness;
				}
			}
			else
			{
				float velocity[3];
				float offset[3];
				float relativeVelocity[3];

				for (int i = 0; i < 3; i++)
				{
					velocity[i] = (modifier->CurrPosChild[i] - modifier->PrevPosChild[i]) / modifier->PrevDT;
					offset[i] = modifier->CurrPosChild[i] - target[i];
					relativeVelocity[i] = velocity[i] - (target[i] - modifier->PrevPosVirtualChild[i]) / dt;
				}

				float length = Length(offset);

				if (length > 0.0f)
				{
					float normal[3] = { offset[0] / length, offset[1] / length, offset[2] / length };
					float normalVelocity = Dot(normal, relativeVelocity);
					float normalForce = modifier->SpringConstant * length + modifier->DampingConstant * normalVelocity;

					for (int i = 0; i < 3; i++)
					{
						force[i] += -modifier->DampingConstant * (relativeVelocity[i] - normalVelocity * normal[i]) - normalForce * normal[i];
					}
				}

				float ratio = dt / modifier->PrevDT;

				for (int i = 0; i < 3; i++)
				{
					position[i] = modifier->CurrPosChild[i] + (modifier->CurrPosChild[i] - modifier->PrevPosChild[i]) * ratio + force[i] * dt * dt;
				}
			}

			PosQuat result;

			MatrixTransformPoint(fatherInverse.Data(), position, result.m_Pos.Data());
			ClampToBox(modifier->BoxMin, modifier->BoxMax, result.m_Pos.Data());
			result.m_Pos[3] = 0.0f;
			memcpy(result.m_Quat.Data(), local.m_Quat.Data(), sizeof(result.m_Quat));

			ApplyLocalTransform(modifier, skeletonComponent, &result);

			float clamped[3];
			MatrixTransformPoint(father.Data(), result.m_Pos.Data(), clamped);

			if (firstUpdate)
			{
				memcpy(modifier->PrevPosChild, clamped, sizeof(modifier->PrevPosChild));
			}
			else
			{
				memcpy(modifier->PrevPosChild, modifier->CurrPosChild, sizeof(modifier->PrevPosChild));
			}

			memcpy(modifier->CurrPosChild, clamped, sizeof(modifier->CurrPosChild));
			memcpy(modifier->PrevPosVirtualChild, target, sizeof(modifier->PrevPosVirtualChild));
			memcpy(modifier->PrevPosFather, fatherPosition, sizeof(modifier->PrevPosFather));
			modifier->PrevDT = dt;
			modifier->TeleportedLastFrame = teleport ? 1 : 0;
			modifier->FirstUpdate = 0;
		}

		struct RotationConstraint
		{
			float MinNormal[4];
			float MaxNormal[4];
			float MinNormalDamping[4];
			float MaxNormalDamping[4];
		};

		struct RotationConstraintModifier : BoneModifierData
		{
			float Inertia;
			float Damping;
			float Gravity[4];
			void* ConstraintAssociatedBone;
			RotationConstraint* Constraints;
			unsigned int ConstraintCount;
			BoneHandle ConstraintAssociatedBoneInstance;

			int Initialized;
			float InitLocalPosition[3];
			float InitLocalRotation[4];
			float PrevGlobalPosFather[3];
			float CurrLocalPosChild[3];
			float LocalSpeedChild[3];
			float SquareDistance;
		};

		void __cdecl RotationConstraintConstructor(void* memory)
		{
			RotationConstraintModifier* modifier = (RotationConstraintModifier*)memory;

			ConstructBase(memory, &RotationConstraintClass, sizeof(RotationConstraintModifier));
			new (&modifier->ConstraintAssociatedBoneInstance) BoneHandle();

			modifier->Inertia = 0.8f;
			modifier->Damping = 0.2f;
			modifier->Gravity[2] = -10.0f;
		}

		void FreeConstraints(RotationConstraintModifier* modifier)
		{
			delete[] modifier->Constraints;
			modifier->Constraints = nullptr;
			modifier->ConstraintCount = 0;
		}

		void* __fastcall RotationConstraintDestructor(RotationConstraintModifier* modifier, void* edx, char flags)
		{
			FreeConstraints(modifier);
			modifier->ConstraintAssociatedBoneInstance.~BoneHandle();

			return DestroyBase(modifier, flags);
		}

		void __fastcall RotationConstraintFastLoad(RotationConstraintModifier* modifier, void* edx, FastLoadSerializer* serializer)
		{
			CustomClasses::StreamReader reader(serializer);

			FastLoadBase(modifier, serializer);
			modifier->Inertia = reader.ReadFloat();
			modifier->Damping = reader.ReadFloat();
			reader.ReadBytes(modifier->Gravity, sizeof(modifier->Gravity));
			ReadBonePointer(serializer, &modifier->ConstraintAssociatedBone);

			FreeConstraints(modifier);

			unsigned int count = reader.ReadU32();

			if (count > 0)
			{
				modifier->Constraints = new RotationConstraint[count];
				modifier->ConstraintCount = count;
			}

			for (unsigned int i = 0; i < count; i++)
			{
				reader.ReadU64();
				reader.ReadU32();
				reader.ReadBytes(&modifier->Constraints[i], sizeof(RotationConstraint));
			}
		}

		void* __fastcall RotationConstraintDuplicate(RotationConstraintModifier* modifier, void* edx, void* to, int mode)
		{
			RotationConstraintModifier* copy = (RotationConstraintModifier*)DuplicateObject(&RotationConstraintClass, to);

			DuplicateBase(modifier, copy, mode);
			copy->Inertia = modifier->Inertia;
			copy->Damping = modifier->Damping;
			memcpy(copy->Gravity, modifier->Gravity, sizeof(copy->Gravity));
			CopyBonePointer(&copy->ConstraintAssociatedBone, modifier->ConstraintAssociatedBone);

			FreeConstraints(copy);

			if (modifier->ConstraintCount > 0)
			{
				copy->Constraints = new RotationConstraint[modifier->ConstraintCount];
				copy->ConstraintCount = modifier->ConstraintCount;
				memcpy(copy->Constraints, modifier->Constraints, sizeof(RotationConstraint) * modifier->ConstraintCount);
			}

			return copy;
		}

		ClassDescriptor* __cdecl RotationConstraintGetClassDescriptor()
		{
			return &RotationConstraintClass.Descriptor;
		}

		void __fastcall RotationConstraintInit(RotationConstraintModifier* modifier, void* edx, SkeletonComponent* skeletonComponent)
		{
			InitBase(modifier, skeletonComponent);
			modifier->ConstraintAssociatedBoneInstance.InitFromBone(skeletonComponent, (Bone*)modifier->ConstraintAssociatedBone);

			modifier->Initialized = 0;
		}

		void RemoveSpeedAlong(float* speed, const float* normal, float factor)
		{
			float along = Dot(normal, speed) * factor;

			speed[0] -= along * normal[0];
			speed[1] -= along * normal[1];
			speed[2] -= along * normal[2];
		}

		bool SatisfyRotationConstraints(RotationConstraintModifier* modifier, const float* direction, float* speed)
		{
			bool changed = false;

			for (unsigned int i = 0; i < modifier->ConstraintCount; i++)
			{
				const RotationConstraint& constraint = modifier->Constraints[i];
				float maxSide = Dot(direction, constraint.MaxNormal);
				float minSide = Dot(direction, constraint.MinNormal);

				if (maxSide < 0.0f)
				{
					if (Dot(constraint.MaxNormal, speed) < 0.0f)
					{
						RemoveSpeedAlong(speed, constraint.MaxNormal, 1.0f);
						changed = true;
					}

					if (minSide < 0.0f && Dot(constraint.MinNormal, speed) < 0.0f)
					{
						RemoveSpeedAlong(speed, constraint.MinNormal, 1.0f);
						changed = true;
					}
				}
				else if (minSide < 0.0f)
				{
					if (Dot(constraint.MinNormal, speed) < 0.0f)
					{
						RemoveSpeedAlong(speed, constraint.MinNormal, 1.0f);
						changed = true;
					}
				}
				else
				{
					float maxDampingSide = Dot(direction, constraint.MaxNormalDamping);

					if (maxDampingSide < 0.0f)
					{
						float scale = fabsf(Dot(constraint.MaxNormal, constraint.MaxNormalDamping));
						float ratio = scale > 0.0f ? -(maxDampingSide / scale) : 0.0f;

						if (Dot(speed, constraint.MaxNormalDamping) < 0.0f)
						{
							RemoveSpeedAlong(speed, constraint.MaxNormal, 1.0f - ratio);
							changed = true;
						}
					}
					else
					{
						float minDampingSide = Dot(direction, constraint.MinNormalDamping);

						if (minDampingSide >= 0.0f)
						{
							continue;
						}

						float scale = fabsf(Dot(constraint.MinNormal, constraint.MinNormalDamping));
						float ratio = scale > 0.0f ? -(minDampingSide / scale) : 0.0f;

						if (Dot(speed, constraint.MinNormalDamping) < 0.0f)
						{
							RemoveSpeedAlong(speed, constraint.MinNormal, 1.0f - ratio);
							changed = true;
						}
					}
				}
			}

			return changed;
		}

		void __fastcall RotationConstraintUpdate(RotationConstraintModifier* modifier, void* edx, const float* boneMatrix, unsigned int index, SkeletonComponent* skeletonComponent, float dt, unsigned int flags)
		{
			if (!modifier->Owner || dt < 0.001f)
			{
				return;
			}

			Matrix44 father;
			Matrix44 fatherInverse;

			GetFatherGlobalMatrix(&modifier->OwnerInstance, &father);
			MatrixAffineInverse(father.Data(), fatherInverse.Data());

			const float* fatherPosition = father.Data() + 12;

			if (!modifier->Initialized)
			{
				PosQuat local;
				GetLocalTransform(&modifier->OwnerInstance, skeletonComponent, &local);

				Copy3(local.m_Pos.Data(), modifier->InitLocalPosition);
				memcpy(modifier->InitLocalRotation, local.m_Quat.Data(), sizeof(modifier->InitLocalRotation));
				Copy3(fatherPosition, modifier->PrevGlobalPosFather);
				Copy3(local.m_Pos.Data(), modifier->CurrLocalPosChild);
				modifier->LocalSpeedChild[0] = 0.0f;
				modifier->LocalSpeedChild[1] = 0.0f;
				modifier->LocalSpeedChild[2] = 0.0f;
				modifier->SquareDistance = Dot(local.m_Pos.Data(), local.m_Pos.Data());
				modifier->Initialized = 1;
			}

			if (modifier->SquareDistance < 1e-8f)
			{
				return;
			}

			float fatherMove[3] =
			{
				modifier->PrevGlobalPosFather[0] - fatherPosition[0],
				modifier->PrevGlobalPosFather[1] - fatherPosition[1],
				modifier->PrevGlobalPosFather[2] - fatherPosition[2]
			};

			float move[3];
			float gravity[3];
			float direction[3];

			MatrixTransformVector(fatherInverse.Data(), fatherMove, move);
			MatrixTransformVector(fatherInverse.Data(), modifier->Gravity, gravity);
			Copy3(modifier->CurrLocalPosChild, direction);
			Normalize(direction);

			float along = Dot(move, direction);
			float inertia = modifier->Inertia * ReferenceFrameRate;
			float* speed = modifier->LocalSpeedChild;

			for (int i = 0; i < 3; i++)
			{
				speed[i] += (move[i] - along * direction[i]) * inertia + gravity[i] * dt;
			}

			if (modifier->ConstraintAssociatedBone)
			{
				Matrix44 associated;
				Matrix44 associatedInverse;
				float world[3];
				float directionAssociated[3];
				float speedAssociated[3];

				modifier->ConstraintAssociatedBoneInstance.GetTransform(&associated);
				MatrixAffineInverse(associated.Data(), associatedInverse.Data());

				MatrixTransformVector(father.Data(), direction, world);
				MatrixTransformVector(associatedInverse.Data(), world, directionAssociated);
				MatrixTransformVector(father.Data(), speed, world);
				MatrixTransformVector(associatedInverse.Data(), world, speedAssociated);

				if (SatisfyRotationConstraints(modifier, directionAssociated, speedAssociated))
				{
					MatrixTransformVector(associated.Data(), speedAssociated, world);
					MatrixTransformVector(fatherInverse.Data(), world, speed);
				}
			}
			else
			{
				SatisfyRotationConstraints(modifier, direction, speed);
			}

			float position[3];
			float step = dt * modifier->Damping;

			for (int i = 0; i < 3; i++)
			{
				position[i] = modifier->CurrLocalPosChild[i] + speed[i] * step;
			}

			float share = modifier->SquareDistance / (modifier->SquareDistance + Dot(position, position));
			float correction = 2.0f * share - 1.0f;

			for (int i = 0; i < 3; i++)
			{
				float delta = position[i] * correction;

				modifier->CurrLocalPosChild[i] = position[i] + delta;
				speed[i] += delta / dt;
			}

			Copy3(fatherPosition, modifier->PrevGlobalPosFather);

			PosQuat result;

			Copy3(modifier->CurrLocalPosChild, result.m_Pos.Data());
			result.m_Pos[3] = 0.0f;
			memcpy(result.m_Quat.Data(), modifier->InitLocalRotation, sizeof(result.m_Quat));

			float cosine = Dot(modifier->InitLocalPosition, modifier->CurrLocalPosChild) / modifier->SquareDistance;
			float axis[3];

			Cross(modifier->InitLocalPosition, modifier->CurrLocalPosChild, axis);

			if (cosine > -1.0f && cosine < 1.0f && Normalize(axis))
			{
				float swing[4];

				QuatFromAxisAngle(axis, acosf(cosine), swing);
				QuatMultiply(swing, modifier->InitLocalRotation, result.m_Quat.Data());
				QuatNormalize(result.m_Quat.Data());
			}

			ApplyLocalTransform(modifier, skeletonComponent, &result);
		}
	}

	void RegisterDynamicModifiers()
	{
		RegisterModifier(&SpringBoxClass, "SpringBoxModifier", sizeof(SpringBoxModifier), SpringBoxConstructor,
			(uintptr_t)SpringBoxDestructor, (uintptr_t)SpringBoxFastLoad, (uintptr_t)SpringBoxDuplicate, (uintptr_t)SpringBoxGetClassDescriptor, (uintptr_t)SpringBoxInit, (uintptr_t)SpringBoxUpdate);

		RegisterModifier(&RotationConstraintClass, "RotationConstraintModifier", sizeof(RotationConstraintModifier), RotationConstraintConstructor,
			(uintptr_t)RotationConstraintDestructor, (uintptr_t)RotationConstraintFastLoad, (uintptr_t)RotationConstraintDuplicate, (uintptr_t)RotationConstraintGetClassDescriptor, (uintptr_t)RotationConstraintInit, (uintptr_t)RotationConstraintUpdate);
	}
}
