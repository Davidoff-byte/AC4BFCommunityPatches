#include "Global.h"

namespace Global
{
	int __fastcall GetCRC32(const char* value)
	{
		return Hook::CallCdeclMethod<int, const char*>(0x00A061D0, value);
	}

	int __fastcall GetFastLoadDataStream()
	{
		return Hook::CallStdMethod<int>(0x00A3FB90);
	}

	HookMath::Transform* __cdecl ConvertToGFXViewMatrix(HookMath::Transform* deviceMatrix, HookMath::Transform* engineMatrix)
	{
		return Hook::CallCdeclMethod<HookMath::Transform*, HookMath::Transform*, HookMath::Transform*>(0x852B30, deviceMatrix, engineMatrix);
	}
}

namespace Global::ClassManager
{
	ClassDescriptor* __fastcall GetClass(unsigned int ClassHash)
	{
		if (!m_ClassManager)
		{
			m_ClassManager = (int*)0x04DD9920;
		}

		return Hook::CallClassMethod<ClassDescriptor*, int, unsigned int>(0x00A33F00, *m_ClassManager, ClassHash);
	}

	ClassDescriptor* __fastcall GetClassByName(const char* ClassName)
	{
		if (!m_ClassManager)
		{
			m_ClassManager = (int*)0x04DD9920;
		}

		int Hash = Global::GetCRC32(ClassName);

		return Hook::CallClassMethod<ClassDescriptor*, int, unsigned int>(0x00A33F00, *m_ClassManager, Hash);
	}
}

namespace Global::RangedWeaponLoadedAmmoCountData
{
	int* __fastcall InplaceConstructor(int* addr, int a2)
	{
		return Hook::CallClassMethod<int*, int*, int>(0x00A062A0, addr, a2);
	}
}

ObjectID __thiscall ManagedObject::GetObjectID()
{
	return Hook::CallClassMethod<ObjectID, ManagedObject*>(0x009F0B50, this);
}

namespace SerializationHelpers
{
	BigArray<BYTE>* SaveObjectToMemory(Object* object, IDSerializationType type, bool compress)
	{
		BigArray<BYTE>* buffer = (BigArray<BYTE>*)Memory::Allocate(16, 16);
		void* data = Memory::Allocate(4096, 16);
		buffer->Set(data, 4096, 4096, true, true);

		Hook::CallCdeclMethod<void, Object*, BigArray<BYTE>*, IDSerializationType, bool>(0x00A473F0, object, buffer, type, compress);

		return buffer;
	}
}