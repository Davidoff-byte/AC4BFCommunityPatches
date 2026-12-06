#pragma once

// The engine's property base types scimitar::Type::BaseType.

#include <Windows.h>
#include <cstdint>
#include <cstring>
#include <type_traits>

#include "ACHook.h"
#include "Memory.h"
#include "HookMath.h"

class ClassDescriptor;

enum BaseType : uint32_t
{
	bt_Bool = 0,
	bt_Char = 1,
	bt_Signed_8 = 2,
	bt_Unsigned_8 = 3,
	bt_Signed_16 = 4,
	bt_Unsigned_16 = 5,
	bt_Signed_32 = 6,
	bt_Unsigned_32 = 7,
	bt_Signed_64 = 8,
	bt_Unsigned_64 = 9,
	bt_Float = 10,
	bt_Vector2 = 11,
	bt_Vector3 = 12,
	bt_Vector4 = 13,
	bt_Quaternion = 14,
	bt_Matrix33 = 15,
	bt_Matrix44 = 16,
	bt_ObjectID = 17,
	bt_Handle = 18,
	bt_Object = 19,
	bt_ObjectPtr = 20,
	bt_BaseObjectPtr = 21,
	bt_BaseObject = 22,
	bt_StaticArray = 23,
	bt_DynamicBigArray = 24,
	bt_Enum = 25,
	bt_String = 26,
	bt_LString = 27,
	bt_Reference = 28,
	bt_DynamicSmallArray = 29,
	bt_SloppyHandle = 30,
	bt_NbTypes = 31,
	bt_Unknown = 0x3F
};

typedef uint64_t ObjectID;

class Object
{
public:
	int* vftable;

	inline ClassDescriptor* GetClassDescriptor()
	{
		if (vftable[5])
		{
			return Hook::CallCdeclMethod<ClassDescriptor*>(vftable[5]);
		}

		return nullptr;
	}

	inline int FastLoad(void* fastLoadSerializer)
	{
		if (vftable[2])
		{
			return Hook::CallClassMethod<int, Object*, void*>(vftable[2], this, fastLoadSerializer);
		}

		return 0;
	}

	inline void* Delete()
	{
		void* ret = Hook::CallClassMethod<void*, Object*, char>(*vftable, this, 0);
		Memory::Free(this);

		return ret;
	}
};

class ManagedObject : public Object
{
public:
	int m_ObjectFlags;

	ObjectID __thiscall GetObjectID();
};

#pragma pack(push, 1)
class HandleContainer
{
public:
	ManagedObject* m_Object;
	int m_SoftRefCount;
	int m_HardRefCount;
	ObjectID m_ObjectID;

	// Shared container every unset handle points to
	inline static HandleContainer* GetInvalidHandle()
	{
		return *(HandleContainer**)0x027F3F90;
	}

	inline ObjectID GetObjectID()
	{
		return m_ObjectID;
	}
};
#pragma pack(pop)

static_assert(offsetof(HandleContainer, m_ObjectID) == 0xC);
static_assert(sizeof(HandleContainer) == 0x14);

class BaseHandle
{
public:
	HandleContainer* m_HandleContainer;

	inline bool IsValid() const
	{
		if (!m_HandleContainer)
		{
			return false;
		}

		return m_HandleContainer != HandleContainer::GetInvalidHandle();
	}

	inline ManagedObject* GetManagedObject() const
	{
		return IsValid() ? m_HandleContainer->m_Object : nullptr;
	}

	template <typename T>
	inline T* Get() const
	{
		return static_cast<T*>(GetManagedObject());
	}

	inline ObjectID GetObjectID() const
	{
		return m_HandleContainer ? m_HandleContainer->m_ObjectID : 0;
	}

	inline bool operator==(const BaseHandle& other) const
	{
		return m_HandleContainer == other.m_HandleContainer;
	}

	inline void* DeleteObject()
	{
		if (m_HandleContainer && m_HandleContainer->m_Object)
		{
			m_HandleContainer->m_Object->Delete();
			m_HandleContainer->m_Object = NULL;
		}

		return NULL;
	}
};

class Handle : public BaseHandle
{
public:
	inline static Handle* New()
	{
		return (Handle*)Memory::Allocate(4, 4);
	}
};

class Reference : public BaseHandle
{
public:
	inline static Reference* New()
	{
		return (Reference*)Memory::Allocate(4, 4);
	}
};

class SloppyHandle : public BaseHandle
{
};

class SmallArrayData
{
public:
	void* m_ArrayData;

