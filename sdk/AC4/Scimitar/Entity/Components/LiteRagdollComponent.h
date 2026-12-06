#pragma once

#include "..\..\..\Global.h"
#include "Component.h"
#include "..\LiteRagdoll\LiteRagdoll.h"

class LiteRagdollInstance;
class LiteRagdollComponent;

class LiteRagdollComponent : public Component
{
public:
	Reference m_Ragdoll;
	LiteRagdollInstance* m_RagdollInstance;

	inline static ClassDescriptor* GetStaticClassDescriptor()
	{
		return Hook::CallCdeclMethod<ClassDescriptor*>(0x00496B10);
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
