// ImGui widgets for game math types and the two column property layout the entity inspector uses.
// Ported from AC4Tweaker's gui_helpers.cpp.

#include "GuiHelpers.h"
#include <cstdio>

namespace GuiHelpers
{
	const char* BoolToString(bool b)
	{
		if (b)
		{
			return "true";
		}

		return "false";
	}

	void Tooltip(const char* desc)
	{
		if (ImGui::IsItemHovered())
		{
			ImGui::BeginTooltip();
			ImGui::PushTextWrapPos(ImGui::GetFontSize() * 35.0f);
			ImGui::TextUnformatted(desc);
			ImGui::PopTextWrapPos();
			ImGui::EndTooltip();
		}
	}

	void HelpMarker(const char* desc)
	{
		ImGui::TextDisabled("(?)");
		Tooltip(desc);
	}

	bool ReflectTransform(HookMath::Transform* t, float maxWidth)
	{
		if (maxWidth == 0.0f)
		{
			maxWidth = ImGui::GetWindowWidth();
		}

		bool changed = false;

		ImGui::SetNextItemWidth(maxWidth * 0.236f);
		ImGui::PushID(&t->M11);
		changed |= ImGui::DragFloat("", &t->M11, 0.01f, -FLT_MAX, FLT_MAX, "M11: %.3f");
		ImGui::PopID();
		ImGui::SameLine();
		ImGui::SetNextItemWidth(maxWidth * 0.236f);
		ImGui::PushID(&t->M12);
		changed |= ImGui::DragFloat("", &t->M12, 0.01f, -FLT_MAX, FLT_MAX, "M12: %.3f");
		ImGui::PopID();
		ImGui::SameLine();
		ImGui::SetNextItemWidth(maxWidth * 0.236f);
		ImGui::PushID(&t->M13);
		changed |= ImGui::DragFloat("", &t->M13, 0.01f, -FLT_MAX, FLT_MAX, "M13: %.3f");
		ImGui::PopID();
		ImGui::SameLine();
		ImGui::SetNextItemWidth(maxWidth * 0.236f);
		ImGui::PushID(&t->M14);
		changed |= ImGui::DragFloat("", &t->M14, 0.01f, -FLT_MAX, FLT_MAX, "M14: %.3f");
		ImGui::PopID();

		ImGui::SetNextItemWidth(maxWidth * 0.236f);
		ImGui::PushID(&t->M21);
		changed |= ImGui::DragFloat("", &t->M21, 0.01f, -FLT_MAX, FLT_MAX, "M21: %.3f");
		ImGui::PopID();
		ImGui::SameLine();
		ImGui::SetNextItemWidth(maxWidth * 0.236f);
		ImGui::PushID(&t->M22);
		changed |= ImGui::DragFloat("", &t->M22, 0.01f, -FLT_MAX, FLT_MAX, "M22: %.3f");
		ImGui::PopID();
		ImGui::SameLine();
		ImGui::SetNextItemWidth(maxWidth * 0.236f);
		ImGui::PushID(&t->M23);
		changed |= ImGui::DragFloat("", &t->M23, 0.01f, -FLT_MAX, FLT_MAX, "M23: %.3f");
		ImGui::PopID();
		ImGui::SameLine();
		ImGui::SetNextItemWidth(maxWidth * 0.236f);
		ImGui::PushID(&t->M24);
		changed |= ImGui::DragFloat("", &t->M24, 0.01f, -FLT_MAX, FLT_MAX, "M24: %.3f");
		ImGui::PopID();

		ImGui::SetNextItemWidth(maxWidth * 0.236f);
		ImGui::PushID(&t->M31);
		changed |= ImGui::DragFloat("", &t->M31, 0.01f, -FLT_MAX, FLT_MAX, "M31: %.3f");
		ImGui::PopID();
		ImGui::SameLine();
		ImGui::SetNextItemWidth(maxWidth * 0.236f);
		ImGui::PushID(&t->M32);
		changed |= ImGui::DragFloat("", &t->M32, 0.01f, -FLT_MAX, FLT_MAX, "M32: %.3f");
		ImGui::PopID();
		ImGui::SameLine();
		ImGui::SetNextItemWidth(maxWidth * 0.236f);
		ImGui::PushID(&t->M33);
		changed |= ImGui::DragFloat("", &t->M33, 0.01f, -FLT_MAX, FLT_MAX, "M33: %.3f");
		ImGui::PopID();
		ImGui::SameLine();
		ImGui::SetNextItemWidth(maxWidth * 0.236f);
		ImGui::PushID(&t->M34);
		changed |= ImGui::DragFloat("", &t->M34, 0.01f, -FLT_MAX, FLT_MAX, "M34: %.3f");
		ImGui::PopID();

		ImGui::SetNextItemWidth(maxWidth * 0.236f);
		ImGui::PushID(&t->M41);
		changed |= ImGui::DragFloat("", &t->M41, 0.01f, -FLT_MAX, FLT_MAX, "M41: %.3f");
		ImGui::PopID();
		ImGui::SameLine();
		ImGui::SetNextItemWidth(maxWidth * 0.236f);
		ImGui::PushID(&t->M42);
		changed |= ImGui::DragFloat("", &t->M42, 0.01f, -FLT_MAX, FLT_MAX, "M42: %.3f");
		ImGui::PopID();
		ImGui::SameLine();
		ImGui::SetNextItemWidth(maxWidth * 0.236f);
		ImGui::PushID(&t->M43);
		changed |= ImGui::DragFloat("", &t->M43, 0.01f, -FLT_MAX, FLT_MAX, "M43: %.3f");
		ImGui::PopID();
		ImGui::SameLine();
		ImGui::SetNextItemWidth(maxWidth * 0.236f);
		ImGui::PushID(&t->M44);
		changed |= ImGui::DragFloat("", &t->M44, 0.01f, -FLT_MAX, FLT_MAX, "M44: %.3f");
		ImGui::PopID();

		return changed;
	}

