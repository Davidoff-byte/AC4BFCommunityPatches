// Mostly copied from the Mirage build. The code for these modifiers hasn't changed since AC1

#include "BoneModifiers.h"

#include <cmath>
#include <cstring>

namespace BoneModifiers
{
	namespace
	{
		ModifierClass RollBoneClass;
		ModifierClass CompressClass;
		ModifierClass AnvilLookAtClass;
		ModifierClass SplineConstraintClass;

		enum RollBoneType
		{
			RollBoneLeftUpperArm = 0,
			RollBoneLeftForeArm = 1,
			RollBoneRightUpperArm = 2,
			RollBoneRightForeArm = 3,
			RollBoneLeftUpperLeg = 4,
			RollBoneRightUpperLeg = 5,
			RollBoneLeftLowerLeg = 6,
			RollBoneRightLowerLeg = 7
		};

		struct RollBoneModifier : BoneModifierData
		{
			int RollBoneType;
			float RollFactor;
			void* SourceBone;
			BoneHandle SourceBoneInstance;
		};

		void __cdecl RollBoneConstructor(void* memory)
		{
			RollBoneModifier* modifier = (RollBoneModifier*)memory;

			ConstructBase(memory, &RollBoneClass, sizeof(RollBoneModifier));
			new (&modifier->SourceBoneInstance) BoneHandle();
			modifier->RollFactor = 0.5f;
		}

		void* __fastcall RollBoneDestructor(RollBoneModifier* modifier, void* edx, char flags)
		{
			modifier->SourceBoneInstance.~BoneHandle();

			return DestroyBase(modifier, flags);
		}

		void __fastcall RollBoneFastLoad(RollBoneModifier* modifier, void* edx, FastLoadSerializer* serializer)
		{
			CustomClasses::StreamReader reader(serializer);

			FastLoadBase(modifier, serializer);
			modifier->RollBoneType = (int)reader.ReadU32();
			modifier->RollFactor = reader.ReadFloat();
			ReadBonePointer(serializer, &modifier->SourceBone);
		}

		void* __fastcall RollBoneDuplicate(RollBoneModifier* modifier, void* edx, void* to, int mode)
		{
			RollBoneModifier* copy = (RollBoneModifier*)DuplicateObject(&RollBoneClass, to);

			DuplicateBase(modifier, copy, mode);
			copy->RollBoneType = modifier->RollBoneType;
			copy->RollFactor = modifier->RollFactor;
			CopyBonePointer(&copy->SourceBone, modifier->SourceBone);

			return copy;
		}

		ClassDescriptor* __cdecl RollBoneGetClassDescriptor()
		{
			return &RollBoneClass.Descriptor;
		}

		void __fastcall RollBoneInit(RollBoneModifier* modifier, void* edx, SkeletonComponent* skeletonComponent)
		{
			InitBase(modifier, skeletonComponent);
			modifier->SourceBoneInstance.InitFromBone(skeletonComponent, (Bone*)modifier->SourceBone);
		}

		void __fastcall RollBoneUpdate(RollBoneModifier* modifier, void* edx, const float* boneMatrix, unsigned int index, SkeletonComponent* skeletonComponent, float dt, unsigned int flags)
		{
			if (!modifier->Owner || !modifier->SourceBone)
			{
				return;
			}

			PosQuat source;
			PosQuat own;
			float a;
			float b;
			float c;
			float roll;

			GetLocalTransform(&modifier->SourceBoneInstance, skeletonComponent, &source);
			QuatToAngles(source.m_Quat.Data(), a, b, c);

			switch (modifier->RollBoneType)
			{
			case RollBoneLeftUpperArm:
			case RollBoneRightUpperArm:
			case RollBoneLeftUpperLeg:
			case RollBoneRightUpperLeg:
				roll = (1.0f - modifier->RollFactor) * -b;
				break;

			case RollBoneLeftForeArm:
			case RollBoneRightForeArm:
				roll = modifier->RollBoneType == RollBoneRightForeArm ? b - HalfPi : b + HalfPi;

				if (fabsf(c) > HalfPi || fabsf(a) > HalfPi)
				{
					roll = -roll;
				}

				roll *= modifier->RollFactor;
				break;

			case RollBoneLeftLowerLeg:
			case RollBoneRightLowerLeg:
				roll = b * modifier->RollFactor;
				break;

			default:
				return;
			}

			GetLocalTransform(&modifier->OwnerInstance, skeletonComponent, &own);
			QuatToAngles(own.m_Quat.Data(), a, b, c);
			QuatFromAngles(a, roll, c, own.m_Quat.Data());

			ApplyLocalTransform(modifier, skeletonComponent, &own);
		}

