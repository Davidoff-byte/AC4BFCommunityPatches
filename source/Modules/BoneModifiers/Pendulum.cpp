// Mostly copied from the Mirage build. The code for these modifiers hasn't changed since AC1

#include "BoneModifiers.h"

#include <cmath>
#include <cstring>

namespace BoneModifiers
{
	namespace
	{
		struct PendulumBoneModifier : BoneModifierData
		{
			int GravityAxis;
			float GravityScale;
			float Mass;
			float Friction;
			float AirFriction;
			float Length;
			float FakeCentrifugalForce;
			float ZMinAngle;
			float ZMaxAngle;
			float YMinAngle;
			float YMaxAngle;
			float SpringBack;
			float SpringCoefficient;
			float ParentForceAttenuator;
			float WindScale;

			int Initialized;
			float Rotation[4];
			float VelocityY;
			float VelocityZ;
			float PreviousWorldPosition[3];
			float PreviousWorldVelocity[3];
			float Gravity[3];
		};

		ModifierClass PendulumClass;

		enum PendulumGravitySpace
		{
			PendulumGravityLocal = 0,
			PendulumGravityGlobalShared = 1
		};

		const float PendulumEpsilon = 0.00001f;
		const float PendulumTeleportSpeed = 30.0f;
		const float PendulumReferenceFrameRate = 30.0f;

		void __cdecl PendulumConstructor(void* memory)
		{
			PendulumBoneModifier* modifier = (PendulumBoneModifier*)memory;

			ConstructBase(memory, &PendulumClass, sizeof(PendulumBoneModifier));

			modifier->GravityAxis = PendulumGravityGlobalShared;
			modifier->GravityScale = -9.8f;
			modifier->Mass = 0.5f;
			modifier->Friction = 0.01f;
			modifier->Length = 20.0f;
			modifier->ZMinAngle = -0.34906587f;
			modifier->ZMaxAngle = 0.34906587f;
			modifier->YMinAngle = -0.34906587f;
			modifier->YMaxAngle = 0.34906587f;
			modifier->SpringCoefficient = 0.1f;
			modifier->ParentForceAttenuator = 0.001f;
			modifier->WindScale = 1.0f;
			modifier->Rotation[3] = 1.0f;
		}

		void* __fastcall PendulumDestructor(PendulumBoneModifier* modifier, void* edx, char flags)
		{
			return DestroyBase(modifier, flags);
		}

		void __fastcall PendulumFastLoad(PendulumBoneModifier* modifier, void* edx, FastLoadSerializer* serializer)
		{
			CustomClasses::StreamReader reader(serializer);

			FastLoadBase(modifier, serializer);

			modifier->GravityAxis = (int)reader.ReadU32();
			modifier->GravityScale = reader.ReadFloat();
			modifier->Mass = reader.ReadFloat();
			modifier->Friction = reader.ReadFloat();
			modifier->AirFriction = reader.ReadFloat();
			modifier->Length = reader.ReadFloat();
			modifier->FakeCentrifugalForce = reader.ReadFloat();
			modifier->ZMinAngle = reader.ReadFloat();
			modifier->ZMaxAngle = reader.ReadFloat();
			modifier->YMinAngle = reader.ReadFloat();
			modifier->YMaxAngle = reader.ReadFloat();
			modifier->SpringBack = reader.ReadFloat();
			modifier->SpringCoefficient = reader.ReadFloat();
			modifier->ParentForceAttenuator = reader.ReadFloat();
			modifier->WindScale = reader.ReadFloat();
		}

		void* __fastcall PendulumDuplicate(PendulumBoneModifier* modifier, void* edx, void* to, int mode)
		{
			PendulumBoneModifier* copy = (PendulumBoneModifier*)DuplicateObject(&PendulumClass, to);

			DuplicateBase(modifier, copy, mode);

			memcpy(&copy->GravityAxis, &modifier->GravityAxis, (BYTE*)&modifier->Initialized - (BYTE*)&modifier->GravityAxis);

			return copy;
		}

		ClassDescriptor* __cdecl PendulumGetClassDescriptor()
		{
			return &PendulumClass.Descriptor;
		}

