#pragma once

#include "Global.h"

class DynamicPropertyDescriptor
{
public:
	PropertyDescriptor m_Descriptor;
};

class DynamicPropertyDescriptors : RefCounted
{
public:
	SmallArray<DynamicPropertyDescriptor> m_Descriptors;
	unsigned int m_DataChunkSize;
};

class DynamicProperties
{
public:
	class Flags
	{
		unsigned int m_OffsetFromObject : 30;
		unsigned int m_LockProperties : 1;
		unsigned int m_IsBaseObject : 1;
	};

	DynamicPropertyDescriptors* m_Descriptors;
	BYTE* m_DynamicPropertyDataChunk;
	void* m_DynamicCallbackObject;
	Flags m_Flags;

	void* AccessData(DynamicPropertyDescriptor* descriptor);
	void* AccessData(unsigned int propertyID);
};