		struct CompressBoneModifier : BoneModifierData
		{
			float PositionInfluence1;
			float RotationInfluence1;
			void* OffsetBone1;
			void* OffsetBone2;
			float RotOffset1[4];
			float RotOffset2[4];
			float PosOffset1[4];
			float PosOffset2[4];
			BYTE AffectRotation;
			BYTE AffectPosition;
			BYTE Pad[2];
			BoneHandle OffsetBoneInstance1;
			BoneHandle OffsetBoneInstance2;
		};

		void __cdecl CompressConstructor(void* memory)
		{
			CompressBoneModifier* modifier = (CompressBoneModifier*)memory;

			ConstructBase(memory, &CompressClass, sizeof(CompressBoneModifier));
			new (&modifier->OffsetBoneInstance1) BoneHandle();
			new (&modifier->OffsetBoneInstance2) BoneHandle();

			modifier->PositionInfluence1 = 0.5f;
			modifier->RotationInfluence1 = 0.5f;
			modifier->RotOffset1[3] = 1.0f;
			modifier->RotOffset2[3] = 1.0f;
			modifier->AffectRotation = 1;
			modifier->AffectPosition = 1;
		}

		void* __fastcall CompressDestructor(CompressBoneModifier* modifier, void* edx, char flags)
		{
			modifier->OffsetBoneInstance1.~BoneHandle();
			modifier->OffsetBoneInstance2.~BoneHandle();

			return DestroyBase(modifier, flags);
		}

		void __fastcall CompressFastLoad(CompressBoneModifier* modifier, void* edx, FastLoadSerializer* serializer)
		{
			CustomClasses::StreamReader reader(serializer);

			FastLoadBase(modifier, serializer);
			modifier->PositionInfluence1 = reader.ReadFloat();
			modifier->RotationInfluence1 = reader.ReadFloat();
			ReadBonePointer(serializer, &modifier->OffsetBone1);
			ReadBonePointer(serializer, &modifier->OffsetBone2);
			reader.ReadBytes(modifier->RotOffset1, sizeof(modifier->RotOffset1));
			reader.ReadBytes(modifier->RotOffset2, sizeof(modifier->RotOffset2));
			reader.ReadBytes(modifier->PosOffset1, sizeof(modifier->PosOffset1));
			reader.ReadBytes(modifier->PosOffset2, sizeof(modifier->PosOffset2));
			modifier->AffectRotation = reader.ReadU8() & 1;
			modifier->AffectPosition = reader.ReadU8() & 1;
		}

		void* __fastcall CompressDuplicate(CompressBoneModifier* modifier, void* edx, void* to, int mode)
		{
			CompressBoneModifier* copy = (CompressBoneModifier*)DuplicateObject(&CompressClass, to);

			DuplicateBase(modifier, copy, mode);
			copy->PositionInfluence1 = modifier->PositionInfluence1;
			copy->RotationInfluence1 = modifier->RotationInfluence1;
			CopyBonePointer(&copy->OffsetBone1, modifier->OffsetBone1);
			CopyBonePointer(&copy->OffsetBone2, modifier->OffsetBone2);
			memcpy(copy->RotOffset1, modifier->RotOffset1, sizeof(copy->RotOffset1));
			memcpy(copy->RotOffset2, modifier->RotOffset2, sizeof(copy->RotOffset2));
			memcpy(copy->PosOffset1, modifier->PosOffset1, sizeof(copy->PosOffset1));
			memcpy(copy->PosOffset2, modifier->PosOffset2, sizeof(copy->PosOffset2));
			copy->AffectRotation = modifier->AffectRotation;
			copy->AffectPosition = modifier->AffectPosition;

			return copy;
		}