	union
	{
		struct
		{
			uint32_t m_ReservedSize : 14;
			uint32_t m_IsNotObjectOwner : 1;
			uint32_t m_IsNotMemoryOwner : 1;
			uint32_t m_Size : 16;
		};

		uint32_t m_SizeUnion;
	};

	inline uint32_t GetSize() const
	{
		return m_Size;
	}

	inline uint32_t GetCapacity() const
	{
		return m_ReservedSize;
	}

	static constexpr uintptr_t InternalReserveAddr = 0xA09AB0;
	static constexpr uint32_t MaxCapacity = 0x3FFF;

	inline void InternalReserve(uint32_t capacity, uint32_t elementSize, void* allocator)
	{
		Hook::CallClassMethod<void, SmallArrayData*, uint32_t, uint32_t, void*, int>(InternalReserveAddr, this, capacity, elementSize, allocator, 0);
	}

	static inline uint32_t GrowCapacity(uint32_t capacity)
	{
		return capacity >= 0x18 ? capacity + capacity / 3 : capacity + 4;
	}
};

static_assert(sizeof(SmallArrayData) == 8);

class BigArrayData
{
public:
	void* m_ArrayData;
	uint32_t m_Size;
	uint32_t m_ReservedSize : 29;
	uint32_t m_PreserveOrder : 1;
	uint32_t m_IsMemoryOwner : 1;
	uint32_t m_IsObjectOwner : 1;

	inline uint32_t GetSize() const
	{
		return m_Size;
	}

	inline uint32_t GetCapacity() const
	{
		return m_ReservedSize;
	}

	static constexpr uintptr_t InternalReserveAddr = 0xA09BC0;
	static constexpr uint32_t MaxCapacity = 0x1FFFFFFF;

	inline void InternalReserve(uint32_t capacity, uint32_t elementSize, void* allocator)
	{
		Hook::CallClassMethod<void, BigArrayData*, uint32_t, uint32_t, void*, int>(InternalReserveAddr, this, capacity, elementSize, allocator, 0);
	}

	static inline uint32_t GrowCapacity(uint32_t capacity)
	{
		return capacity >= 0x10 ? capacity + capacity / 2 : capacity + 4;
	}
};

static_assert(sizeof(BigArrayData) == 12);

inline void* GetDefaultAllocator()
{
	return *reinterpret_cast<void**>(0x4DD5EE0);
}

template <typename T, typename Data>
class BaseArray
{
public:
	Data m_Data;

	inline T* GetData() const
	{
		return static_cast<T*>(m_Data.m_ArrayData);
	}

	inline int GetSize() const
	{
		return (int)m_Data.GetSize();
	}

	inline int GetCapacity() const
	{
		return (int)m_Data.GetCapacity();
	}

	inline bool IsEmpty() const
	{
		return GetSize() == 0;
	}

	inline T* GetElement(int index) const
	{
		if (index < 0 || index >= GetSize())
		{
			return nullptr;
		}

		return GetData() + index;
	}

	template <typename U = T>
	inline U& operator[](int index) const
	{
		return GetData()[index];
	}

	inline T* begin() const
	{
		return GetData();
	}

	inline T* end() const
	{
		return GetData() + GetSize();
	}

	inline void SetData(void* data)
	{
		m_Data.m_ArrayData = data;
	}

	inline void SetSize(int size)
	{
		m_Data.m_Size = (uint32_t)size;
	}

	inline void SetCapacity(int capacity)
	{
		m_Data.m_ReservedSize = (uint32_t)capacity;
	}

	template <typename U = T>
	inline void Reserve(int capacity, void* allocator = GetDefaultAllocator())
	{
		static_assert(std::is_trivially_copyable<U>::value, "the engine moves array elements with memcpy");

		if (capacity > GetCapacity())
		{
			m_Data.InternalReserve((uint32_t)capacity, sizeof(U), allocator);
		}
	}

	template <typename U = T>
	inline void Add(const U& element, void* allocator = GetDefaultAllocator())
	{
		if (GetSize() + 1 > GetCapacity())
		{
			Reserve<U>((int)Data::GrowCapacity((uint32_t)GetCapacity()), allocator);
		}

		GetData()[GetSize()] = element;
		SetSize(GetSize() + 1);
	}

	template <typename U = T>
	inline void RemoveAt(int index)
	{
		if (index < 0 || index >= GetSize())
		{
			return;
		}

		memmove(GetData() + index, GetData() + index + 1, (GetSize() - index - 1) * sizeof(U));
		SetSize(GetSize() - 1);
	}

