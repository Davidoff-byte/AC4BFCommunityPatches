#pragma once

// Object inspector using the game's class descriptors, see PropertyInspector.cpp

#include "GuiHelpers.h"
#include <AC4/Global.h>

namespace Inspector
{
	void ReflectDynamicSmallArrayValues(char* name, uint64_t type, uint32_t classHash, SmallArrayData* array);
	void ReflectDynamicSmallArray(char* name, char* tooltip, uint64_t type, uint32_t classHash, SmallArrayData* array);
	void ReflectBool(char* name, char* tooltip, bool* value);
	void ReflectU8(char* name, char* tooltip, BYTE* value);
	void ReflectU16(char* name, char* tooltip, WORD* value);
	void ReflectU32(char* name, char* tooltip, uint32_t* value);
	void ReflectU64(char* name, char* tooltip, uint64_t* value);
	void ReflectS8(char* name, char* tooltip, char* value);
	void ReflectS16(char* name, char* tooltip, short* value);
	void ReflectS32(char* name, char* tooltip, int32_t* value);
	void ReflectS64(char* name, char* tooltip, int64_t* value);
	void ReflectFloat(char* name, char* tooltip, float* value);
	void ReflectVector2(char* name, char* tooltip, HookMath::Vector2* value);
	void ReflectVector3(char* name, char* tooltip, HookMath::Vector3* value);
	void ReflectVector4(char* name, char* tooltip, HookMath::Vector4* value);
	void ReflectQuaternion(char* name, char* tooltip, HookMath::Quaternion* value);
	void ReflectTransform(char* name, char* tooltip, HookMath::Transform* value);
	void ReflectObjectProperty(char* name, char* tooltip, uint32_t classHash, Object* value);
	void ReflectObjectPtrProperty(char* name, char* tooltip, uint32_t classHash, Object** value);
	void ReflectBaseObjectProperty(char* name, char* tooltip, uint32_t classHash, Object* value);
	void ReflectBaseObjectPtrProperty(char* name, char* tooltip, uint32_t classHash, Object** value);

	void ReflectObjectProperty(Object* obj, bool isObject, PropertyDescriptor* property);
	void ReflectObjectProperties(Object* obj, ClassDescriptor* descriptor);
	void ReflectObjectProperties(Object* obj);
	void ReflectManagedObjectProperties(ManagedObject* obj);
	void ReflectReference(char* name, char* tooltip, Reference* ref);
	void ReflectHandle(char* name, char* tooltip, Handle* handle);
	void ReflectDisplayOptions();

	extern HandleContainer* Objects[256];

	void Init();
}