		ClassDescriptor* __cdecl CompressGetClassDescriptor()
		{
			return &CompressClass.Descriptor;
		}

		void __fastcall CompressInit(CompressBoneModifier* modifier, void* edx, SkeletonComponent* skeletonComponent)
		{
			InitBase(modifier, skeletonComponent);
			modifier->OffsetBoneInstance1.InitFromBone(skeletonComponent, (Bone*)modifier->OffsetBone1);
			modifier->OffsetBoneInstance2.InitFromBone(skeletonComponent, (Bone*)modifier->OffsetBone2);
		}

		void __fastcall CompressUpdate(CompressBoneModifier* modifier, void* edx, const float* boneMatrix, unsigned int index, SkeletonComponent* skeletonComponent, float dt, unsigned int flags)
		{
			if (!modifier->Owner || !modifier->OffsetBone1 || !modifier->OffsetBone2)
			{
				return;
			}

			if (!modifier->AffectPosition && !modifier->AffectRotation)
			{
				return;
			}

			PosQuat bone1;
			PosQuat bone2;
			PosQuat own;
			PosQuat result;

			modifier->OffsetBoneInstance1.GetEntitySpaceTransform(skeletonComponent, &bone1.m_Pos, &bone1.m_Quat);
			modifier->OffsetBoneInstance2.GetEntitySpaceTransform(skeletonComponent, &bone2.m_Pos, &bone2.m_Quat);
			modifier->OwnerInstance.GetEntitySpaceTransform(skeletonComponent, &own.m_Pos, &own.m_Quat);

			memcpy(&result, &own, sizeof(result));

			if (modifier->AffectPosition)
			{
				float offset1[3];
				float offset2[3];

				QuatRotate(bone1.m_Quat.Data(), modifier->PosOffset1, offset1);
				QuatRotate(bone2.m_Quat.Data(), modifier->PosOffset2, offset2);

				for (int i = 0; i < 3; i++)
				{
					float from = bone2.m_Pos[i] + offset2[i];
					float to = bone1.m_Pos[i] + offset1[i];

					result.m_Pos[i] = from + (to - from) * modifier->PositionInfluence1;
				}
			}

			if (modifier->AffectRotation)
			{
				float rotation1[4];
				float rotation2[4];

				QuatMultiply(bone1.m_Quat.Data(), modifier->RotOffset1, rotation1);
				QuatMultiply(bone2.m_Quat.Data(), modifier->RotOffset2, rotation2);
				QuatSlerp(rotation2, rotation1, modifier->RotationInfluence1, result.m_Quat.Data());
			}

			ApplyEntitySpaceTransform(modifier, skeletonComponent, &result);
		}

		enum BoneAxis
		{
			BoneAxisNegativeZ = -3,
			BoneAxisNegativeY = -2,
			BoneAxisNegativeX = -1,
			BoneAxisX = 1,
			BoneAxisY = 2,
			BoneAxisZ = 3
		};

		struct AnvilLookAtModifier : BoneModifierData
		{
			void* UpNode;
			void* LookAtBone;
			float LookAtPosOffset[4];
			float MinAngle;
			float MaxAngle;
			int LookAtUsedAxis;
			int UpUsedAxis;
			int ParentUpAxis;
			int ClampedRotationAxis;
			int ClampedRotationReferenceVector;
			BoneHandle UpNodeInstance;
			BoneHandle LookAtBoneInstance;
		};

		void __cdecl AnvilLookAtConstructor(void* memory)
		{
			AnvilLookAtModifier* modifier = (AnvilLookAtModifier*)memory;

			ConstructBase(memory, &AnvilLookAtClass, sizeof(AnvilLookAtModifier));
			new (&modifier->UpNodeInstance) BoneHandle();
			new (&modifier->LookAtBoneInstance) BoneHandle();

			modifier->MinAngle = -HalfPi;
			modifier->MaxAngle = HalfPi;
			modifier->LookAtUsedAxis = BoneAxisX;
			modifier->UpUsedAxis = BoneAxisZ;
			modifier->ParentUpAxis = BoneAxisZ;
			modifier->ClampedRotationAxis = 0;
			modifier->ClampedRotationReferenceVector = BoneAxisX;
		}

