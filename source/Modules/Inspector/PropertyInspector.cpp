// Generic object inspector driven by the game's own class descriptors (scimitar reflection): every property of a
// class is listed with its type and offset, objects, handles, references and arrays can be expanded. Shows the display
// options, the object with id 2048, the player and the current world. Ported from AC4Tweaker's Inspector.cpp.
//
// Property and class names are CRC32 hashes in the descriptors, data\Inspector\Hashes.hl maps them back to names.
// It is an HLST file (see tools\MakeHashList.py): a header, then the zlib compressed list of names, one per line,
// hashed when the list is loaded. The toolkit's own HLST files use Oodle Kraken (algorithm 1), which only ships as a
// 64-bit DLL, so the game can only read zlib (algorithm 2).

#include "PropertyInspector.h"
#include "InspectorModule.h"
#include "GameView.h"
#include <AC4/HandleManager.h>
#include <AC4/ViewSurface.h>
#include <AC4/Scimitar/World/World.h>
#include <AC4/Scimitar/Entity/Entity.h>
#include <zlib.h>
#include <cstdio>
#include <fstream>
#include <string>
#include <unordered_map>
#include <vector>

namespace Inspector
{
	HandleContainer* Objects[256] = {};
	std::unordered_map<unsigned int, std::string> Hashes = {};
	static bool Initialized = false;
	static uint32_t Depth = 0;

	// --- Internal helpers ---

	bool IsObject(ClassDescriptor* descriptor)
	{
		ClassDescriptor* base = descriptor;
		while (base->m_ParentClassDescriptor)
			base = base->m_ParentClassDescriptor;
		return base->m_ParentID != 1;
	}

	// Resolve the actual class name for an object/handle/reference, preferring the runtime type
	static void ResolveClassName(char* buffer, int bufSize, ClassDescriptor* descriptor, Object* obj)
	{
		if (!descriptor || !descriptor->m_ClassName)
			return;

		sprintf_s(buffer, bufSize, "%s", descriptor->m_ClassName);

		if (IsObject(descriptor) && obj && obj->vftable)
		{
			ClassDescriptor* realDesc = obj->GetClassDescriptor();
			if (realDesc && realDesc->m_ClassName)
				sprintf_s(buffer, bufSize, "%s", realDesc->m_ClassName);
		}
	}

	// Common preamble for all primitive Reflect functions:
	// Shows label + tooltip in left column, returns unique ID for the widget
	static void ReflectPreamble(char* name, char* tooltip)
	{
		ImGui::Text(name);
		if (tooltip[0] != '\0')
			GuiHelpers::Tooltip(tooltip);
		ImGui::NextColumn();
	}

	static void ReflectPostamble()
	{
		ImGui::NextColumn();
		Depth++;
	}

	// --- Primitive reflect functions ---

	void ReflectBool(char* name, char* tooltip, bool* value)
	{
		ReflectPreamble(name, tooltip);
		char buf[256];
		sprintf_s(buf, "##Bool%s%08X%08X", name, (unsigned int)value, Depth);
		ImGui::Checkbox(buf, value);
		ReflectPostamble();
	}

	void ReflectU8(char* name, char* tooltip, BYTE* value)
	{
		static const ImU8 step = 1;
		ReflectPreamble(name, tooltip);
		char buf[256];
		sprintf_s(buf, "##U08%s%08X%08X", name, (unsigned int)value, Depth);
		ImGui::InputScalar(buf, ImGuiDataType_U8, value, &step);
		ReflectPostamble();
	}

	void ReflectU16(char* name, char* tooltip, WORD* value)
	{
		static const ImU16 step = 1;
		ReflectPreamble(name, tooltip);
		char buf[256];
		sprintf_s(buf, "##U16%s%08X%08X", name, (unsigned int)value, Depth);
		ImGui::InputScalar(buf, ImGuiDataType_U16, value, &step);
		ReflectPostamble();
	}