	bool ReflectMatrix3x3(HookMath::Matrix3x3* t, float maxWidth)
	{
		if (maxWidth == 0.0f)
		{
			maxWidth = ImGui::GetWindowWidth();
		}

		bool changed = false;

		ImGui::SetNextItemWidth(maxWidth * 0.236f);
		ImGui::PushID(&t->M11);
		changed |= ImGui::DragFloat("", &t->M11, 0.01f, -FLT_MAX, FLT_MAX, "M11: %.3f");
		ImGui::PopID();
		ImGui::SameLine();
		ImGui::SetNextItemWidth(maxWidth * 0.236f);
		ImGui::PushID(&t->M12);
		changed |= ImGui::DragFloat("", &t->M12, 0.01f, -FLT_MAX, FLT_MAX, "M12: %.3f");
		ImGui::PopID();
		ImGui::SameLine();
		ImGui::SetNextItemWidth(maxWidth * 0.236f);
		ImGui::PushID(&t->M13);
		changed |= ImGui::DragFloat("", &t->M13, 0.01f, -FLT_MAX, FLT_MAX, "M13: %.3f");
		ImGui::PopID();

		ImGui::SetNextItemWidth(maxWidth * 0.236f);
		ImGui::PushID(&t->M21);
		changed |= ImGui::DragFloat("", &t->M21, 0.01f, -FLT_MAX, FLT_MAX, "M21: %.3f");
		ImGui::PopID();
		ImGui::SameLine();
		ImGui::SetNextItemWidth(maxWidth * 0.236f);
		ImGui::PushID(&t->M22);
		changed |= ImGui::DragFloat("", &t->M22, 0.01f, -FLT_MAX, FLT_MAX, "M22: %.3f");
		ImGui::PopID();
		ImGui::SameLine();
		ImGui::SetNextItemWidth(maxWidth * 0.236f);
		ImGui::PushID(&t->M23);
		changed |= ImGui::DragFloat("", &t->M23, 0.01f, -FLT_MAX, FLT_MAX, "M23: %.3f");
		ImGui::PopID();

		ImGui::SetNextItemWidth(maxWidth * 0.236f);
		ImGui::PushID(&t->M31);
		changed |= ImGui::DragFloat("", &t->M31, 0.01f, -FLT_MAX, FLT_MAX, "M31: %.3f");
		ImGui::PopID();
		ImGui::SameLine();
		ImGui::SetNextItemWidth(maxWidth * 0.236f);
		ImGui::PushID(&t->M32);
		changed |= ImGui::DragFloat("", &t->M32, 0.01f, -FLT_MAX, FLT_MAX, "M32: %.3f");
		ImGui::PopID();
		ImGui::SameLine();
		ImGui::SetNextItemWidth(maxWidth * 0.236f);
		ImGui::PushID(&t->M33);
		changed |= ImGui::DragFloat("", &t->M33, 0.01f, -FLT_MAX, FLT_MAX, "M33: %.3f");
		ImGui::PopID();

		return changed;
	}

