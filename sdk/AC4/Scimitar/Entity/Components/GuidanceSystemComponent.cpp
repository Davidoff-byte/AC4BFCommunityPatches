#include "GuidanceSystemComponent.h"

HookMath::Vector4* GuidanceObject::GetNormal0(HookMath::Vector4* output)
{
	return Hook::CallClassMethod<HookMath::Vector4*, GuidanceObject*, HookMath::Vector4*>(0x00496820, this, output);
}

HookMath::Vector4* GuidanceObject::GetNormal1(HookMath::Vector4* output)
{
	return Hook::CallClassMethod<HookMath::Vector4*, GuidanceObject*, HookMath::Vector4*>(0x00496900, this, output);
}