	template <typename U = T>
	inline bool Remove(const U& element)
	{
		for (int i = 0; i < GetSize(); i++)
		{
			if (GetData()[i] == element)
			{
				RemoveAt<U>(i);

				return true;
			}
		}

		return false;
	}
};

template <typename T>
class SmallArray : public BaseArray<T, SmallArrayData>
{
};

template <typename T>
class BigArray : public BaseArray<T, BigArrayData>
{
public:
	inline void Set(void* data, int size, int capacity, bool memoryOwner, bool objectOwner)
	{
		this->m_Data.m_ArrayData = data;
		this->m_Data.m_Size = (uint32_t)size;
		this->m_Data.m_ReservedSize = (uint32_t)capacity;
		this->m_Data.m_IsMemoryOwner = memoryOwner;
		this->m_Data.m_IsObjectOwner = objectOwner;
	}
};

static_assert(sizeof(SmallArray<int>) == 8);
static_assert(sizeof(BigArray<int>) == 12);

template <typename T, size_t N>
class StaticArray
{
public:
	T m_Data[N];

	static constexpr int GetSize()
	{
		return (int)N;
	}

	inline T* GetData()
	{
		return m_Data;
	}

	inline T* GetElement(int index)
	{
		return index >= 0 && index < (int)N ? &m_Data[index] : nullptr;
	}

	inline T& operator[](int index)
	{
		return m_Data[index];
	}

	inline T* begin()
	{
		return m_Data;
	}

	inline T* end()
	{
		return m_Data + N;
	}
};

template <typename C>
class SimpleStringTemplate
{
public:
	C* m_Buffer;

	inline const C* c_str() const
	{
		static const C Empty = 0;

		return m_Buffer ? m_Buffer : &Empty;
	}

	inline bool IsEmpty() const
	{
		return !m_Buffer || !m_Buffer[0];
	}
};

typedef SimpleStringTemplate<char> String;
typedef SimpleStringTemplate<wchar_t> LString;

static_assert(sizeof(wchar_t) == 2);

namespace BaseTypes
{
	typedef bool Bool;
	typedef char Char;
	typedef int8_t Signed8;
	typedef uint8_t Unsigned8;
	typedef int16_t Signed16;
	typedef uint16_t Unsigned16;
	typedef int32_t Signed32;
	typedef uint32_t Unsigned32;
	typedef int64_t Signed64;
	typedef uint64_t Unsigned64;
	typedef float Float;
	typedef HookMath::Vector2 Vector2;
	typedef HookMath::Vector3 Vector3;
	typedef HookMath::Vector4 Vector4;
	typedef HookMath::Quaternion Quaternion;
	typedef HookMath::Matrix3x3 Matrix33;
	typedef HookMath::Transform Matrix44;
	typedef ::ObjectID ObjectID;
	typedef ::Handle Handle;
	typedef ::Object Object;
	typedef ::Object* ObjectPtr;
	typedef ::Object* BaseObjectPtr;
	typedef ::Object BaseObject;
	template <typename T, size_t N> using StaticArray = ::StaticArray<T, N>;
	template <typename T> using DynamicBigArray = ::BigArray<T>;
	typedef int32_t Enum;
	typedef ::String String;
	typedef ::LString LString;
	typedef ::Reference Reference;
	template <typename T> using DynamicSmallArray = ::SmallArray<T>;
	typedef ::SloppyHandle SloppyHandle;

	// scimitar::Type::m_TypeSizes, 0xFFFF for the types whose size depends on the class or element type
	constexpr uint16_t Sizes[bt_NbTypes] =
	{
		1, 1, 1, 1, 2, 2, 4, 4, 8, 8, 4, 8, 12, 16, 16, 36, 64, 8, 4, 0xFFFF, 4, 4, 0xFFFF, 0xFFFF, 0xFFFF, 4, 4, 4, 4, 0xFFFF, 4
	};

	// scimitar::Type::m_TypeAlignement
	constexpr uint8_t Alignments[bt_NbTypes] =
	{
		1, 1, 1, 1, 2, 2, 4, 4, 8, 8, 4, 4, 4, 16, 16, 4, 16, 8, 4, 0xFF, 4, 4, 0xFF, 0xFF, 0xFF, 4, 4, 4, 4, 0xFF, 4
	};

	// Array sizes are constant
	constexpr uint32_t DynamicBigArraySize = 12;
	constexpr uint32_t DynamicSmallArraySize = 8;
}