	bool ReflectVector2(HookMath::Vector2* t, float maxWidth)
	{
		if (maxWidth == 0.0f)
		{
			maxWidth = ImGui::GetWindowWidth();
		}

		bool changed = false;

		ImGui::SetNextItemWidth(maxWidth * 0.236f);
		ImGui::PushID(&t->x);
		changed |= ImGui::DragFloat("", &t->x, 0.01f, -FLT_MAX, FLT_MAX, "X: %.3f");
		ImGui::PopID();
		ImGui::SameLine();
		ImGui::SetNextItemWidth(maxWidth * 0.236f);
		ImGui::PushID(&t->y);
		changed |= ImGui::DragFloat("", &t->y, 0.01f, -FLT_MAX, FLT_MAX, "Y: %.3f");
		ImGui::PopID();

		return changed;
	}

	bool ReflectVector3(HookMath::Vector3* t, float maxWidth)
	{
		if (maxWidth == 0.0f)
		{
			maxWidth = ImGui::GetWindowWidth();
		}

		bool changed = false;

		ImGui::SetNextItemWidth(maxWidth * 0.236f);
		ImGui::PushID(&t->x);
		changed |= ImGui::DragFloat("", &t->x, 0.01f, -FLT_MAX, FLT_MAX, "X: %.3f");
		ImGui::PopID();
		ImGui::SameLine();
		ImGui::SetNextItemWidth(maxWidth * 0.236f);
		ImGui::PushID(&t->y);
		changed |= ImGui::DragFloat("", &t->y, 0.01f, -FLT_MAX, FLT_MAX, "Y: %.3f");
		ImGui::PopID();
		ImGui::SameLine();
		ImGui::SetNextItemWidth(maxWidth * 0.236f);
		ImGui::PushID(&t->z);
		changed |= ImGui::DragFloat("", &t->z, 0.01f, -FLT_MAX, FLT_MAX, "Z: %.3f");
		ImGui::PopID();

		return changed;
	}