		void* __fastcall AnvilLookAtDestructor(AnvilLookAtModifier* modifier, void* edx, char flags)
		{
			modifier->UpNodeInstance.~BoneHandle();
			modifier->LookAtBoneInstance.~BoneHandle();

			return DestroyBase(modifier, flags);
		}

		void __fastcall AnvilLookAtFastLoad(AnvilLookAtModifier* modifier, void* edx, FastLoadSerializer* serializer)
		{
			CustomClasses::StreamReader reader(serializer);

			FastLoadBase(modifier, serializer);
			ReadBonePointer(serializer, &modifier->UpNode);
			ReadBonePointer(serializer, &modifier->LookAtBone);
			reader.ReadBytes(modifier->LookAtPosOffset, sizeof(modifier->LookAtPosOffset));
			modifier->MinAngle = reader.ReadFloat();
			modifier->MaxAngle = reader.ReadFloat();
			modifier->LookAtUsedAxis = (int)reader.ReadU32();
			modifier->UpUsedAxis = (int)reader.ReadU32();
			modifier->ParentUpAxis = (int)reader.ReadU32();
			modifier->ClampedRotationAxis = (int)reader.ReadU32();
			modifier->ClampedRotationReferenceVector = (int)reader.ReadU32();
		}

		void* __fastcall AnvilLookAtDuplicate(AnvilLookAtModifier* modifier, void* edx, void* to, int mode)
		{
			AnvilLookAtModifier* copy = (AnvilLookAtModifier*)DuplicateObject(&AnvilLookAtClass, to);

			DuplicateBase(modifier, copy, mode);
			CopyBonePointer(&copy->UpNode, modifier->UpNode);
			CopyBonePointer(&copy->LookAtBone, modifier->LookAtBone);
			memcpy(copy->LookAtPosOffset, modifier->LookAtPosOffset, sizeof(copy->LookAtPosOffset));
			copy->MinAngle = modifier->MinAngle;
			copy->MaxAngle = modifier->MaxAngle;
			copy->LookAtUsedAxis = modifier->LookAtUsedAxis;
			copy->UpUsedAxis = modifier->UpUsedAxis;
			copy->ParentUpAxis = modifier->ParentUpAxis;
			copy->ClampedRotationAxis = modifier->ClampedRotationAxis;
			copy->ClampedRotationReferenceVector = modifier->ClampedRotationReferenceVector;

			return copy;
		}

		ClassDescriptor* __cdecl AnvilLookAtGetClassDescriptor()
		{
			return &AnvilLookAtClass.Descriptor;
		}

		void __fastcall AnvilLookAtInit(AnvilLookAtModifier* modifier, void* edx, SkeletonComponent* skeletonComponent)
		{
			InitBase(modifier, skeletonComponent);
			modifier->UpNodeInstance.InitFromBone(skeletonComponent, (Bone*)modifier->UpNode);
			modifier->LookAtBoneInstance.InitFromBone(skeletonComponent, (Bone*)modifier->LookAtBone);
		}

		void AxisVector(int axis, float* result)
		{
			int index = (axis < 0 ? -axis : axis) - 1;

			result[0] = 0.0f;
			result[1] = 0.0f;
			result[2] = 0.0f;

			if (index < 0 || index > 2)
			{
				return;
			}

			result[index] = axis < 0 ? -1.0f : 1.0f;
		}


		// G4 ClampVectorRotationAroundAxis
		void ClampVectorRotationAroundAxis(const float* axis, const float* reference, float minAngle, float maxAngle, float* direction)
		{
			float cross[3];
			Cross(direction, axis, cross);

			if (Length(cross) <= 1e-5f)
			{
				return;
			}

			float along = Dot(axis, direction);
			float projected[3] =
			{
				direction[0] - along * axis[0],
				direction[1] - along * axis[1],
				direction[2] - along * axis[2]
			};

			if (!Normalize(projected))
			{
				return;
			}

			float cosine = Dot(projected, reference);
			cosine = cosine < -1.0f ? -1.0f : (cosine > 1.0f ? 1.0f : cosine);

			float angle = acosf(cosine);
			float side[3];
			Cross(reference, projected, side);

			if (Dot(side, axis) < 0.0f)
			{
				angle = -angle;
			}

			float clamped = angle < minAngle ? minAngle : (angle > maxAngle ? maxAngle : angle);

			if (clamped == angle)
			{
				return;
			}

			float rotation[4];
			float rotated[3];

			QuatFromAxisAngle(axis, clamped - angle, rotation);
			QuatRotate(rotation, direction, rotated);
			Copy3(rotated, direction);
		}