		void __fastcall PendulumInit(PendulumBoneModifier* modifier, void* edx, SkeletonComponent* skeletonComponent)
		{
			InitBase(modifier, skeletonComponent);

			modifier->Initialized = 0;
			modifier->Rotation[0] = 0.0f;
			modifier->Rotation[1] = 0.0f;
			modifier->Rotation[2] = 0.0f;
			modifier->Rotation[3] = 1.0f;
			modifier->VelocityY = 0.0f;
			modifier->VelocityZ = 0.0f;
			modifier->SpringBack = 0.0f;
			modifier->Gravity[0] = 0.0f;
			modifier->Gravity[1] = 0.0f;
			modifier->Gravity[2] = modifier->GravityScale * modifier->Mass;
		}

		void QuatToRotationVector(const float* q, float* result)
		{
			float w = q[3] < -1.0f ? -1.0f : (q[3] > 1.0f ? 1.0f : q[3]);
			float angle = 2.0f * acosf(w);
			float s = sqrtf(1.0f - w * w);

			if (s < PendulumEpsilon)
			{
				result[0] = 0.0f;
				result[1] = 0.0f;
				result[2] = 0.0f;

				return;
			}

			result[0] = q[0] / s * angle;
			result[1] = q[1] / s * angle;
			result[2] = q[2] / s * angle;
		}

		void QuatFromRotationVector(const float* rotation, float* result)
		{
			float axis[3] = { rotation[0], rotation[1], rotation[2] };
			float angle = Length(axis);

			if (angle <= PendulumEpsilon)
			{
				result[0] = 0.0f;
				result[1] = 0.0f;
				result[2] = 0.0f;
				result[3] = 1.0f;

				return;
			}

			axis[0] /= angle;
			axis[1] /= angle;
			axis[2] /= angle;

			QuatFromAxisAngle(axis, angle, result);
		}

		void WorldToRestFrame(const float* boneMatrix, const float* vector, float* result)
		{
			MatrixInverseRotate(boneMatrix, vector, result);
		}

