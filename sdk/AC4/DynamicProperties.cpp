#include "DynamicProperties.h"

void* DynamicProperties::AccessData(DynamicPropertyDescriptor* descriptor)
{
	return Hook::CallClassMethod<void*, DynamicProperties*, DynamicPropertyDescriptor*>(0x00A27680, this, descriptor);
}

void* DynamicProperties::AccessData(unsigned int propertyID)
{
	return Hook::CallClassMethod<void*, DynamicProperties*, unsigned int>(0x00A29420, this, propertyID);
}