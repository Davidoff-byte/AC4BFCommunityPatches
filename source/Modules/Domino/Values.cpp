// Property values as text.
//
// Handles (type 18) are a HandleContainer pointer: {object, soft refs, hard refs (bit 31 = object loaded), object id
// (64 bit, +0xC)}. A handle is set with HandleManager::CreateHandle (0xA0BDE0): the id, or 0 and the object to get its
// container, either way the container gets a soft reference that is kept for as long as the script exists.
//
// Strings (type 26) are a char pointer from the game's default allocator (SimpleStringTemplate<char>::Assign frees
// the old buffer with the allocator it came from), Memory::Allocate gives the same kind of buffer.
//
// DominoDynamic (0x28 bytes): DominoDynamicPtr {vftable, +4 Access (bit 0 write, bit 1 read), +8 DominoType
// {associated class, u16 static array size, u8 base type, u8 second type}, +0x10 data, +0x14 data owner} and +0x18 a
// DynamicProperties block holding one property "Value" of the type. The virtual Set_Internal (vftable slot 9,
// 0xA381F0 for DominoDynamic, thiscall(type, source, access, owner)) replaces the type and allocates the storage, +0x10
// then points at it. A dynamic without a type (base 63) is skipped when arguments are pulled, so every dynamic value a
// script uses needs one.