	void ReflectU32(char* name, char* tooltip, uint32_t* value)
	{
		static const ImU32 step = 1;
		ReflectPreamble(name, tooltip);
		char buf[256];
		sprintf_s(buf, "##U32%s%08X%08X", name, (unsigned int)value, Depth);
		ImGui::InputScalar(buf, ImGuiDataType_U32, value, &step);
		ReflectPostamble();
	}

	void ReflectU64(char* name, char* tooltip, uint64_t* value)
	{
		static const ImU64 step = 1;
		ReflectPreamble(name, tooltip);
		char buf[256];
		sprintf_s(buf, "##U64%s%08X%08X", name, (unsigned int)value, Depth);
		ImGui::InputScalar(buf, ImGuiDataType_U64, value, &step);
		ReflectPostamble();
	}

	void ReflectS8(char* name, char* tooltip, char* value)
	{
		static const ImS8 step = 1;
		ReflectPreamble(name, tooltip);
		char buf[256];
		sprintf_s(buf, "##S08%s%08X%08X", name, (unsigned int)value, Depth);
		ImGui::InputScalar(buf, ImGuiDataType_S8, value, &step);
		ReflectPostamble();
	}

	void ReflectS16(char* name, char* tooltip, short* value)
	{
		static const ImS16 step = 1;
		ReflectPreamble(name, tooltip);
		char buf[256];
		sprintf_s(buf, "##S16%s%08X%08X", name, (unsigned int)value, Depth);
		ImGui::InputScalar(buf, ImGuiDataType_S16, value, &step);
		ReflectPostamble();
	}

	void ReflectS32(char* name, char* tooltip, int32_t* value)
	{
		static const ImS32 step = 1;
		ReflectPreamble(name, tooltip);
		char buf[256];
		sprintf_s(buf, "##S32%s%08X%08X", name, (unsigned int)value, Depth);
		ImGui::InputScalar(buf, ImGuiDataType_S32, value, &step);
		ReflectPostamble();
	}

	void ReflectS64(char* name, char* tooltip, int64_t* value)
	{
		static const ImS64 step = 1;
		ReflectPreamble(name, tooltip);
		char buf[256];
		sprintf_s(buf, "##S64%s%08X%08X", name, (unsigned int)value, Depth);
		ImGui::InputScalar(buf, ImGuiDataType_S64, value, &step);
		ReflectPostamble();
	}

	void ReflectFloat(char* name, char* tooltip, float* value)
	{
		ReflectPreamble(name, tooltip);
		char buf[256];
		sprintf_s(buf, "##F32%s%08X%08X", name, (unsigned int)value, Depth);
		ImGui::DragFloat(buf, value, 0.1f);
		ReflectPostamble();
	}

	void ReflectVector2(char* name, char* tooltip, HookMath::Vector2* value)
	{
		ReflectPreamble(name, tooltip);
		GuiHelpers::ReflectVector2(value, ImGui::GetColumnWidth());
		ReflectPostamble();
	}

	void ReflectVector3(char* name, char* tooltip, HookMath::Vector3* value)
	{
		ReflectPreamble(name, tooltip);
		GuiHelpers::ReflectVector3(value, ImGui::GetColumnWidth());
		ReflectPostamble();
	}

	void ReflectVector4(char* name, char* tooltip, HookMath::Vector4* value)
	{
		ReflectPreamble(name, tooltip);
		GuiHelpers::ReflectVector4(value, ImGui::GetColumnWidth());
		ReflectPostamble();
	}

	void ReflectQuaternion(char* name, char* tooltip, HookMath::Quaternion* value)
	{
		ReflectPreamble(name, tooltip);
		GuiHelpers::ReflectQuaternion(value, ImGui::GetColumnWidth());
		ReflectPostamble();
	}

	void ReflectTransform(char* name, char* tooltip, HookMath::Transform* value)
	{
		ReflectPreamble(name, tooltip);
		GuiHelpers::ReflectTransform(value, ImGui::GetColumnWidth());
		ReflectPostamble();
	}