	bool ReflectVector4(HookMath::Vector4* t, float maxWidth)
	{
		if (maxWidth == 0.0f)
		{
			maxWidth = ImGui::GetWindowWidth();
		}

		bool changed = false;

		ImGui::SetNextItemWidth(maxWidth * 0.236f);
		ImGui::PushID(&t->x);
		changed |= ImGui::DragFloat("", &t->x, 0.01f, -FLT_MAX, FLT_MAX, "X: %.3f");
		ImGui::PopID();
		ImGui::SameLine();
		ImGui::SetNextItemWidth(maxWidth * 0.236f);
		ImGui::PushID(&t->y);
		changed |= ImGui::DragFloat("", &t->y, 0.01f, -FLT_MAX, FLT_MAX, "Y: %.3f");
		ImGui::PopID();
		ImGui::SameLine();
		ImGui::SetNextItemWidth(maxWidth * 0.236f);
		ImGui::PushID(&t->z);
		changed |= ImGui::DragFloat("", &t->z, 0.01f, -FLT_MAX, FLT_MAX, "Z: %.3f");
		ImGui::PopID();
		ImGui::SameLine();
		ImGui::SetNextItemWidth(maxWidth * 0.236f);
		ImGui::PushID(&t->w);
		changed |= ImGui::DragFloat("", &t->w, 0.01f, -FLT_MAX, FLT_MAX, "W: %.3f");
		ImGui::PopID();

		return changed;
	}

	bool ReflectQuaternion(HookMath::Quaternion* t, float maxWidth)
	{
		if (maxWidth == 0.0f)
		{
			maxWidth = ImGui::GetWindowWidth();
		}

		bool changed = false;

		ImGui::SetNextItemWidth(maxWidth * 0.236f);
		ImGui::PushID(&t->x);
		changed |= ImGui::DragFloat("", &t->x, 0.01f, -FLT_MAX, FLT_MAX, "X: %.3f");
		ImGui::PopID();
		ImGui::SameLine();
		ImGui::SetNextItemWidth(maxWidth * 0.236f);
		ImGui::PushID(&t->y);
		changed |= ImGui::DragFloat("", &t->y, 0.01f, -FLT_MAX, FLT_MAX, "Y: %.3f");
		ImGui::PopID();
		ImGui::SameLine();
		ImGui::SetNextItemWidth(maxWidth * 0.236f);
		ImGui::PushID(&t->z);
		changed |= ImGui::DragFloat("", &t->z, 0.01f, -FLT_MAX, FLT_MAX, "Z: %.3f");
		ImGui::PopID();
		ImGui::SameLine();
		ImGui::SetNextItemWidth(maxWidth * 0.236f);
		ImGui::PushID(&t->w);
		changed |= ImGui::DragFloat("", &t->w, 0.01f, -FLT_MAX, FLT_MAX, "W: %.3f");
		ImGui::PopID();

		return changed;
	}
	
	bool ReflectPosQuat(HookMath::PosQuat* t, float maxWidth)
	{
		bool changed = false;

		changed |= ReflectVector4(&t->m_Pos, maxWidth);
		changed |= ReflectQuaternion(&t->m_Quat, maxWidth);

		return changed;
	}

	template <typename T>
	bool ReflectDynamicPropertyData(T* data)
	{
		return false;
	}

	template <>
	bool ReflectDynamicPropertyData<void>(void* data)
	{
		ImGui::PushID(data);
		ImGui::AlignTextToFramePadding();
		ImGui::TreeNodeEx("Data", ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen);
		ImGui::NextColumn();
		ImGui::AlignTextToFramePadding();
		ImGui::Text("%08X", data);
		ImGui::NextColumn();
		ImGui::PopID();

		return false;
	}

	template <>
	bool ReflectDynamicPropertyData<bool>(bool* data)
	{
		char buffer[128];

		ImGui::PushID(data);
		ImGui::AlignTextToFramePadding();
		ImGui::TreeNodeEx("Value", ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen);
		ImGui::NextColumn();
		ImGui::AlignTextToFramePadding();
		sprintf_s(buffer, "##DynamicProperty_Value_Bool_%08X", (unsigned int)data);
		bool changed = ImGui::Checkbox(buffer, data);
		ImGui::NextColumn();
		ImGui::PopID();

		return changed;
	}