		void __fastcall AnvilLookAtUpdate(AnvilLookAtModifier* modifier, void* edx, const float* boneMatrix, unsigned int index, SkeletonComponent* skeletonComponent, float dt, unsigned int flags)
		{
			if (!modifier->Owner || !modifier->LookAtBone)
			{
				return;
			}

			PosQuat own;
			PosQuat lookAt;
			PosQuat father;

			modifier->OwnerInstance.GetEntitySpaceTransform(skeletonComponent, &own.m_Pos, &own.m_Quat);
			modifier->LookAtBoneInstance.GetEntitySpaceTransform(skeletonComponent, &lookAt.m_Pos, &lookAt.m_Quat);

			bool hasFather = ((Bone*)modifier->Owner)->m_FatherBone != nullptr;

			if (hasFather)
			{
				GetFatherEntitySpaceTransform(&modifier->OwnerInstance, skeletonComponent, &father);
			}
			else
			{
				memset(&father, 0, sizeof(father));
				father.m_Quat[3] = 1.0f;
			}

			float offset[3];
			QuatRotate(lookAt.m_Quat.Data(), modifier->LookAtPosOffset, offset);

			float direction[3] =
			{
				lookAt.m_Pos[0] + offset[0] - own.m_Pos[0],
				lookAt.m_Pos[1] + offset[1] - own.m_Pos[1],
				lookAt.m_Pos[2] + offset[2] - own.m_Pos[2]
			};

			if (Dot(direction, direction) < 1e-6f)
			{
				direction[0] = 1.0f;
				direction[1] = 0.0f;
				direction[2] = 0.0f;
			}

			if (modifier->ClampedRotationAxis != 0)
			{
				int axisIndex = modifier->ClampedRotationAxis < 0 ? -modifier->ClampedRotationAxis : modifier->ClampedRotationAxis;
				int referenceIndex = modifier->ClampedRotationReferenceVector < 0 ? -modifier->ClampedRotationReferenceVector : modifier->ClampedRotationReferenceVector;
				float axisLocal[3];
				float referenceLocal[3];

				AxisVector(modifier->ClampedRotationAxis, axisLocal);
				AxisVector(modifier->ClampedRotationReferenceVector, referenceLocal);

				if (referenceIndex == axisIndex)
				{
					referenceLocal[referenceIndex - 1] = 0.0f;
					referenceLocal[axisIndex % 3] = 1.0f;
				}

				float axis[3];
				float reference[3];

				QuatRotate(father.m_Quat.Data(), axisLocal, axis);
				QuatRotate(father.m_Quat.Data(), referenceLocal, reference);
				ClampVectorRotationAroundAxis(axis, reference, modifier->MinAngle, modifier->MaxAngle, direction);
			}

			float look[3];
			Copy3(direction, look);
			Normalize(look);

			float side[3] = { 0.0f, 0.0f, 0.0f };

			if (modifier->UpNode)
			{
				PosQuat up;
				modifier->UpNodeInstance.GetEntitySpacePosition(skeletonComponent, &up.m_Pos);

				float toUp[3] =
				{
					up.m_Pos[0] - own.m_Pos[0],
					up.m_Pos[1] - own.m_Pos[1],
					up.m_Pos[2] - own.m_Pos[2]
				};

				Cross(toUp, look, side);
			}

			if (Dot(side, side) <= 1e-5f)
			{
				int parentUp = modifier->ParentUpAxis < 0 ? -modifier->ParentUpAxis : modifier->ParentUpAxis;
				float baseLocal[3] = { 0.0f, 0.0f, 0.0f };
				float base[3];

				baseLocal[parentUp == 1 ? 0 : (parentUp == 2 ? 1 : 2)] = 1.0f;
				QuatRotate(hasFather ? father.m_Quat.Data() : own.m_Quat.Data(), baseLocal, base);
				Cross(base, look, side);

				if (modifier->ParentUpAxis < 0)
				{
					Negate(side, side);
				}
			}

			float up[3];

			Normalize(side);
			Cross(look, side, up);

			float L[3];
			float S[3];
			float U[3];
			float nL[3];
			float nS[3];
			float nU[3];

			Copy3(look, L);
			Copy3(side, S);
			Copy3(up, U);
			Negate(L, nL);
			Negate(S, nS);
			Negate(U, nU);

			const float* rows[3] = { L, S, U };
			int upAxis = modifier->UpUsedAxis;

			switch (modifier->LookAtUsedAxis)
			{
			case BoneAxisX:
				rows[0] = L;

				if (upAxis == BoneAxisY)
				{
					rows[1] = U;
					rows[2] = nS;
				}
				else if (upAxis == BoneAxisNegativeZ)
				{
					rows[1] = nS;
					rows[2] = nU;
				}
				else if (upAxis == BoneAxisNegativeY)
				{
					rows[1] = nU;
					rows[2] = S;
				}
				else
				{
					rows[1] = S;
					rows[2] = U;
				}
				break;

			case BoneAxisY:
				rows[1] = L;

				if (upAxis == BoneAxisX)
				{
					rows[0] = U;
					rows[2] = S;
				}
				else if (upAxis == BoneAxisNegativeX)
				{
					rows[0] = nU;
					rows[2] = nS;
				}
				else if (upAxis == BoneAxisNegativeZ)
				{
					rows[0] = S;
					rows[2] = nU;
				}
				else
				{
					rows[0] = nS;
					rows[2] = U;
				}
				break;

			case BoneAxisZ:
				rows[2] = L;

				if (upAxis == BoneAxisX)
				{
					rows[0] = U;
					rows[1] = nS;
				}
				else if (upAxis == BoneAxisNegativeX)
				{
					rows[0] = nU;
					rows[1] = S;
				}
				else if (upAxis == BoneAxisNegativeY)
				{
					rows[0] = nS;
					rows[1] = nU;
				}
				else
				{
					rows[0] = S;
					rows[1] = U;
				}
				break;

			case BoneAxisNegativeX:
				rows[0] = nL;

				if (upAxis == BoneAxisY)
				{
					rows[1] = U;
					rows[2] = S;
				}
				else if (upAxis == BoneAxisNegativeZ)
				{
					rows[1] = S;
					rows[2] = nU;
				}
				else if (upAxis == BoneAxisNegativeY)
				{
					rows[1] = nU;
					rows[2] = nS;
				}
				else
				{
					rows[1] = nS;
					rows[2] = U;
				}
				break;

			case BoneAxisNegativeY:
				rows[1] = nL;

				if (upAxis == BoneAxisX || upAxis == BoneAxisNegativeX)
				{
					rows[0] = U;
					rows[2] = nS;
				}
				else
				{
					rows[0] = S;
					rows[2] = U;
				}
				break;

			case BoneAxisNegativeZ:
				rows[2] = nL;

				if (upAxis == BoneAxisX)
				{
					rows[0] = U;
					rows[1] = S;
				}
				else if (upAxis == BoneAxisNegativeX)
				{
					rows[0] = nU;
					rows[1] = nS;
				}
				else if (upAxis == BoneAxisNegativeY)
				{
					rows[0] = S;
					rows[1] = nU;
				}
				else
				{
					rows[0] = nS;
					rows[1] = U;
				}
				break;

			default:
				return;
			}

			PosQuat result;

			memcpy(result.m_Pos.Data(), own.m_Pos.Data(), sizeof(result.m_Pos));
			QuatFromBasis(rows[0], rows[1], rows[2], result.m_Quat.Data());

			ApplyEntitySpaceTransform(modifier, skeletonComponent, &result);
		}