	// --- Array reflection ---

	void ReflectDynamicSmallArrayValues(char* name, uint64_t type, uint32_t classHash, SmallArrayData* array)
	{
		char buffer[512] = {};
		void* data = (void*)array->m_ArrayData;

		ClassDescriptor* descriptor = nullptr;
		if (classHash)
			descriptor = Global::ClassManager::GetClass(classHash);

		for (int i = 0; i < (int)array->GetSize(); i++)
		{
			sprintf_s(buffer, "%s %08ld", name, i);

			Object** objPtr = nullptr;
			Handle* handlePtr = nullptr;
			Reference* refPtr = nullptr;

			switch (type)
			{
			case bt_Bool:  ReflectBool(buffer, (char*)"", &((bool*)data)[i]); break;
			case bt_Char:
			case bt_Signed_8:  ReflectS8(buffer, (char*)"", &((char*)data)[i]); break;
			case bt_Unsigned_8:  ReflectU8(buffer, (char*)"", &((BYTE*)data)[i]); break;
			case bt_Signed_16:  ReflectS16(buffer, (char*)"", &((short*)data)[i]); break;
			case bt_Unsigned_16:  ReflectU16(buffer, (char*)"", &((WORD*)data)[i]); break;
			case bt_Signed_32:  ReflectS32(buffer, (char*)"", &((int32_t*)data)[i]); break;
			case bt_Unsigned_32:  ReflectU32(buffer, (char*)"", &((uint32_t*)data)[i]); break;
			case bt_Signed_64:  ReflectS64(buffer, (char*)"", &((int64_t*)data)[i]); break;
			case bt_Unsigned_64:
			case bt_ObjectID: ReflectU64(buffer, (char*)"", &((uint64_t*)data)[i]); break;
			case bt_Float: ReflectFloat(buffer, (char*)"", &((float*)data)[i]); break;
			case bt_Vector2: ReflectVector2(buffer, (char*)"", &((HookMath::Vector2*)data)[i]); break;
			case bt_Vector3: ReflectVector3(buffer, (char*)"", &((HookMath::Vector3*)data)[i]); break;
			case bt_Vector4: ReflectVector4(buffer, (char*)"", &((HookMath::Vector4*)data)[i]); break;
			case bt_Quaternion: ReflectQuaternion(buffer, (char*)"", &((HookMath::Quaternion*)data)[i]); break;
			case bt_Matrix44: ReflectTransform(buffer, (char*)"", &((HookMath::Transform*)data)[i]); break;

			case bt_Handle:
				handlePtr = &((Handle*)data)[i];
				ResolveClassName(buffer, sizeof(buffer), descriptor,
					(handlePtr && handlePtr->IsValid() && handlePtr->m_HandleContainer->m_Object) ? (Object*)handlePtr->m_HandleContainer->m_Object : nullptr);
				ReflectHandle(buffer, (char*)"", handlePtr);
				break;

			case bt_Object:
				if (descriptor && descriptor->m_ClassName)
				{
					Object* obj = (Object*)(((BYTE*)data) + descriptor->m_ClassSize * i);
					ResolveClassName(buffer, sizeof(buffer), descriptor, obj);
					ReflectObjectProperty(buffer, (char*)"", classHash, obj);
				}
				break;

			case bt_ObjectPtr:
				objPtr = &((Object**)data)[i];
				if (descriptor && descriptor->m_ClassName)
				{
					ResolveClassName(buffer, sizeof(buffer), descriptor, objPtr ? *objPtr : nullptr);
				}
				ReflectObjectPtrProperty(buffer, (char*)"", classHash, objPtr);
				break;

			case bt_BaseObjectPtr:
				objPtr = &((Object**)data)[i];
				if (descriptor && descriptor->m_ClassName)
				{
					ResolveClassName(buffer, sizeof(buffer), descriptor, objPtr ? *objPtr : nullptr);
				}
				ReflectBaseObjectPtrProperty(buffer, (char*)"", classHash, objPtr);
				break;

			case bt_BaseObject:
				if (descriptor && descriptor->m_ClassName)
				{
					Object* obj = (Object*)(((BYTE*)data) + descriptor->m_ClassSize * i);
					ResolveClassName(buffer, sizeof(buffer), descriptor, obj);
					ReflectBaseObjectProperty(buffer, (char*)"", classHash, obj);
				}
				break;

			case bt_Reference:
				refPtr = &((Reference*)data)[i];
				if (descriptor && descriptor->m_ClassName)
				{
					ResolveClassName(buffer, sizeof(buffer), descriptor,
						(refPtr && refPtr->IsValid() && refPtr->m_HandleContainer->m_Object) ? (Object*)refPtr->m_HandleContainer->m_Object : nullptr);
				}
				ReflectReference(buffer, (char*)"", refPtr);
				break;

			default:
				return;
			}
		}
	}