	template <>
	bool ReflectDynamicPropertyData<char>(char* data)
	{
		char buffer[128];
		int step = 1;
		int stepFast = 10;

		ImGui::PushID(data);
		ImGui::AlignTextToFramePadding();
		ImGui::TreeNodeEx("Value", ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen);
		ImGui::NextColumn();
		ImGui::AlignTextToFramePadding();
		sprintf_s(buffer, "##DynamicProperty_Value_Char_%08X", (unsigned int)data);
		bool changed = ImGui::InputScalar(buffer, ImGuiDataType_S8, data, &step, &stepFast, "%d");
		ImGui::NextColumn();
		ImGui::PopID();

		return changed;
	}

	template <>
	bool ReflectDynamicPropertyData<BYTE>(BYTE* data)
	{
		char buffer[128];
		int step = 1;
		int stepFast = 10;

		ImGui::PushID(data);
		ImGui::AlignTextToFramePadding();
		ImGui::TreeNodeEx("Value", ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen);
		ImGui::NextColumn();
		ImGui::AlignTextToFramePadding();
		sprintf_s(buffer, "##DynamicProperty_Value_U8_%08X", (unsigned int)data);
		bool changed = ImGui::InputScalar(buffer, ImGuiDataType_U8, data, &step, &stepFast, "%u");
		ImGui::NextColumn();
		ImGui::PopID();

		return changed;
	}

	template <>
	bool ReflectDynamicPropertyData<unsigned short>(unsigned short* data)
	{
		char buffer[128];
		int step = 1;
		int stepFast = 10;

		ImGui::PushID(data);
		ImGui::AlignTextToFramePadding();
		ImGui::TreeNodeEx("Value", ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen);
		ImGui::NextColumn();
		ImGui::AlignTextToFramePadding();
		sprintf_s(buffer, "##DynamicProperty_Value_UInt16_%08X", (unsigned int)data);
		bool changed = ImGui::InputScalar(buffer, ImGuiDataType_U16, data, &step, &stepFast, "%u");
		ImGui::NextColumn();
		ImGui::PopID();

		return changed;
	}

	template <>
	bool ReflectDynamicPropertyData<short>(short* data)
	{
		char buffer[128];
		int step = 1;
		int stepFast = 10;

		ImGui::PushID(data);
		ImGui::AlignTextToFramePadding();
		ImGui::TreeNodeEx("Value", ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen);
		ImGui::NextColumn();
		ImGui::AlignTextToFramePadding();
		sprintf_s(buffer, "##DynamicProperty_Value_Int16_%08X", (unsigned int)data);
		bool changed = ImGui::InputScalar(buffer, ImGuiDataType_S16, data, &step, &stepFast, "%d");
		ImGui::NextColumn();
		ImGui::PopID();

		return changed;
	}

	template <>
	bool ReflectDynamicPropertyData<unsigned int>(unsigned int* data)
	{
		char buffer[128];
		int step = 1;
		int stepFast = 10;

		ImGui::PushID(data);
		ImGui::AlignTextToFramePadding();
		ImGui::TreeNodeEx("Value", ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen);
		ImGui::NextColumn();
		ImGui::AlignTextToFramePadding();
		sprintf_s(buffer, "##DynamicProperty_Value_UInt_%08X", (unsigned int)data);
		bool changed = ImGui::InputScalar(buffer, ImGuiDataType_U32, data, &step, &stepFast, "%u");
		ImGui::NextColumn();
		ImGui::PopID();

		return changed;
	}

	template <>
	bool ReflectDynamicPropertyData<int>(int* data)
	{
		char buffer[128];
		int step = 1;
		int stepFast = 10;

		ImGui::PushID(data);
		ImGui::AlignTextToFramePadding();
		ImGui::TreeNodeEx("Value", ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen);
		ImGui::NextColumn();
		ImGui::AlignTextToFramePadding();
		sprintf_s(buffer, "##DynamicProperty_Value_Int_%08X", (unsigned int)data);
		bool changed = ImGui::InputScalar(buffer, ImGuiDataType_S32, data, &step, &stepFast, "%d");
		ImGui::NextColumn();
		ImGui::PopID();

		return changed;
	}