		struct SplineConstraintModifier : BoneModifierData
		{
			float CurrentRatio;
			void* SplineBones[3];
			float SplineBoneRatios[3];
			BoneHandle SplineBoneInstances[3];
		};

		void __cdecl SplineConstraintConstructor(void* memory)
		{
			SplineConstraintModifier* modifier = (SplineConstraintModifier*)memory;

			ConstructBase(memory, &SplineConstraintClass, sizeof(SplineConstraintModifier));

			for (int i = 0; i < 3; i++)
			{
				new (&modifier->SplineBoneInstances[i]) BoneHandle();
			}

			modifier->SplineBoneRatios[0] = 0.0f;
			modifier->SplineBoneRatios[1] = 0.5f;
			modifier->SplineBoneRatios[2] = 1.0f;
		}

		void* __fastcall SplineConstraintDestructor(SplineConstraintModifier* modifier, void* edx, char flags)
		{
			for (int i = 0; i < 3; i++)
			{
				modifier->SplineBoneInstances[i].~BoneHandle();
			}

			return DestroyBase(modifier, flags);
		}

		void __fastcall SplineConstraintFastLoad(SplineConstraintModifier* modifier, void* edx, FastLoadSerializer* serializer)
		{
			CustomClasses::StreamReader reader(serializer);

			FastLoadBase(modifier, serializer);
			modifier->CurrentRatio = reader.ReadFloat();

			for (int i = 0; i < 3; i++)
			{
				ReadBonePointer(serializer, &modifier->SplineBones[i]);
			}

			for (int i = 0; i < 3; i++)
			{
				modifier->SplineBoneRatios[i] = reader.ReadFloat();
			}
		}