	void ReflectDynamicSmallArray(char* name, char* tooltip, uint64_t type, uint32_t classHash, SmallArrayData* array)
	{
		if (array->GetSize() == 0)
		{
			ImGui::Text(name);
			ImGui::NextColumn();
			ImGui::Text("Empty array");
			ImGui::NextColumn();
			return;
		}

		char buffer[256] = {};
		sprintf_s(buffer, "##%s%08X%08X", name, (unsigned int)array, Depth);

		bool treeNode = ImGui::TreeNode(buffer, name);

		if (tooltip[0] != '\0')
			GuiHelpers::Tooltip(tooltip);

		ImGui::NextColumn();
		ImGui::Text("Type: %ld", type);
		ImGui::NextColumn();

		if (treeNode)
		{
			ReflectDynamicSmallArrayValues(name, type, classHash, array);
			ImGui::TreePop();
		}

		Depth++;
	}

	// --- Object/Handle/Reference reflection ---

	void ReflectObjectProperty(char* name, char* tooltip, uint32_t classHash, Object* value)
	{
		char nameBuffer[512] = {};

		if (auto search = Hashes.find(classHash); search != Hashes.end())
			sprintf_s(nameBuffer, "%s %s", name, search->second.c_str());
		else
			sprintf_s(nameBuffer, "%s %08X", name, classHash);

		if (!value)
		{
			ImGui::Text(name);
			if (tooltip[0] != '\0')
				GuiHelpers::Tooltip(tooltip);
			ImGui::NextColumn();
			ImGui::Text("0x%08X", 0);
			ImGui::NextColumn();
			return;
		}

		char buffer[512] = {};
		sprintf_s(buffer, "##%s%08X%08X%08X", nameBuffer, classHash, (unsigned int)value, Depth);

		bool treeNode = ImGui::TreeNode(buffer, nameBuffer);

		if (tooltip[0] != '\0')
			GuiHelpers::Tooltip(tooltip);

		ImGui::NextColumn();
		ImGui::Text("0x%08X", value);
		ImGui::NextColumn();

		if (treeNode)
		{
			ClassDescriptor* baseDescriptor = Global::ClassManager::GetClass(classHash);

			if (baseDescriptor->m_ParentID == 1)
				ReflectObjectProperties(value, baseDescriptor);
			else
				ReflectObjectProperties(value, value->GetClassDescriptor());

			ImGui::TreePop();
		}

		Depth++;
	}

	void ReflectBaseObjectProperty(char* name, char* tooltip, uint32_t classHash, Object* value)
	{
		ReflectObjectProperty(name, tooltip, classHash, value);
	}

	void ReflectObjectPtrProperty(char* name, char* tooltip, uint32_t classHash, Object** value)
	{
		if (value)
			ReflectObjectProperty(name, tooltip, classHash, *value);
	}