	template <>
	bool ReflectDynamicPropertyData<unsigned long long>(unsigned long long* data)
	{
		char buffer[128];
		int step = 1;
		int stepFast = 10;

		ImGui::PushID(data);
		ImGui::AlignTextToFramePadding();
		ImGui::TreeNodeEx("Value", ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen);
		ImGui::NextColumn();
		ImGui::AlignTextToFramePadding();
		sprintf_s(buffer, "##DynamicProperty_Value_UInt64_%08X", (unsigned int)data);
		bool changed = ImGui::InputScalar(buffer, ImGuiDataType_U64, data, &step, &stepFast, NULL);
		ImGui::NextColumn();
		ImGui::PopID();

		return changed;
	}

	template <>
	bool ReflectDynamicPropertyData<long long>(long long* data)
	{
		char buffer[128];
		int step = 1;
		int stepFast = 10;

		ImGui::PushID(data);
		ImGui::AlignTextToFramePadding();
		ImGui::TreeNodeEx("Value", ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen);
		ImGui::NextColumn();
		ImGui::AlignTextToFramePadding();
		sprintf_s(buffer, "##DynamicProperty_Value_Int64_%08X", (unsigned int)data);
		bool changed = ImGui::InputScalar(buffer, ImGuiDataType_S64, data, &step, &stepFast, NULL);
		ImGui::NextColumn();
		ImGui::PopID();

		return changed;
	}

	template <>
	bool ReflectDynamicPropertyData<float>(float* data)
	{
		char buffer[128];

		ImGui::PushID(data);
		ImGui::AlignTextToFramePadding();
		ImGui::TreeNodeEx("Value", ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen);
		ImGui::NextColumn();
		ImGui::AlignTextToFramePadding();
		sprintf_s(buffer, "##DynamicProperty_Value_Float_%08X", (unsigned int)data);
		bool changed = ImGui::DragFloat(buffer, data, 0.01f);
		ImGui::NextColumn();
		ImGui::PopID();

		return changed;
	}

	template <>
	bool ReflectDynamicPropertyData<HookMath::Vector2>(HookMath::Vector2* data)
	{
		ImGui::PushID(data);
		ImGui::AlignTextToFramePadding();
		ImGui::TreeNodeEx("Value", ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen);
		ImGui::NextColumn();
		ImGui::AlignTextToFramePadding();
		bool changed = ReflectVector2(data, ImGui::GetColumnWidth());
		ImGui::NextColumn();
		ImGui::PopID();

		return changed;
	}

	template <>
	bool ReflectDynamicPropertyData<HookMath::Vector3>(HookMath::Vector3* data)
	{
		ImGui::PushID(data);
		ImGui::AlignTextToFramePadding();
		ImGui::TreeNodeEx("Value", ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen);
		ImGui::NextColumn();
		ImGui::AlignTextToFramePadding();
		bool changed = ReflectVector3(data, ImGui::GetColumnWidth());
		ImGui::NextColumn();
		ImGui::PopID();

		return changed;
	}

	template <>
	bool ReflectDynamicPropertyData<HookMath::Vector4>(HookMath::Vector4* data)
	{
		ImGui::PushID(data);
		ImGui::AlignTextToFramePadding();
		ImGui::TreeNodeEx("Value", ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen);
		ImGui::NextColumn();
		ImGui::AlignTextToFramePadding();
		bool changed = ReflectVector4(data, ImGui::GetColumnWidth());
		ImGui::NextColumn();
		ImGui::PopID();

		return changed;
	}

	template <>
	bool ReflectDynamicPropertyData<HookMath::Quaternion>(HookMath::Quaternion* data)
	{
		ImGui::PushID(data);
		ImGui::AlignTextToFramePadding();
		ImGui::TreeNodeEx("Value", ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen);
		ImGui::NextColumn();
		ImGui::AlignTextToFramePadding();
		bool changed = ReflectQuaternion(data, ImGui::GetColumnWidth());
		ImGui::NextColumn();
		ImGui::PopID();

		return changed;
	}

