#pragma once

#include "CoreTypes.h"
#include "GameEnums.h"
#include "GraphicsTypes.h"
#include "GameTypes.h"
#include "HookMath.h"
#include "BinaryTools/BinaryReader.h"
#include "BinaryTools/BinaryWriter.h"

namespace Global
{
	int __fastcall GetCRC32(const char* value);
	int __fastcall GetFastLoadDataStream();
	HookMath::Transform* __cdecl ConvertToGFXViewMatrix(HookMath::Transform* deviceMatrix, HookMath::Transform* engineMatrix);

	template<typename T>
	struct is_pointer { static const bool value = false; };

	template<typename T>
	struct is_pointer<T*> { static const bool value = true; };
}

namespace Global::RangedWeaponLoadedAmmoCountData
{
	int* __fastcall InplaceConstructor(int* addr, int a2);
}

namespace Global::ClassManager
{
	static int* m_ClassManager;

	ClassDescriptor* __fastcall GetClass(unsigned int ClassHash);
	ClassDescriptor* __fastcall GetClassByName(const char* ClassName);
}

namespace SerializationHelpers
{
	BigArray<BYTE>* SaveObjectToMemory(Object* object, IDSerializationType type, bool compress);
}