	void ReflectBaseObjectPtrProperty(char* name, char* tooltip, uint32_t classHash, Object** value)
	{
		if (value)
			ReflectBaseObjectProperty(name, tooltip, classHash, *value);
	}

	void ReflectReference(char* name, char* tooltip, Reference* ref)
	{
		ReflectHandle(name, tooltip, (Handle*)ref);
	}

	void ReflectHandle(char* name, char* tooltip, Handle* handle)
	{
		if (!handle)
			return;

		if (!handle->IsValid())
		{
			ImGui::Text(name);
			if (tooltip[0] != '\0')
				GuiHelpers::Tooltip(tooltip);
			ImGui::NextColumn();
			ImGui::Text("Invalid Handle");
			ImGui::NextColumn();
			return;
		}

		char buffer[256] = {};
		sprintf_s(buffer, "##%s%08X%08X", name, (unsigned int)handle, Depth);

		bool treeNode = ImGui::TreeNode(buffer, name);

		if (tooltip[0] != '\0')
			GuiHelpers::Tooltip(tooltip);

		ImGui::NextColumn();
		ImGui::Text("0x%016llX", handle->m_HandleContainer->m_ObjectID);
		ImGui::NextColumn();

		if (treeNode)
		{
			if (handle->m_HandleContainer->m_Object)
				ReflectManagedObjectProperties(handle->m_HandleContainer->m_Object);

			ImGui::TreePop();
		}

		Depth++;
	}

	// --- Property dispatch ---

	void ReflectObjectProperty(Object* obj, bool isObject, PropertyDescriptor* property)
	{
		if (isObject && !property->m_PropertyAccessInfo.m_DirectAccessInfo.m_Offset)
			return;

		void* offset = ((BYTE*)obj) + property->m_PropertyAccessInfo.m_DirectAccessInfo.m_Offset;
		char nameBuffer[256] = {};
		char tooltipBuffer[512] = {};

		if (auto search = Hashes.find(property->m_PropertyID); search != Hashes.end())
			sprintf_s(nameBuffer, "%s", search->second.c_str());
		else
			sprintf_s(nameBuffer, "%08X", property->m_PropertyID);

		sprintf_s(tooltipBuffer, "Type: %ld\nOffset: %ld", (int)property->m_PropertyAccessInfo.m_Type.m_Type, property->m_PropertyAccessInfo.m_DirectAccessInfo.m_Offset);

		switch (property->m_PropertyAccessInfo.m_Type.m_Type)
		{
		case bt_Bool:  ReflectBool(nameBuffer, tooltipBuffer, (bool*)offset); break;
		case bt_Char:
		case bt_Signed_8:  ReflectS8(nameBuffer, tooltipBuffer, (char*)offset); break;
		case bt_Unsigned_8:  ReflectU8(nameBuffer, tooltipBuffer, (BYTE*)offset); break;
		case bt_Signed_16:  ReflectS16(nameBuffer, tooltipBuffer, (short*)offset); break;
		case bt_Unsigned_16:  ReflectU16(nameBuffer, tooltipBuffer, (WORD*)offset); break;
		case bt_Signed_32:  ReflectS32(nameBuffer, tooltipBuffer, (int32_t*)offset); break;
		case bt_Unsigned_32:  ReflectU32(nameBuffer, tooltipBuffer, (uint32_t*)offset); break;
		case bt_Signed_64:  ReflectS64(nameBuffer, tooltipBuffer, (int64_t*)offset); break;
		case bt_Unsigned_64:
		case bt_ObjectID: ReflectU64(nameBuffer, tooltipBuffer, (uint64_t*)offset); break;
		case bt_Float: ReflectFloat(nameBuffer, tooltipBuffer, (float*)offset); break;
		case bt_Vector2: ReflectVector2(nameBuffer, tooltipBuffer, (HookMath::Vector2*)offset); break;
		case bt_Vector3: ReflectVector3(nameBuffer, tooltipBuffer, (HookMath::Vector3*)offset); break;
		case bt_Vector4: ReflectVector4(nameBuffer, tooltipBuffer, (HookMath::Vector4*)offset); break;
		case bt_Quaternion: ReflectQuaternion(nameBuffer, tooltipBuffer, (HookMath::Quaternion*)offset); break;
		case bt_Matrix44: ReflectTransform(nameBuffer, tooltipBuffer, (HookMath::Transform*)offset); break;
		case bt_Handle: ReflectHandle(nameBuffer, tooltipBuffer, (Handle*)offset); break;
		case bt_Object: ReflectObjectProperty(nameBuffer, tooltipBuffer, (uint32_t)property->m_PropertyAccessInfo.m_Type.m_ID, (Object*)offset); break;
		case bt_ObjectPtr: ReflectObjectPtrProperty(nameBuffer, tooltipBuffer, (uint32_t)property->m_PropertyAccessInfo.m_Type.m_ID, (Object**)offset); break;
		case bt_BaseObjectPtr: ReflectBaseObjectPtrProperty(nameBuffer, tooltipBuffer, (uint32_t)property->m_PropertyAccessInfo.m_Type.m_ID, (Object**)offset); break;
		case bt_BaseObject: ReflectBaseObjectProperty(nameBuffer, tooltipBuffer, (uint32_t)property->m_PropertyAccessInfo.m_Type.m_ID, (Object*)offset); break;
		case bt_Reference: ReflectReference(nameBuffer, tooltipBuffer, (Reference*)offset); break;
		case bt_DynamicSmallArray: ReflectDynamicSmallArray(nameBuffer, tooltipBuffer, property->m_PropertyAccessInfo.m_Type.m_AssociatedType_Or_BitSize, (uint32_t)property->m_PropertyAccessInfo.m_Type.m_ID, (SmallArrayData*)offset); break;

		default:
			ImGui::Text("Property %s type: %lld offset: %ld", nameBuffer, property->m_PropertyAccessInfo.m_Type.m_Type, property->m_PropertyAccessInfo.m_DirectAccessInfo.m_Offset);
			ImGui::NextColumn();
			ImGui::Text("0x%08X", offset);
			ImGui::NextColumn();
			Depth++;
			break;
		}
	}