	template <>
	bool ReflectDynamicPropertyData<HookMath::Matrix3x3>(HookMath::Matrix3x3* data)
	{
		ImGui::PushID(data);
		ImGui::AlignTextToFramePadding();
		ImGui::TreeNodeEx("Value", ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen);
		ImGui::NextColumn();
		ImGui::AlignTextToFramePadding();
		bool changed = ReflectMatrix3x3(data, ImGui::GetColumnWidth());
		ImGui::NextColumn();
		ImGui::PopID();

		return changed;
	}

	template <>
	bool ReflectDynamicPropertyData<HookMath::Transform>(HookMath::Transform* data)
	{
		ImGui::PushID(data);
		ImGui::AlignTextToFramePadding();
		ImGui::TreeNodeEx("Value", ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen);
		ImGui::NextColumn();
		ImGui::AlignTextToFramePadding();
		bool changed = ReflectTransform(data, ImGui::GetColumnWidth());
		ImGui::NextColumn();
		ImGui::PopID();

		return changed;
	}

	// --- Two-column property layout helpers ---

	void PropText(const char* name, const void* id, const char* fmt, ...)
	{
		ImGui::PushID(id);
		ImGui::AlignTextToFramePadding();
		ImGui::TreeNodeEx(name, ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen);
		ImGui::NextColumn();
		ImGui::AlignTextToFramePadding();

		va_list args;
		va_start(args, fmt);
		ImGui::TextV(fmt, args);
		va_end(args);

		ImGui::NextColumn();
		ImGui::PopID();
	}

	bool PropDragFloat(const char* name, float* value, float speed, float min, float max)
	{
		ImGui::PushID(value);
		ImGui::AlignTextToFramePadding();
		ImGui::TreeNodeEx(name, ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen);
		ImGui::NextColumn();
		ImGui::AlignTextToFramePadding();

		char buffer[128];
		sprintf_s(buffer, "##%s_%08X", name, (unsigned int)value);
		bool changed = ImGui::DragFloat(buffer, value, speed, min, max);

		ImGui::NextColumn();
		ImGui::PopID();
		return changed;
	}

	bool PropCheckbox(const char* name, bool* value)
	{
		ImGui::PushID(value);
		ImGui::AlignTextToFramePadding();
		ImGui::TreeNodeEx(name, ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen);
		ImGui::NextColumn();
		ImGui::AlignTextToFramePadding();

		char buffer[128];
		sprintf_s(buffer, "##%s_%08X", name, (unsigned int)value);
		bool changed = ImGui::Checkbox(buffer, value);

		ImGui::NextColumn();
		ImGui::PopID();
		return changed;
	}

	bool PropInputScalar(const char* name, ImGuiDataType type, void* value, const void* step)
	{
		ImGui::PushID(value);
		ImGui::AlignTextToFramePadding();
		ImGui::TreeNodeEx(name, ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen);
		ImGui::NextColumn();
		ImGui::AlignTextToFramePadding();

		char buffer[128];
		sprintf_s(buffer, "##%s_%08X", name, (unsigned int)value);
		bool changed = ImGui::InputScalar(buffer, type, value, step);

		ImGui::NextColumn();
		ImGui::PopID();
		return changed;
	}

	bool PropSliderByte(const char* name, BYTE* value, BYTE min, BYTE max)
	{
		ImGui::AlignTextToFramePadding();
		ImGui::Text(name);
		ImGui::NextColumn();
		ImGui::AlignTextToFramePadding();

		char buffer[128];
		sprintf_s(buffer, "##%s_%08X", name, (unsigned int)value);
		bool changed = ImGui::SliderScalar(buffer, ImGuiDataType_U8, value, &min, &max, "%d");

		ImGui::NextColumn();
		return changed;
	}

