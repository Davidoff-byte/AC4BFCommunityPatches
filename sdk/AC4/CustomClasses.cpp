// Custom class helpers, see CustomClasses.h

#include "CustomClasses.h"

#include <cstring>

namespace CustomClasses
{
	namespace
	{
		// scimitar::FastLoadSerializer::ReadFromStream, thiscall(FastLoadSerializer*)
		constexpr uintptr_t ReadFromStreamFunc = 0x9F0990;

		// Generic descriptor callbacks ManagedObject uses: Destruct = vtable[0](this, 0), ReleaseResources = jmp vtable[7]
		constexpr uintptr_t DestructForwarderAddr = 0x14E52F0;
		constexpr uintptr_t ReleaseResourcesForwarderAddr = 0xA27040;
	}

	StreamReader::StreamReader(FastLoadSerializer* serializer)
	{
		Serializer = serializer;
	}

	void StreamReader::EnsureAvailable(uint32_t size)
	{
		if (Serializer->m_CurrentDataPtr + size > Serializer->m_BufferEnd)
		{
			Hook::CallClassMethod<void, FastLoadSerializer*>(ReadFromStreamFunc, Serializer);
		}
	}

	uint8_t StreamReader::ReadU8()
	{
		EnsureAvailable(1);

		uint8_t value = *Serializer->m_CurrentDataPtr;
		Serializer->m_CurrentDataPtr += 1;

		return value;
	}

	uint32_t StreamReader::ReadU32()
	{
		EnsureAvailable(4);

		uint32_t value = *reinterpret_cast<uint32_t*>(Serializer->m_CurrentDataPtr);
		Serializer->m_CurrentDataPtr += 4;

		return value;
	}

	uint64_t StreamReader::ReadU64()
	{
		EnsureAvailable(8);

		uint64_t value = *reinterpret_cast<uint64_t*>(Serializer->m_CurrentDataPtr);
		Serializer->m_CurrentDataPtr += 8;

		return value;
	}

	float StreamReader::ReadFloat()
	{
		EnsureAvailable(4);

		float value = *reinterpret_cast<float*>(Serializer->m_CurrentDataPtr);
		Serializer->m_CurrentDataPtr += 4;

		return value;
	}

	void StreamReader::ReadBytes(void* destination, uint32_t size)
	{
		uint8_t* output = static_cast<uint8_t*>(destination);

		while (size > 0)
		{
			uint32_t available = (uint32_t)(Serializer->m_BufferEnd - Serializer->m_CurrentDataPtr);

			if (available == 0)
			{
				Hook::CallClassMethod<void, FastLoadSerializer*>(ReadFromStreamFunc, Serializer);

				available = (uint32_t)(Serializer->m_BufferEnd - Serializer->m_CurrentDataPtr);

				if (available == 0)
				{
					if (output)
					{
						memset(output, 0, size);
					}

					return;
				}
			}

			uint32_t chunk = size < available ? size : available;

			if (output)
			{
				memcpy(output, Serializer->m_CurrentDataPtr, chunk);
				output += chunk;
			}

			Serializer->m_CurrentDataPtr += chunk;
			size -= chunk;
		}
	}

	void StreamReader::Skip(uint32_t size)
	{
		ReadBytes(nullptr, size);
	}

	uint32_t StreamReader::ReadString(char* destination, uint32_t capacity)
	{
		uint32_t length = ReadU32();
		uint32_t copied = 0;

		if (length > 0)
		{
			copied = length < capacity - 1 ? length : capacity - 1;

			ReadBytes(destination, copied);
			Skip(length - copied + 1);
		}

		destination[copied] = 0;

		return length;
	}

	unsigned int ComputeClassID(const char* className)
	{
		unsigned int crc = 0xFFFFFFFF;

		for (const char* c = className; *c; c++)
		{
			crc ^= (unsigned char)*c;

			for (int bit = 0; bit < 8; bit++)
			{
				crc = (crc >> 1) ^ (0xEDB88320 & (0 - (crc & 1)));
			}
		}

		return ~crc;
	}

	uintptr_t* CreateVTable(uintptr_t baseVTable, int entryCount)
	{
		uintptr_t* vtable = new uintptr_t[entryCount];

		memcpy(vtable, reinterpret_cast<void*>(baseVTable), entryCount * sizeof(uintptr_t));

		return vtable;
	}

	void InitClassDescriptor(ClassDescriptor* descriptor, const char* className, unsigned int parentID, int classSize, unsigned int classFlags, uint8_t alignment, inplaceConstructorMemberPtr inplaceConstructor)
	{
		memset(descriptor, 0, sizeof(ClassDescriptor));

		descriptor->m_ClassName = className;
		descriptor->m_ParentID = parentID;
		descriptor->m_ClassID = ComputeClassID(className);
		descriptor->m_ClassSize = classSize;
		*reinterpret_cast<unsigned int*>(&descriptor->m_ClassFlags) = classFlags;
		descriptor->m_RangeInheritanceMin = 0x7FFF;
		descriptor->m_RangeInheritanceMax = 0x7FFF;
		descriptor->m_InplaceConstructor = inplaceConstructor;
		descriptor->m_DestructObject = reinterpret_cast<destructObjectMemberPtr>(DestructForwarderAddr);
		descriptor->m_ReleaseResourcesObject = reinterpret_cast<releaseResourcesObjectMemberPtr>(ReleaseResourcesForwarderAddr);
		descriptor->m_ClassAlignment = alignment;
	}

	void InitManagedObjectDescriptor(ClassDescriptor* descriptor, const char* className, int classSize, inplaceConstructorMemberPtr inplaceConstructor)
	{
		InitClassDescriptor(descriptor, className, ManagedObjectClassID, classSize, SeparateClassFlag, 4, inplaceConstructor);
	}
}