		void* __fastcall SplineConstraintDuplicate(SplineConstraintModifier* modifier, void* edx, void* to, int mode)
		{
			SplineConstraintModifier* copy = (SplineConstraintModifier*)DuplicateObject(&SplineConstraintClass, to);

			DuplicateBase(modifier, copy, mode);
			copy->CurrentRatio = modifier->CurrentRatio;

			for (int i = 0; i < 3; i++)
			{
				CopyBonePointer(&copy->SplineBones[i], modifier->SplineBones[i]);
				copy->SplineBoneRatios[i] = modifier->SplineBoneRatios[i];
			}

			return copy;
		}

		ClassDescriptor* __cdecl SplineConstraintGetClassDescriptor()
		{
			return &SplineConstraintClass.Descriptor;
		}

		void __fastcall SplineConstraintInit(SplineConstraintModifier* modifier, void* edx, SkeletonComponent* skeletonComponent)
		{
			InitBase(modifier, skeletonComponent);

			for (int i = 0; i < 3; i++)
			{
				modifier->SplineBoneInstances[i].InitFromBone(skeletonComponent, (Bone*)modifier->SplineBones[i]);
			}
		}

		void __fastcall SplineConstraintUpdate(SplineConstraintModifier* modifier, void* edx, const float* boneMatrix, unsigned int index, SkeletonComponent* skeletonComponent, float dt, unsigned int flags)
		{
			if (!modifier->Owner || !modifier->SplineBones[0] || !modifier->SplineBones[1] || !modifier->SplineBones[2])
			{
				return;
			}

			const float* ratios = modifier->SplineBoneRatios;
			float interval[2] = { ratios[1] - ratios[0], ratios[2] - ratios[1] };

			if (interval[0] <= Epsilon || interval[1] <= Epsilon)
			{
				return;
			}

			PosQuat bones[3];
			float P[3][3];

			for (int i = 0; i < 3; i++)
			{
				modifier->SplineBoneInstances[i].GetEntitySpaceTransform(skeletonComponent, &bones[i].m_Pos, &bones[i].m_Quat);
				Copy3(bones[i].m_Pos.Data(), P[i]);
			}

			float B[2][3];
			float C[3][3];
			float D[2][3];
			float total = ratios[2] - ratios[0];

			for (int k = 0; k < 3; k++)
			{
				float startTangent = P[1][k] - P[0][k];
				float endTangent = P[2][k] - P[1][k];
				float alpha[3];
				float ell[3];
				float mu[2];
				float z[3];

				alpha[0] = 3.0f * ((P[1][k] - P[0][k]) / interval[0] - startTangent);
				alpha[1] = 3.0f * (P[2][k] * interval[0] - P[1][k] * total + P[0][k] * interval[1]) / (interval[0] * interval[1]);
				alpha[2] = 3.0f * (endTangent - (P[2][k] - P[1][k]) / interval[1]);

				ell[0] = 2.0f * interval[0];
				mu[0] = 0.5f;
				z[0] = alpha[0] / ell[0];

				ell[1] = 2.0f * total - interval[0] * mu[0];
				mu[1] = interval[1] / ell[1];
				z[1] = (alpha[1] - interval[0] * z[0]) / ell[1];

				ell[2] = interval[1] * (2.0f - mu[1]);
				z[2] = (alpha[2] - interval[1] * z[1]) / ell[2];

				C[2][k] = z[2];

				for (int i = 1; i >= 0; i--)
				{
					C[i][k] = z[i] - mu[i] * C[i + 1][k];
					B[i][k] = (P[i + 1][k] - P[i][k]) / interval[i] - interval[i] * (C[i + 1][k] + 2.0f * C[i][k]) / 3.0f;
					D[i][k] = (C[i + 1][k] - C[i][k]) / (3.0f * interval[i]);
				}
			}

			int segment;
			float t;

			if (modifier->CurrentRatio <= ratios[0])
			{
				segment = 0;
				t = 0.0f;
			}
			else if (modifier->CurrentRatio >= ratios[2])
			{
				segment = 1;
				t = interval[1];
			}
			else
			{
				segment = modifier->CurrentRatio < ratios[1] ? 0 : 1;
				t = modifier->CurrentRatio - ratios[segment];
			}

			PosQuat result;

			for (int k = 0; k < 3; k++)
			{
				result.m_Pos[k] = P[segment][k] + ((D[segment][k] * t + C[segment][k]) * t + B[segment][k]) * t;
			}

			result.m_Pos[3] = 0.0f;
			QuatSlerp(bones[segment].m_Quat.Data(), bones[segment + 1].m_Quat.Data(), t / interval[segment], result.m_Quat.Data());

			ApplyEntitySpaceTransform(modifier, skeletonComponent, &result);
		}
	}