	bool PropVector2(const char* name, HookMath::Vector2* value)
	{
		ImGui::PushID(value);
		ImGui::AlignTextToFramePadding();
		ImGui::TreeNodeEx(name, ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen);
		ImGui::NextColumn();
		ImGui::AlignTextToFramePadding();
		bool changed = ReflectVector2(value, ImGui::GetColumnWidth());
		ImGui::NextColumn();
		ImGui::PopID();
		return changed;
	}

	bool PropVector3(const char* name, HookMath::Vector3* value)
	{
		ImGui::PushID(value);
		ImGui::AlignTextToFramePadding();
		ImGui::TreeNodeEx(name, ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen);
		ImGui::NextColumn();
		ImGui::AlignTextToFramePadding();
		bool changed = ReflectVector3(value, ImGui::GetColumnWidth());
		ImGui::NextColumn();
		ImGui::PopID();
		return changed;
	}

	bool PropVector4(const char* name, HookMath::Vector4* value)
	{
		ImGui::PushID(value);
		ImGui::AlignTextToFramePadding();
		ImGui::TreeNodeEx(name, ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen);
		ImGui::NextColumn();
		ImGui::AlignTextToFramePadding();
		bool changed = ReflectVector4(value, ImGui::GetColumnWidth());
		ImGui::NextColumn();
		ImGui::PopID();
		return changed;
	}

	bool PropQuaternion(const char* name, HookMath::Quaternion* value)
	{
		ImGui::PushID(value);
		ImGui::AlignTextToFramePadding();
		ImGui::TreeNodeEx(name, ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen);
		ImGui::NextColumn();
		ImGui::AlignTextToFramePadding();
		bool changed = ReflectQuaternion(value, ImGui::GetColumnWidth());
		ImGui::NextColumn();
		ImGui::PopID();
		return changed;
	}

	bool PropTransform(const char* name, HookMath::Transform* value)
	{
		ImGui::PushID(value);
		ImGui::AlignTextToFramePadding();
		ImGui::TreeNodeEx(name, ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen);
		ImGui::NextColumn();
		ImGui::AlignTextToFramePadding();
		bool changed = ReflectTransform(value, ImGui::GetColumnWidth());
		ImGui::NextColumn();
		ImGui::PopID();
		return changed;
	}

	bool PropTreeBegin(const char* name, const void* id, const char* fmt, ...)
	{
		ImGui::PushID(id);
		ImGui::AlignTextToFramePadding();
		bool open = ImGui::TreeNode(name, "%s", name);
		ImGui::NextColumn();
		ImGui::AlignTextToFramePadding();

		va_list args;
		va_start(args, fmt);
		ImGui::TextV(fmt, args);
		va_end(args);

		ImGui::NextColumn();

		if (!open)
		{
			ImGui::PopID();
		}

		return open;
	}

	void PropTreePop()
	{
		ImGui::TreePop();
		ImGui::PopID();
	}

	void PropNull(const char* name, const void* id)
	{
		ImGui::PushID(id);
		ImGui::AlignTextToFramePadding();
		ImGui::TreeNodeEx(name, ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen);
		ImGui::NextColumn();
		ImGui::AlignTextToFramePadding();
		ImGui::Text("%08X", id);
		ImGui::NextColumn();
		ImGui::PopID();
	}

	bool PropFlag(const char* label, unsigned int* flags, unsigned int bit)
	{
		ImGui::AlignTextToFramePadding();
		ImGui::Text(label);
		ImGui::NextColumn();
		ImGui::AlignTextToFramePadding();

		char buffer[128];
		sprintf_s(buffer, "##%s_%08X", label, (unsigned int)flags);
		bool changed = ImGui::CheckboxFlags(buffer, flags, bit);

		ImGui::NextColumn();
		return changed;
	}
}