	void ReflectObjectProperties(Object* obj, ClassDescriptor* descriptor)
	{
		if (descriptor->m_ParentClassDescriptor)
			ReflectObjectProperties(obj, descriptor->m_ParentClassDescriptor);

		bool isObject = IsObject(descriptor);
		for (int i = 0; i < descriptor->m_NbProperties; i++)
			ReflectObjectProperty(obj, isObject, &descriptor->m_Properties[i]);
	}

	void ReflectObjectProperties(Object* obj)
	{
		ReflectObjectProperties(obj, obj->GetClassDescriptor());
	}

	void ReflectManagedObjectProperties(ManagedObject* obj)
	{
		ImGui::Text("Object Flags");
		ImGui::NextColumn();
		ImGui::Text("0x%08X", obj->m_ObjectFlags);
		ImGui::NextColumn();
		ReflectObjectProperties((Object*)obj);
	}

	// --- Inspector tab ---

	void ReflectDisplayOptions()
	{
		ViewSurface* viewSurface = ViewSurface::GetInstance();
		ClassDescriptor* descriptor = Global::ClassManager::GetClass(470169515);

		if (!descriptor || !viewSurface)
			return;

		bool treeNode = ImGui::TreeNode("##m_DisplayOptions", "Display Options");
		ImGui::NextColumn();
		ImGui::Text("");
		ImGui::NextColumn();

		if (treeNode)
		{
			ReflectObjectProperties((Object*)&viewSurface->m_DisplayOptions, descriptor);
			ImGui::TreePop();
		}

		Depth++;
	}