#include "Values.h"
#include <AC4/ACHook.h>
#include <AC4/HandleManager.h>
#include <AC4/Memory.h>
#include <AC4/Scimitar/World/World.h>
#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace Values
{
	namespace
	{
		// World::GetPlayer, thiscall(world)
		constexpr uintptr_t WorldGetPlayerFunc = 0x70E810;
		// scimitar::HandleManager::m_InvalidHandleContainer, what unset handles point to
		constexpr uintptr_t InvalidHandleContainerAddr = 0x4DD5F8C;

		constexpr int DynamicSetInternalSlot = 9;
		constexpr uint32_t DynamicType = 0x8;
		constexpr uint32_t DynamicData = 0x10;
		// Read and write
		constexpr int DynamicAccessReadWrite = 3;

		bool ParseFloats(const std::string& text, float* values, int count)
		{
			const char* cursor = text.c_str();

			for (int i = 0; i < count; i++)
			{
				char* end = nullptr;
				values[i] = strtof(cursor, &end);

				if (end == cursor)
				{
					return false;
				}

				cursor = end;
			}

			return true;
		}

		bool ParseInteger(const std::string& text, int64_t& value)
		{
			char* end = nullptr;
			value = strtoll(text.c_str(), &end, 0);

			return end != text.c_str();
		}

		bool ParseUnsigned(const std::string& text, uint64_t& value)
		{
			char* end = nullptr;
			value = strtoull(text.c_str(), &end, 0);

			return end != text.c_str();
		}

		void* GetPlayer()
		{
			World* world = World::GetCurrentWorld();

			return world ? reinterpret_cast<void*>(Hook::CallClassMethod<int, World*>(WorldGetPlayerFunc, world)) : nullptr;
		}

		bool IsInvalidContainer(const HandleContainer* container)
		{
			return !container || reinterpret_cast<uintptr_t>(container) == InvalidHandleContainerAddr;
		}

		bool WriteDynamic(void* address, const std::string& text, std::string& error)
		{
			Catalog::DominoTypeInfo type;
			std::string value;

			if (!ParseDynamicText(text, type, value))
			{
				error = "expected <type>:<value>";

				return false;
			}

			uintptr_t setInternal = (*reinterpret_cast<uintptr_t**>(address))[DynamicSetInternalSlot];
			Hook::CallClassMethod<char, void*, const Catalog::DominoTypeInfo*, void*, int, bool>(setInternal, address, &type, nullptr, DynamicAccessReadWrite, true);

			void* data = *reinterpret_cast<void**>(static_cast<uint8_t*>(address) + DynamicData);

			if (!data)
			{
				error = "the game didn't allocate a value of type " + GetTypeName(type);

				return false;
			}

			return Write(data, MakeValueProperty(type), value, error);
		}
	}

	void* ResolveEntity(const std::string& text)
	{
		if (text == "player")
		{
			return GetPlayer();
		}

		uint64_t id = 0;

		if (text == "none" || !ParseUnsigned(text, id) || !id)
		{
			return nullptr;
		}

		HandleContainer* container = HandleManager::GetInstance()->CreateHandle(id, nullptr);

		return container && (container->m_HardRefCount & 0x80000000) ? container->m_Object : nullptr;
	}

	bool IsDynamic(const Catalog::PropertyInfo& property)
	{
		return property.Type == Catalog::Type_Object && property.TypeID == Catalog::DominoDynamicID;
	}

	bool IsEmbeddedObject(const Catalog::PropertyInfo& property)
	{
		if (property.Type != Catalog::Type_Object || property.TypeID == Catalog::DominoPortID)
		{
			return false;
		}

		const Catalog::ClassInfo* info = Catalog::FindClass(property.TypeID);

		// Dynamic values are edited as one value with a type
		return info && !info->IsA(Catalog::DominoDynamicPtrID);
	}

	bool IsEditable(const Catalog::PropertyInfo& property)
	{
		if (!(property.Flags & Catalog::PropertyPersistent) || (property.Flags & (Catalog::PropertyVirtual | Catalog::PropertyReadOnly)))
		{
			return false;
		}

		switch (property.Type)
		{
		case Catalog::Type_Bool:
		case Catalog::Type_S8:
		case Catalog::Type_S8b:
		case Catalog::Type_U8:
		case Catalog::Type_S16:
		case Catalog::Type_U16:
		case Catalog::Type_S32:
		case Catalog::Type_U32:
		case Catalog::Type_S64:
		case Catalog::Type_U64:
		case Catalog::Type_U64b:
		case Catalog::Type_Float:
		case Catalog::Type_Vector2:
		case Catalog::Type_Vector3:
		case Catalog::Type_Vector4:
		case Catalog::Type_Quaternion:
		case Catalog::Type_Enum:
		case Catalog::Type_Handle:
		case Catalog::Type_String:
			return true;

		case Catalog::Type_Object:
			return IsDynamic(property) || IsEmbeddedObject(property);

		default:
			return false;
		}
	}

	void GetOperatorProperties(const Catalog::ClassInfo* op, std::vector<const Catalog::PropertyInfo*>& out)
	{
		std::vector<const Catalog::PropertyInfo*> all;
		Catalog::CollectProperties(op, Catalog::DominoOperatorID, all);

		for (const Catalog::PropertyInfo* property : all)
		{
			if (property->Type == Catalog::Type_Object && property->TypeID == Catalog::DominoPortID)
			{
				continue;
			}

			out.push_back(property);
		}
	}

	void GetDataProperties(const Catalog::ClassInfo* data, std::vector<const Catalog::PropertyInfo*>& out)
	{
		Catalog::CollectProperties(data, Catalog::DominoOperatorDataID, out);
	}

	void GetEmbeddedProperties(const Catalog::ClassInfo* embedded, std::vector<const Catalog::PropertyInfo*>& out)
	{
		Catalog::CollectProperties(embedded, 0, out);
	}

	bool Resolve(const Catalog::ClassInfo* root, const std::vector<uint32_t>& path, const Catalog::PropertyInfo*& property, uint32_t& offset)
	{
		const Catalog::ClassInfo* current = root;
		offset = 0;
		property = nullptr;

		for (size_t i = 0; i < path.size(); i++)
		{
			if (!current)
			{
				return false;
			}

			std::vector<const Catalog::PropertyInfo*> properties;
			Catalog::CollectProperties(current, 0, properties);

			const Catalog::PropertyInfo* found = nullptr;

			for (const Catalog::PropertyInfo* candidate : properties)
			{
				if (candidate->ID == path[i])
				{
					found = candidate;
				}
			}

			if (!found)
			{
				return false;
			}

			offset += found->Offset;

			if (i + 1 < path.size())
			{
				if (!IsEmbeddedObject(*found))
				{
					return false;
				}

				current = Catalog::FindClass(found->TypeID);
			}

			property = found;
		}

		return property != nullptr;
	}

	std::string MakeDynamicText(const Catalog::DominoTypeInfo& type, const std::string& value)
	{
		char prefix[32];

		if (type.AssociatedClass)
		{
			sprintf_s(prefix, "%u/%08X:", type.BaseType, type.AssociatedClass);
		}
		else
		{
			sprintf_s(prefix, "%u:", type.BaseType);
		}

		return prefix + value;
	}

	bool ParseDynamicText(const std::string& text, Catalog::DominoTypeInfo& type, std::string& value)
	{
		size_t colon = text.find(':');

		if (colon == std::string::npos || colon == 0)
		{
			return false;
		}

		type = Catalog::DominoTypeInfo();
		char* end = nullptr;
		type.BaseType = (uint8_t)strtoul(text.c_str(), &end, 10);

		if (*end == '/')
		{
			type.AssociatedClass = (uint32_t)strtoul(end + 1, &end, 16);
		}

		if (end != text.c_str() + colon || type.BaseType >= Catalog::NoBaseType)
		{
			return false;
		}

		value = text.substr(colon + 1);

		return true;
	}

	Catalog::DominoTypeInfo ReadDynamicType(const void* address)
	{
		Catalog::DominoTypeInfo type;
		memcpy(&type, static_cast<const uint8_t*>(address) + DynamicType, sizeof(type));

		return type;
	}

	Catalog::PropertyInfo MakeValueProperty(const Catalog::DominoTypeInfo& type)
	{
		Catalog::PropertyInfo property = {};
		property.Type = type.BaseType;
		property.TypeID = type.AssociatedClass;
		property.Flags = Catalog::PropertyPersistent;
		property.Name = "Value";

		return property;
	}

	const std::vector<TypeOption>& GetTypeOptions()
	{
		static const std::vector<TypeOption> options = {
			{ "Bool", { 0, 0, Catalog::Type_Bool, Catalog::NoBaseType } },
			{ "Int", { 0, 0, Catalog::Type_S32, Catalog::NoBaseType } },
			{ "UInt", { 0, 0, Catalog::Type_U32, Catalog::NoBaseType } },
			{ "UInt64", { 0, 0, Catalog::Type_U64, Catalog::NoBaseType } },
			{ "Float", { 0, 0, Catalog::Type_Float, Catalog::NoBaseType } },
			{ "Vector2", { 0, 0, Catalog::Type_Vector2, Catalog::NoBaseType } },
			{ "Vector3", { 0, 0, Catalog::Type_Vector3, Catalog::NoBaseType } },
			{ "Vector4", { 0, 0, Catalog::Type_Vector4, Catalog::NoBaseType } },
			{ "Quaternion", { 0, 0, Catalog::Type_Quaternion, Catalog::NoBaseType } },
			{ "Entity", { Catalog::EntityID, 0, Catalog::Type_Handle, Catalog::NoBaseType } },
			{ "String", { 0, 0, Catalog::Type_String, Catalog::NoBaseType } },
		};

		return options;
	}

	std::string GetTypeName(const Catalog::DominoTypeInfo& type)
	{
		for (const TypeOption& option : GetTypeOptions())
		{
			if (option.Type.BaseType == type.BaseType && option.Type.AssociatedClass == type.AssociatedClass)
			{
				return option.Name;
			}
		}

		if (!type.IsSet())
		{
			return "None";
		}

		std::string name = "Type " + std::to_string(type.BaseType);

		if (type.AssociatedClass)
		{
			const Catalog::ClassInfo* info = Catalog::FindClass(type.AssociatedClass);
			name += " (" + (info ? info->Name : Catalog::GetNameOrHash(type.AssociatedClass)) + ")";
		}

		return name;
	}

	std::string GetDefaultValue(const Catalog::DominoTypeInfo& type)
	{
		switch (type.BaseType)
		{
		case Catalog::Type_Vector2: return "0 0";
		case Catalog::Type_Vector3: return "0 0 0";
		case Catalog::Type_Vector4: return "0 0 0 0";
		case Catalog::Type_Quaternion: return "0 0 0 1";
		case Catalog::Type_Handle: return "none";
		case Catalog::Type_String: return "";
		default: return "0";
		}
	}

	std::string Read(const void* address, const Catalog::PropertyInfo& property)
	{
		char buffer[128] = {};
		const uint8_t* bytes = static_cast<const uint8_t*>(address);

		switch (property.Type)
		{
		case Catalog::Type_Bool: return *bytes ? "1" : "0";
		case Catalog::Type_S8:
		case Catalog::Type_S8b: sprintf_s(buffer, "%d", *reinterpret_cast<const int8_t*>(bytes)); break;
		case Catalog::Type_U8: sprintf_s(buffer, "%u", *bytes); break;
		case Catalog::Type_S16: sprintf_s(buffer, "%d", *reinterpret_cast<const int16_t*>(bytes)); break;
		case Catalog::Type_U16: sprintf_s(buffer, "%u", *reinterpret_cast<const uint16_t*>(bytes)); break;
		case Catalog::Type_S32:
		case Catalog::Type_Enum: sprintf_s(buffer, "%d", *reinterpret_cast<const int32_t*>(bytes)); break;
		case Catalog::Type_U32: sprintf_s(buffer, "%u", *reinterpret_cast<const uint32_t*>(bytes)); break;
		case Catalog::Type_S64: sprintf_s(buffer, "%" PRId64, *reinterpret_cast<const int64_t*>(bytes)); break;
		case Catalog::Type_U64:
		case Catalog::Type_U64b: sprintf_s(buffer, "%" PRIu64, *reinterpret_cast<const uint64_t*>(bytes)); break;
		case Catalog::Type_Float: sprintf_s(buffer, "%g", *reinterpret_cast<const float*>(bytes)); break;

		case Catalog::Type_Vector2:
		case Catalog::Type_Vector3:
		case Catalog::Type_Vector4:
		case Catalog::Type_Quaternion:
		{
			const float* v = reinterpret_cast<const float*>(bytes);
			int count = property.Type == Catalog::Type_Vector2 ? 2 : property.Type == Catalog::Type_Vector3 ? 3 : 4;
			int length = 0;

			for (int i = 0; i < count; i++)
			{
				length += sprintf_s(buffer + length, sizeof(buffer) - length, i ? " %g" : "%g", v[i]);
			}

			break;
		}

		case Catalog::Type_Handle:
		{
			const HandleContainer* container = *reinterpret_cast<HandleContainer* const*>(bytes);

			if (IsInvalidContainer(container))
			{
				return "none";
			}

			sprintf_s(buffer, "%" PRIu64, *reinterpret_cast<const uint64_t*>(reinterpret_cast<const uint8_t*>(container) + 0xC));
			break;
		}

		case Catalog::Type_String:
		{
			const char* text = *reinterpret_cast<const char* const*>(bytes);

			return text ? text : "";
		}

		case Catalog::Type_Object:
		{
			if (!IsDynamic(property))
			{
				return "";
			}

			Catalog::DominoTypeInfo type = ReadDynamicType(address);
			const void* data = *reinterpret_cast<const void* const*>(bytes + DynamicData);

			if (!type.IsSet() || !data)
			{
				return "";
			}

			return MakeDynamicText(type, Read(data, MakeValueProperty(type)));
		}

		default:
			return "";
		}

		return buffer;
	}

	bool Write(void* address, const Catalog::PropertyInfo& property, const std::string& text, std::string& error)
	{
		uint8_t* bytes = static_cast<uint8_t*>(address);
		int64_t integer = 0;
		uint64_t unsignedInteger = 0;

		switch (property.Type)
		{
		case Catalog::Type_Bool:
			*bytes = (text == "1" || text == "true" || text == "True") ? 1 : 0;
			return true;

		case Catalog::Type_S8:
		case Catalog::Type_S8b:
		case Catalog::Type_U8:
		case Catalog::Type_S16:
		case Catalog::Type_U16:
		case Catalog::Type_S32:
		case Catalog::Type_U32:
		case Catalog::Type_Enum:
			if (!ParseInteger(text, integer))
			{
				break;
			}

			if (property.Type <= Catalog::Type_U8)
			{
				*bytes = (uint8_t)integer;
			}
			else if (property.Type <= Catalog::Type_U16)
			{
				*reinterpret_cast<uint16_t*>(bytes) = (uint16_t)integer;
			}
			else
			{
				*reinterpret_cast<uint32_t*>(bytes) = (uint32_t)integer;
			}

			return true;

		case Catalog::Type_S64:
			if (!ParseInteger(text, integer))
			{
				break;
			}

			*reinterpret_cast<int64_t*>(bytes) = integer;
			return true;

		case Catalog::Type_U64:
		case Catalog::Type_U64b:
			if (!ParseUnsigned(text, unsignedInteger))
			{
				break;
			}

			*reinterpret_cast<uint64_t*>(bytes) = unsignedInteger;
			return true;

		case Catalog::Type_Float:
			return ParseFloats(text, reinterpret_cast<float*>(bytes), 1) || (error = "not a number", false);

		case Catalog::Type_Vector2:
			return ParseFloats(text, reinterpret_cast<float*>(bytes), 2) || (error = "expected 2 numbers", false);

		case Catalog::Type_Vector3:
			return ParseFloats(text, reinterpret_cast<float*>(bytes), 3) || (error = "expected 3 numbers", false);

		case Catalog::Type_Vector4:
		case Catalog::Type_Quaternion:
			return ParseFloats(text, reinterpret_cast<float*>(bytes), 4) || (error = "expected 4 numbers", false);

		case Catalog::Type_Handle:
		{
			HandleContainer* container = nullptr;

			if (text == "none" || text.empty())
			{
				return true;
			}

			if (text == "player")
			{
				void* player = GetPlayer();

				if (!player)
				{
					error = "no player entity";

					return false;
				}

				container = HandleManager::GetInstance()->CreateHandle(0, player);
			}
			else if (ParseUnsigned(text, unsignedInteger) && unsignedInteger)
			{
				container = HandleManager::GetInstance()->CreateHandle(unsignedInteger, nullptr);
			}
			else
			{
				break;
			}

			*reinterpret_cast<HandleContainer**>(bytes) = container;
			return true;
		}

		case Catalog::Type_String:
		{
			char*& buffer = *reinterpret_cast<char**>(bytes);

			if (buffer)
			{
				Memory::Free(buffer);
				buffer = nullptr;
			}

			if (!text.empty())
			{
				buffer = static_cast<char*>(Memory::Allocate(text.size() + 1, 1));
				memcpy(buffer, text.c_str(), text.size() + 1);
			}

			return true;
		}

		case Catalog::Type_Object:
			if (IsDynamic(property))
			{
				return WriteDynamic(address, text, error);
			}

			error = "unsupported type";
			return false;

		default:
			error = "unsupported type";
			return false;
		}

		if (error.empty())
		{
			error = "can't parse \"" + text + "\"";
		}

		return false;
	}
}