		void __fastcall PendulumUpdate(PendulumBoneModifier* modifier, void* edx, const float* boneMatrix, unsigned int index, SkeletonComponent* skeletonComponent, float dt, unsigned int flags)
		{
			if (!modifier->Owner || !boneMatrix)
			{
				return;
			}

			PosQuat own;
			modifier->OwnerInstance.GetEntitySpaceTransform(skeletonComponent, &own.m_Pos, &own.m_Quat);

			const float* worldPosition = boneMatrix + 12;

			if (!modifier->Initialized)
			{
				memcpy(modifier->PreviousWorldPosition, worldPosition, sizeof(modifier->PreviousWorldPosition));
				memset(modifier->PreviousWorldVelocity, 0, sizeof(modifier->PreviousWorldVelocity));
				modifier->Initialized = 1;
			}

			if (dt > PendulumEpsilon)
			{
				float steps = dt * PendulumReferenceFrameRate;
				float velocity[3];
				float acceleration[3];

				for (int i = 0; i < 3; i++)
				{
					velocity[i] = (worldPosition[i] - modifier->PreviousWorldPosition[i]) / dt;
				}

				if (Length(velocity) > PendulumTeleportSpeed)
				{
					memcpy(modifier->PreviousWorldPosition, worldPosition, sizeof(modifier->PreviousWorldPosition));
					memset(velocity, 0, sizeof(velocity));
				}

				for (int i = 0; i < 3; i++)
				{
					acceleration[i] = (velocity[i] - modifier->PreviousWorldVelocity[i]) / dt;
				}

				memcpy(modifier->PreviousWorldVelocity, velocity, sizeof(velocity));
				memcpy(modifier->PreviousWorldPosition, worldPosition, sizeof(modifier->PreviousWorldPosition));

				float rest[3];
				float velocityLocal[3];
				float accelerationLocal[3];
				float gravityLocal[3];

				WorldToRestFrame(boneMatrix, velocity, rest);
				QuatInverseRotate(modifier->Rotation, rest, velocityLocal);

				WorldToRestFrame(boneMatrix, acceleration, rest);
				QuatInverseRotate(modifier->Rotation, rest, accelerationLocal);

				if (modifier->GravityAxis == PendulumGravityGlobalShared)
				{
					WorldToRestFrame(boneMatrix, modifier->Gravity, rest);
					QuatInverseRotate(modifier->Rotation, rest, gravityLocal);
				}
				else
				{
					float rowLength = Length(boneMatrix);
					float scale = modifier->GravityScale * modifier->Mass / (rowLength > PendulumEpsilon ? rowLength : 1.0f);

					gravityLocal[0] = boneMatrix[0] * scale;
					gravityLocal[1] = boneMatrix[1] * scale;
					gravityLocal[2] = boneMatrix[2] * scale;
				}

				float restAxis[3] = { 1.0f, 0.0f, 0.0f };
				float restAxisLocal[3];
				float spring = -modifier->GravityScale * modifier->SpringCoefficient * modifier->Mass;

				QuatInverseRotate(modifier->Rotation, restAxis, restAxisLocal);

				float airFriction = modifier->AirFriction * 5.0f;
				float force[3];

				for (int i = 0; i < 3; i++)
				{
					force[i] = gravityLocal[i] - modifier->Mass * accelerationLocal[i] * modifier->ParentForceAttenuator + restAxisLocal[i] * spring;
				}

				force[1] -= velocityLocal[1] * airFriction;
				force[2] -= velocityLocal[2] * airFriction;

				if (fabsf(modifier->Mass) > PendulumEpsilon && fabsf(modifier->Length) > PendulumEpsilon)
				{
					modifier->VelocityY += force[1] / modifier->Mass * dt / modifier->Length;
					modifier->VelocityZ += force[2] / modifier->Mass * dt / modifier->Length;
				}

				float friction = StepDamping(modifier->Friction, dt);

				modifier->VelocityY *= friction;
				modifier->VelocityZ *= friction;

				if (fabsf(modifier->VelocityY) > PendulumEpsilon || fabsf(modifier->VelocityZ) > PendulumEpsilon)
				{
					float step[3] = { 0.0f, -modifier->VelocityZ * steps, modifier->VelocityY * steps };
					float delta[4];
					float rotation[4];

					QuatFromRotationVector(step, delta);
					QuatMultiply(modifier->Rotation, delta, rotation);
					QuatNormalize(rotation);
					memcpy(modifier->Rotation, rotation, sizeof(rotation));
				}

				float rotationVector[3];
				QuatToRotationVector(modifier->Rotation, rotationVector);
				rotationVector[0] = 0.0f;

				if (rotationVector[2] < modifier->ZMinAngle)
				{
					rotationVector[2] = modifier->ZMinAngle;
					modifier->VelocityY = -(modifier->SpringBack * modifier->VelocityY);
				}
				else if (rotationVector[2] > modifier->ZMaxAngle)
				{
					rotationVector[2] = modifier->ZMaxAngle;
					modifier->VelocityY = -(modifier->SpringBack * modifier->VelocityY);
				}

				if (rotationVector[1] < modifier->YMinAngle)
				{
					rotationVector[1] = modifier->YMinAngle;
					modifier->VelocityZ = -(modifier->SpringBack * modifier->VelocityZ);
				}
				else if (rotationVector[1] > modifier->YMaxAngle)
				{
					rotationVector[1] = modifier->YMaxAngle;
					modifier->VelocityZ = -(modifier->SpringBack * modifier->VelocityZ);
				}

				QuatFromRotationVector(rotationVector, modifier->Rotation);
			}

			PosQuat result;

			memcpy(result.m_Pos.Data(), own.m_Pos.Data(), sizeof(result.m_Pos));
			QuatMultiply(own.m_Quat.Data(), modifier->Rotation, result.m_Quat.Data());

			ApplyEntitySpaceTransform(modifier, skeletonComponent, &result);
		}
	}

	void RegisterPendulumModifier()
	{
		RegisterModifier(&PendulumClass, "PendulumBoneModifier", sizeof(PendulumBoneModifier), PendulumConstructor,
			(uintptr_t)PendulumDestructor, (uintptr_t)PendulumFastLoad, (uintptr_t)PendulumDuplicate, (uintptr_t)PendulumGetClassDescriptor, (uintptr_t)PendulumInit, (uintptr_t)PendulumUpdate);
	}
}