	void RegisterPoseModifiers()
	{
		RegisterModifier(&RollBoneClass, "RollBoneModifier", sizeof(RollBoneModifier), RollBoneConstructor,
			(uintptr_t)RollBoneDestructor, (uintptr_t)RollBoneFastLoad, (uintptr_t)RollBoneDuplicate, (uintptr_t)RollBoneGetClassDescriptor, (uintptr_t)RollBoneInit, (uintptr_t)RollBoneUpdate);

		RegisterModifier(&CompressClass, "CompressBoneModifier", sizeof(CompressBoneModifier), CompressConstructor,
			(uintptr_t)CompressDestructor, (uintptr_t)CompressFastLoad, (uintptr_t)CompressDuplicate, (uintptr_t)CompressGetClassDescriptor, (uintptr_t)CompressInit, (uintptr_t)CompressUpdate);

		RegisterModifier(&AnvilLookAtClass, "AnvilLookAtBoneModifier", sizeof(AnvilLookAtModifier), AnvilLookAtConstructor,
			(uintptr_t)AnvilLookAtDestructor, (uintptr_t)AnvilLookAtFastLoad, (uintptr_t)AnvilLookAtDuplicate, (uintptr_t)AnvilLookAtGetClassDescriptor, (uintptr_t)AnvilLookAtInit, (uintptr_t)AnvilLookAtUpdate);

		RegisterModifier(&SplineConstraintClass, "SplineConstraintModifier", sizeof(SplineConstraintModifier), SplineConstraintConstructor,
			(uintptr_t)SplineConstraintDestructor, (uintptr_t)SplineConstraintFastLoad, (uintptr_t)SplineConstraintDuplicate, (uintptr_t)SplineConstraintGetClassDescriptor, (uintptr_t)SplineConstraintInit, (uintptr_t)SplineConstraintUpdate);
	}
}