	#pragma pack(push, 1)
	struct HashListHeader
	{
		uint32_t Magic;
		int32_t Version;
		uint8_t CompressionAlgorithm;
		uint8_t Reserved[3];
		int32_t UncompressedSize;
		int32_t CompressedSize;
	};
	#pragma pack(pop)

	// "HLST"
	constexpr uint32_t HashListMagic = 0x54534C48;
	constexpr uint8_t HashListOodleKraken = 1;
	constexpr uint8_t HashListZlib = 2;

	// Reads an HLST file into Hashes, false (and logged) if it can't be read
	bool LoadHashes(const std::filesystem::path& path)
	{
		std::ifstream file(path, std::ios::binary);

		if (!file)
		{
			cp::LogWarning("%s not found, the inspector shows hashes instead of names", path.string().c_str());

			return false;
		}

		HashListHeader header = {};
		file.read(reinterpret_cast<char*>(&header), sizeof(header));

		if (!file || header.Magic != HashListMagic || header.Version != 1)
		{
			cp::LogError("%s is not an HLST version 1 file", path.string().c_str());

			return false;
		}

		if (header.CompressionAlgorithm != HashListZlib)
		{
			cp::LogError("%s uses compression algorithm %u, only zlib (%u) can be read in game%s", path.string().c_str(), header.CompressionAlgorithm, HashListZlib,
				header.CompressionAlgorithm == HashListOodleKraken ? ", repack it with tools\\MakeHashList.py" : "");

			return false;
		}

		if (header.CompressedSize <= 0 || header.UncompressedSize <= 0)
		{
			cp::LogError("%s has invalid sizes", path.string().c_str());

			return false;
		}

		std::vector<uint8_t> compressed(header.CompressedSize);
		std::string text(header.UncompressedSize, '\0');
		file.read(reinterpret_cast<char*>(compressed.data()), compressed.size());

		uLongf textSize = (uLongf)text.size();

		if (!file || uncompress(reinterpret_cast<Bytef*>(text.data()), &textSize, compressed.data(), (uLong)compressed.size()) != Z_OK || textSize != text.size())
		{
			cp::LogError("%s is truncated or corrupt", path.string().c_str());

			return false;
		}

		size_t start = 0;

		while (start < text.size())
		{
			size_t end = text.find('\n', start);

			if (end == std::string::npos)
			{
				end = text.size();
			}

			size_t length = end - start;

			if (length && text[start + length - 1] == '\r')
			{
				length--;
			}

			if (length)
			{
				uint32_t hash = (uint32_t)crc32(0, reinterpret_cast<const Bytef*>(text.data() + start), (uInt)length);
				Hashes.try_emplace(hash, text, start, length);
			}

			start = end + 1;
		}

		cp::Log("Loaded %u names from %s", (unsigned)Hashes.size(), path.string().c_str());

		return true;
	}

	void Init()
	{
		if (!Initialized)
		{
			LoadHashes(cp::GetDirectory() / "data" / "Inspector" / "Hashes.hl");
			Initialized = true;
		}

		HandleManager* manager = HandleManager::GetInstance();

		if (HandleContainer* container = manager->FindContainer(2048, nullptr))
			Objects[0] = container;

		if (Entity* player = (Entity*)Player::GetPlayer())
		{
			if (HandleContainer* container = manager->FindContainer(0, player))
				Objects[1] = container;
		}

		if (World* world = World::GetCurrentWorld())
		{
			if (HandleContainer* container = manager->FindContainer(0, world))
				Objects[2] = container;
		}

		Depth = 0;
	}
}

void __cdecl Panels::RenderInspector(void*)
{
	Inspector::Init();

	ImGui::Columns(2);

	Inspector::ReflectDisplayOptions();

	for (int i = 0; i < 256; i++)
	{
		if (Inspector::Objects[i])
			Inspector::ReflectHandle((char*)"Object", (char*)"", (Handle*)&Inspector::Objects[i]);
	}

	ImGui::Columns(1);
}
