#pragma once

// ImGui widgets for game math types and the two column property layout the entity inspector uses.
// Ported from AC4Tweaker's gui_helpers.h.

#include <CommunityPatches/Module.h>
#include <AC4/HookMath.h>
#include <Windows.h>
#include <cfloat>

namespace GuiHelpers
{
	const char* BoolToString(bool b);
	bool ReflectTransform(HookMath::Transform* t, float maxWidth = 0.0f);
	bool ReflectMatrix3x3(HookMath::Matrix3x3* t, float maxWidth = 0.0f);
	bool ReflectVector2(HookMath::Vector2* t, float maxWidth = 0.0f);
	bool ReflectVector3(HookMath::Vector3* t, float maxWidth = 0.0f);
	bool ReflectVector4(HookMath::Vector4* t, float maxWidth = 0.0f);
	bool ReflectQuaternion(HookMath::Quaternion* t, float maxWidth = 0.0f);
	bool ReflectPosQuat(HookMath::PosQuat* t, float maxWidth = 0.0f);
	void HelpMarker(const char* desc);
	void Tooltip(const char* desc);

	template <typename T>
	bool ReflectDynamicPropertyData(T* data);

	template <>
	bool ReflectDynamicPropertyData<void>(void* data);
	template <>
	bool ReflectDynamicPropertyData<bool>(bool* data);
	template <>
	bool ReflectDynamicPropertyData<char>(char* data);
	template <>
	bool ReflectDynamicPropertyData<BYTE>(BYTE* data);
	template <>
	bool ReflectDynamicPropertyData<unsigned short>(unsigned short* data);
	template <>
	bool ReflectDynamicPropertyData<short>(short* data);
	template <>
	bool ReflectDynamicPropertyData<unsigned int>(unsigned int* data);
	template <>
	bool ReflectDynamicPropertyData<int>(int* data);
	template <>
	bool ReflectDynamicPropertyData<unsigned long long>(unsigned long long* data);
	template <>
	bool ReflectDynamicPropertyData<long long>(long long* data);
	template <>
	bool ReflectDynamicPropertyData<float>(float* data);
	template <>
	bool ReflectDynamicPropertyData<HookMath::Vector2>(HookMath::Vector2* data);
	template <>
	bool ReflectDynamicPropertyData<HookMath::Vector3>(HookMath::Vector3* data);
	template <>
	bool ReflectDynamicPropertyData<HookMath::Vector4>(HookMath::Vector4* data);
	template <>
	bool ReflectDynamicPropertyData<HookMath::Quaternion>(HookMath::Quaternion* data);
	template <>
	bool ReflectDynamicPropertyData<HookMath::Matrix3x3>(HookMath::Matrix3x3* data);
	template <>
	bool ReflectDynamicPropertyData<HookMath::Transform>(HookMath::Transform* data);

	// --- Two-column property layout helpers ---
	// These work within an ImGui::Columns(2) context.
	// Left column = label, right column = value/widget.

	// Read-only text property (leaf node)
	void PropText(const char* name, const void* id, const char* fmt, ...);

	// Editable scalar properties
	bool PropDragFloat(const char* name, float* value, float speed = 0.01f, float min = -FLT_MAX, float max = FLT_MAX);
	bool PropCheckbox(const char* name, bool* value);
	bool PropInputScalar(const char* name, ImGuiDataType type, void* value, const void* step = nullptr);
	bool PropSliderByte(const char* name, BYTE* value, BYTE min, BYTE max);

	// Editable math properties
	bool PropVector2(const char* name, HookMath::Vector2* value);
	bool PropVector3(const char* name, HookMath::Vector3* value);
	bool PropVector4(const char* name, HookMath::Vector4* value);
	bool PropQuaternion(const char* name, HookMath::Quaternion* value);
	bool PropTransform(const char* name, HookMath::Transform* value);

	// Expandable tree node with value text. Returns true if open.
	// Caller MUST call PropTreePop() if this returns true.
	bool PropTreeBegin(const char* name, const void* id, const char* fmt, ...);
	void PropTreePop();

	// Null/invalid object leaf
	void PropNull(const char* name, const void* id);

	// Bitfield checkbox flag. Returns true if changed.
	bool PropFlag(const char* label, unsigned int* flags, unsigned int bit);

	// Bitfield checkbox flag with callback on change.
	template <typename F>
	bool PropFlagCb(const char* label, unsigned int* flags, unsigned int bit, F callback)
	{
		if (PropFlag(label, flags, bit))
		{
			callback();
			return true;
		}

		return false;
	}
}
