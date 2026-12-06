#pragma once

#include "..\..\..\Global.h"
#include "..\Entity.h"
#include "Component.h"
#include "..\..\..\GraphicObject.h"

class GraphicObjectInstanceData;

class VisualComponent : public Component
{
public:
	inline static ClassDescriptor* GetStaticClassDescriptor()
	{
		return Hook::CallCdeclMethod<ClassDescriptor*>(0x00961CE0);
	}

	inline int SetEnabled(bool enabled)
	{
		return Component::SetEnabled(enabled);
	}
};

class Visual : public VisualComponent
{
public:
	class Flags
	{
		WORD m_CopyObjectOnDuplicate : 1;
		WORD m_HasPerPixelLighting : 1;
		WORD m_HasPerVertexLighting : 1;
		WORD m_Hidden : 1;
		WORD m_IsProxy : 1;
		WORD m_IsOcclusionQueryProxy : 1;
		WORD m_IsOcclusionDepthWriteProxy : 1;
		WORD m_CanBeOccluder : 1;
		WORD m_CanBeReflected : 1;
		WORD m_CanBeShadowcaster : 1;
		WORD m_DisplayOrder : 4;
	};

	Reference m_Object;
	GraphicObjectInstanceData* m_InstanceData;
	eMirrorAxis m_MirrorAxis;
	float m_FloorOffsetFromPivot;
	float m_FloorOffsetBias;
	Flags m_Flags;

	inline static ClassDescriptor* GetStaticClassDescriptor()
	{
		return Hook::CallCdeclMethod<ClassDescriptor*>(0x00871C60);
	}

	inline int SetEnabled(bool enabled)
	{
		return Component::SetEnabled(enabled);
	}

	inline bool GetEnabled()
	{
		return (m_ObjectFlags & 0x4000000) != 0;
	}
};
