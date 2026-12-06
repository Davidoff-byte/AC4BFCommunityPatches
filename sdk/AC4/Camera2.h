#pragma once

#include "Global.h"
#include "HookMath.h"

class Camera2 : public ManagedObject
{
public:
	class CameraFlags
	{
	public:
		BYTE m_RecordCameraOnDeactivate : 1;
		BYTE m_CinematicMode : 1;
		BYTE m_CameraFinished : 1;
		BYTE m_UseNPCHide : 1;
		BYTE m_HideMainCharacter : 1;
		BYTE m_IsMenuCamera : 1;
	};

	HookMath::Vector4 m_Position;
	HookMath::Quaternion m_Orientation;
	float m_DefaultFOV;
	float m_FOV;
	void* m_Target;
	Reference m_TargetRef;
	void* m_CameraCustomization;
	float m_NPCHideDistance;
	SmallArray<void*> m_SerializedCameraModifiers;
	float m_DepthOfFieldIntensity;
	float m_DOFNearPlaneDistanceFactor;
	float m_DOFFarPlaneDistanceFactor;
	float m_UpdateTime;
	void* m_LastTarget;
	CameraFlags m_CameraFlags;
	bool m_EnableDepthOfField;
	bool m_IsInsert;
	BYTE m_ProceduralPolarCurveModifierIndex;
	void* m_VariableDataStream;

public:
	inline static Camera2* GetCurrentCamera()
	{
		return Hook::CallCdeclMethod<Camera2*>(0x00413B30);
	}

	inline static void SetCurrentCamera(int* nextCamera, bool fromTransition)
	{
		Hook::CallCdeclMethod<void, int*, bool>(0x00420F30, nextCamera, fromTransition);
	}

	inline static void GetViewDir(HookMath::Vector4* outDir)
	{
		*outDir = { 0.0f, 1.0f, 0.0f, 1.0f };

		if (Camera2* camera = GetCurrentCamera())
		{
			HookMath::Vector3 CameraLook;
			CameraLook.x = 0.0f;
			CameraLook.y = 1.0f;
			CameraLook.z = 0.0f;
			CameraLook = camera->m_Orientation * CameraLook;

			outDir->x = CameraLook.x;
			outDir->y = CameraLook.y;
			outDir->z = CameraLook.z;
			outDir->w = 1.0f;
		}
	}
};
