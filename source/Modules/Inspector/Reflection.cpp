// Hand written reflection of the game's entity, component and graphic object classes for the entity inspector, and
// the bone overlay. Ported from AC4Tweaker's gui.cpp (the Reflect* functions, ReflectEntity and RenderSkeleton).
//
// Every view is a two column ImGui tree (name, value) built from the GuiHelpers Prop* helpers. Most values can be
// edited in place, entity flags call Entity::FlagsChanged (and the shadow/reflection variants) after a change so the
// game picks them up.

#include "Reflection.h"
#include "InspectorModule.h"
#include "GameView.h"
#include <cstdio>

namespace Gui
{
	template <typename T>
	void ReflectReference(Reference* ref, const char* name)
	{
		if (!ref->IsValid())
		{
			GuiHelpers::PropNull(name, ref);
		}
		else
		{
			if (GuiHelpers::PropTreeBegin(name, ref, "Reference"))
			{
				if (ref->m_HandleContainer)
				{
					ReflectHandleContainer<T>(ref->m_HandleContainer);
				}
				GuiHelpers::PropTreePop();
			}
		}
	}

	template <typename T>
	void ReflectHandle(Handle* ref, const char* name)
	{
		if (!ref->IsValid())
		{
			GuiHelpers::PropNull(name, ref);
		}
		else
		{
			if (GuiHelpers::PropTreeBegin(name, ref, "Handle"))
			{
				if (ref->m_HandleContainer)
				{
					ReflectHandleContainer<T>(ref->m_HandleContainer);
				}
				GuiHelpers::PropTreePop();
			}
		}
	}

	template <typename T>
	void ReflectHandleContainer(HandleContainer* container)
	{
		if (GuiHelpers::PropTreeBegin("Handle Container", container, "%08X", container))
		{
			ReflectManagedObject<T>(container->m_Object);
			GuiHelpers::PropText("Soft Reference Count", &container->m_SoftRefCount, "%ld", container->m_SoftRefCount);
			GuiHelpers::PropText("Hard Reference Count", &container->m_HardRefCount, "%ld", container->m_HardRefCount);
			GuiHelpers::PropText("Object ID", &container->m_ObjectID, "%016llx", container->m_ObjectID);
			GuiHelpers::PropTreePop();
		}
	}

	template <typename T>
	void ReflectSmallArray(SmallArray<T>* array, const char* name, const char* objectName)
	{
		ImGui::PushID(array);
		ImGui::AlignTextToFramePadding();
		bool node_open = ImGui::TreeNode(name, name);

		if (array)
		{
			ImGui::NextColumn();
			ImGui::AlignTextToFramePadding();
			ImGui::Text("%s[]", objectName);
			ImGui::NextColumn();

			if (node_open)
			{
				for (int i = 0; i < array->GetSize(); i++)
				{
					T* element = array->GetElement(i);
					ReflectObject<T>(element);
				}

				ImGui::TreePop();
			}
		}
		else
		{
			ImGui::NextColumn();
			ImGui::AlignTextToFramePadding();
			ImGui::Text("%08X", array);
			ImGui::NextColumn();
		}

		ImGui::PopID();
	}

	template <>
	void ReflectSmallArray<unsigned int>(SmallArray<unsigned int>* array, const char* name, const char* objectName)
	{
		ImGui::PushID(array);
		ImGui::AlignTextToFramePadding();
		bool node_open = ImGui::TreeNode(name, name);

		if (array)
		{
			ImGui::NextColumn();
			ImGui::AlignTextToFramePadding();
			ImGui::Text("%s[]", objectName);
			ImGui::NextColumn();

			if (node_open)
			{
				for (int i = 0; i < array->GetSize(); i++)
				{
					unsigned int* element = array->GetElement(i);
					GuiHelpers::PropText("unsigned int", element, "%ld", *element);
				}

				ImGui::TreePop();
			}
		}
		else
		{
			ImGui::NextColumn();
			ImGui::AlignTextToFramePadding();
			ImGui::Text("%08X", array);
			ImGui::NextColumn();
		}

		ImGui::PopID();
	}

	template <typename T>
	void ReflectSmallPtrArray(SmallArray<T*>* array, const char* name, const char* objectName)
	{
		ImGui::PushID(array);
		ImGui::AlignTextToFramePadding();
		bool node_open = ImGui::TreeNode(name, name);

		if (array)
		{
			ImGui::NextColumn();
			ImGui::AlignTextToFramePadding();
			ImGui::Text("%s[]", objectName);
			ImGui::NextColumn();

			if (node_open)
			{
				for (int i = 0; i < array->GetSize(); i++)
				{
					T** element = array->GetElement(i);
					ReflectObject<T>(*element);
				}

				ImGui::TreePop();
			}
		}
		else
		{
			ImGui::NextColumn();
			ImGui::AlignTextToFramePadding();
			ImGui::Text("%08X", array);
			ImGui::NextColumn();
		}

		ImGui::PopID();
	}

	template <typename T>
	void ReflectSmallReferencePtrArray(SmallArray<Reference*>* array, const char* name, const char* objectName)
	{
		ImGui::PushID(array);
		ImGui::AlignTextToFramePadding();
		bool node_open = ImGui::TreeNode(name, name);

		if (array)
		{
			ImGui::NextColumn();
			ImGui::AlignTextToFramePadding();
			ImGui::Text("%s[]", objectName);
			ImGui::NextColumn();

			if (node_open)
			{
				for (int i = 0; i < array->GetSize(); i++)
				{
					Reference* element = (Reference*)array->GetElement(i);
					ReflectReference<T>(element, objectName);
				}

				ImGui::TreePop();
			}
		}
		else
		{
			ImGui::NextColumn();
			ImGui::AlignTextToFramePadding();
			ImGui::Text("%08X", array);
			ImGui::NextColumn();
		}

		ImGui::PopID();
	}

	template <typename T>
	void ReflectSmallReferenceArray(SmallArray<Reference>* array, const char* name, const char* objectName)
	{
		ImGui::PushID(array);
		ImGui::AlignTextToFramePadding();
		bool node_open = ImGui::TreeNode(name, name);

		if (array)
		{
			ImGui::NextColumn();
			ImGui::AlignTextToFramePadding();
			ImGui::Text("%s[]", objectName);
			ImGui::NextColumn();

			if (node_open)
			{
				for (int i = 0; i < array->GetSize(); i++)
				{
					ReflectReference<T>(array->GetElement(i), objectName);
				}

				ImGui::TreePop();
			}
		}
		else
		{
			ImGui::NextColumn();
			ImGui::AlignTextToFramePadding();
			ImGui::Text("%08X", array);
			ImGui::NextColumn();
		}

		ImGui::PopID();
	}

	template <typename T>
	void ReflectObject(T* object)
	{
		GuiHelpers::PropNull("Object", object);
	}

	template <typename T>
	void ReflectManagedObject(ManagedObject* object)
	{
		if (object)
		{
			ClassDescriptor* descriptor = object->GetClassDescriptor();

			if (GuiHelpers::PropTreeBegin(descriptor->m_ClassName, object, "Managed Object %08X", object))
			{
				GuiHelpers::PropText("Object Flags", &object->m_ObjectFlags, "%08X", object->m_ObjectFlags);
				GuiHelpers::PropTreePop();
			}
		}
		else
		{
			GuiHelpers::PropNull("Managed Object", object);
		}
	}

	template <>
	void ReflectManagedObject<Component>(ManagedObject* object)
	{
		if (object)
		{
			ClassDescriptor* descriptor = object->GetClassDescriptor();
			Component* comp = (Component*)object;

			if (GuiHelpers::PropTreeBegin(descriptor->m_ClassName, (void*)(int)comp, "%08X", comp))
			{
				// Enabled checkbox - custom handling (not a simple bool prop)
				ImGui::PushID(((BYTE*)&comp->m_ObjectFlags) + 3);
				ImGui::AlignTextToFramePadding();
				ImGui::TreeNodeEx("Enabled", ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen);
				ImGui::NextColumn();
				ImGui::AlignTextToFramePadding();
				bool enabled = comp->GetEnabled();
				if (ImGui::Checkbox("##Enabled", &enabled))
				{
					comp->SetEnabled(!comp->GetEnabled());
				}
				ImGui::NextColumn();
				ImGui::PopID();

				GuiHelpers::PropText("Flags", &comp->m_ObjectFlags, "%08X", comp->m_ObjectFlags);
				GuiHelpers::PropTreePop();
			}
		}
		else
		{
			GuiHelpers::PropNull("Managed Object", object);
		}
	}

	template <>
	void ReflectManagedObject<LODSelector>(ManagedObject* object)
	{
		if (object)
		{
			ClassDescriptor* descriptor = object->GetClassDescriptor();
			LODSelector* selector = (LODSelector*)object;

			if (GuiHelpers::PropTreeBegin(descriptor->m_ClassName, (void*)(int)selector, "%08X", selector))
			{
				GuiHelpers::PropText("Object Flags", &selector->m_ObjectFlags, "%08X", selector->m_ObjectFlags);

				ImGui::PushID(&selector->m_LODDescs);
				ImGui::AlignTextToFramePadding();
				char buffer[128];
				sprintf_s(buffer, "LOD Descriptors##LODSelector_m_LODDescs_%08X", (unsigned int)selector);
				bool m_LODDescs_node_open = ImGui::TreeNode(buffer);
				ImGui::NextColumn();
				ImGui::AlignTextToFramePadding();
				ImGui::Text("LODDescriptor[5]");
				ImGui::NextColumn();
				if (m_LODDescs_node_open)
				{
					for (int i = 0; i < 5; i++)
					{
						ReflectObject<LODDescriptor>(&selector->m_LODDescs[i]);
					}

					ImGui::TreePop();
				}
				ImGui::PopID();

				ReflectLODSelectorFlags(selector);
				ReflectObject<LODLut>(&selector->m_LODLut);

				GuiHelpers::PropTreePop();
			}
		}
		else
		{
			GuiHelpers::PropNull("Managed Object", object);
		}
	}

	template <>
	void ReflectManagedObject<Mesh>(ManagedObject* object)
	{
		if (object)
		{
			ClassDescriptor* descriptor = object->GetClassDescriptor();
			Mesh* mesh = (Mesh*)object;

			if (GuiHelpers::PropTreeBegin(descriptor->m_ClassName, (void*)(int)mesh, "%08X", mesh))
			{
				GuiHelpers::PropText("Object Flags", &mesh->m_ObjectFlags, "%08X", mesh->m_ObjectFlags);
				GuiHelpers::PropText("Sub-Meshes", &mesh->m_SubMeshes, "%08X", mesh->m_SubMeshes);
				GuiHelpers::PropText("Dynamic Mesh Vertex Count", &mesh->m_DynamicMeshVertexCount, "%08X", mesh->m_DynamicMeshVertexCount);
				GuiHelpers::PropText("Dynamic Mesh Index Count", &mesh->m_DynamicMeshIndexCount, "%08X", mesh->m_DynamicMeshIndexCount);
				GuiHelpers::PropText("User Category", &mesh->m_UserCategory, "%08X", mesh->m_UserCategory);
				GuiHelpers::PropText("Compiled Mesh", &mesh->m_CompiledMesh, "%08X", mesh->m_CompiledMesh);

				ReflectSmallReferenceArray<Material>(&mesh->m_CompiledMeshMaterials, "Compiled Mesh Materials", "Material");
				ReflectSmallArray<MeshBone>(&mesh->m_Bones, "Bones", "MeshBone");
				ReflectMeshFlags(mesh);

				GuiHelpers::PropTreePop();
			}
		}
		else
		{
			GuiHelpers::PropNull("Managed Object", object);
		}
	}

	template <>
	void ReflectManagedObject<Material>(ManagedObject* object)
	{
		if (object)
		{
			ClassDescriptor* descriptor = object->GetClassDescriptor();
			Material* material = (Material*)object;

			if (GuiHelpers::PropTreeBegin(descriptor->m_ClassName, (void*)(int)material, "%08X", material))
			{
				GuiHelpers::PropText("Object Flags", &material->m_ObjectFlags, "%08X", material->m_ObjectFlags);

				ReflectReference<ManagedObject>(&material->m_MaterialTemplate, "Material Template");
				ReflectReference<TextureSet>(&material->m_TextureSet, "Texture Set");
				ReflectMaterialFlags(material);
				ReflectSmallPtrArray<void>(&material->m_MaterialAddons, "Material Addons");
				ReflectReference<ManagedObject>(&material->m_BackFaceMaterial, "Back-Face Material");

				GuiHelpers::PropDragFloat("Fog Far Factor Transparent", &material->m_FogFarFactorTransparent);
				GuiHelpers::PropDragFloat("Fog Mist Factor Transparent", &material->m_FogMistFactorTransparent);
				GuiHelpers::PropDragFloat("Fog Height Factor Transparent", &material->m_FogHeightFactorTransparent);
				GuiHelpers::PropText("Category", &material->m_Category, "%ld", material->m_Category);

				ReflectObject<Mask>(&material->m_Mask);
				ReflectObject<Mask16>(&material->m_MaterialMatchMask);

				GuiHelpers::PropCheckbox("Dirty Flag", &material->m_DirtyFlag);

				// Update All Properties button
				char buffer[128];
				ImGui::AlignTextToFramePadding();
				sprintf_s(buffer, "Material Properties##Material_UpdateAllProperties_Node_%08X", (unsigned int)material);
				ImGui::TreeNodeEx(buffer, ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen);
				ImGui::NextColumn();
				sprintf_s(buffer, "Update All##Material_UpdateAllProperties_%08X", (unsigned int)material);
				if (ImGui::Button(buffer))
				{
					material->UpdateAllProperties();
				}
				ImGui::NextColumn();

				unsigned int changedProperty = ReflectDynamicProperties(&material->m_DynamicProperties);
				if (changedProperty)
				{
					material->UpdateProperty(changedProperty);
				}

				GuiHelpers::PropTreePop();
			}
		}
		else
		{
			GuiHelpers::PropNull("Managed Object", object);
		}
	}

	template <>
	void ReflectManagedObject<LiteRagdoll>(ManagedObject* object)
	{
		if (object)
		{
			ClassDescriptor* descriptor = object->GetClassDescriptor();
			LiteRagdoll* ragdoll = (LiteRagdoll*)object;

			if (GuiHelpers::PropTreeBegin(descriptor->m_ClassName, object, "%08X", object))
			{
				GuiHelpers::PropText("Object Flags", &object->m_ObjectFlags, "%08X", object->m_ObjectFlags);
				ReflectSmallArray<LiteRagdollCapsule>(&ragdoll->m_Capsules, "Capsules", "LiteRagdollCapsule");
				ReflectSmallArray<LiteRagdollExternalCapsule>(&ragdoll->m_ExternalCapsules, "External Capsules", "LiteRagdollExternalCapsule");
				GuiHelpers::PropTreePop();
			}
		}
		else
		{
			GuiHelpers::PropNull("Managed Object", object);
		}
	}

	template <>
	void ReflectManagedObject<LiteRagdollComponent>(ManagedObject* object)
	{
		if (object)
		{
			ClassDescriptor* descriptor = object->GetClassDescriptor();
			LiteRagdollComponent* comp = (LiteRagdollComponent*)object;

			if (GuiHelpers::PropTreeBegin(descriptor->m_ClassName, (void*)(int)comp, "%08X", comp))
			{
				// Enabled checkbox - custom handling
				ImGui::PushID(((BYTE*)&comp->m_ObjectFlags) + 3);
				ImGui::AlignTextToFramePadding();
				ImGui::TreeNodeEx("Enabled", ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen);
				ImGui::NextColumn();
				ImGui::AlignTextToFramePadding();
				bool enabled = comp->GetEnabled();
				if (ImGui::Checkbox("##Enabled", &enabled))
				{
					comp->SetEnabled(!comp->GetEnabled());
				}
				ImGui::NextColumn();
				ImGui::PopID();

				GuiHelpers::PropText("Flags", &comp->m_ObjectFlags, "%08X", comp->m_ObjectFlags);
				ReflectReference<LiteRagdoll>(&comp->m_Ragdoll, "Ragdoll");

				if (GuiHelpers::PropTreeBegin("Ragdoll Instance", &comp->m_RagdollInstance, "%08X", &comp->m_RagdollInstance))
				{
					ReflectObject<LiteRagdollInstance>(comp->m_RagdollInstance);
					GuiHelpers::PropTreePop();
				}

				GuiHelpers::PropTreePop();
			}
		}
		else
		{
			GuiHelpers::PropNull("Managed Object", object);
		}
	}

	template <>
	void ReflectManagedObject<SkeletonComponent>(ManagedObject* object)
	{
		if (object)
		{
			ClassDescriptor* descriptor = object->GetClassDescriptor();
			SkeletonComponent* comp = (SkeletonComponent*)object;

			if (GuiHelpers::PropTreeBegin(descriptor->m_ClassName, (void*)(int)comp, "%08X", comp))
			{
				// Enabled checkbox - custom handling
				ImGui::PushID(((BYTE*)&comp->m_ObjectFlags) + 3);
				ImGui::AlignTextToFramePadding();
				ImGui::TreeNodeEx("Enabled", ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen);
				ImGui::NextColumn();
				ImGui::AlignTextToFramePadding();
				bool enabled = comp->GetEnabled();
				if (ImGui::Checkbox("##Enabled", &enabled))
				{
					comp->SetEnabled(!comp->GetEnabled());
				}
				ImGui::NextColumn();
				ImGui::PopID();

				GuiHelpers::PropText("Flags", &comp->m_ObjectFlags, "%08X", comp->m_ObjectFlags);

				// Wind Force Value - custom vector display
				ImGui::PushID(&comp->m_WindForceValue);
				ImGui::AlignTextToFramePadding();
				ImGui::TreeNodeEx("Wind Force Value", ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen, "Wind Force Value");
				ImGui::NextColumn();
				ImGui::AlignTextToFramePadding();
				GuiHelpers::ReflectVector4(&comp->m_WindForceValue, ImGui::GetColumnWidth());
				ImGui::NextColumn();
				ImGui::PopID();

				ReflectReference<ManagedObject>(&comp->m_MainSkeleton, "Main Skeleton");
				ReflectSmallReferencePtrArray<ManagedObject>(&comp->m_AddonSkeletons, "Addon Skeletons", "Skeleton");
				ReflectReference<ManagedObject>(&comp->m_ExpressionPack, "Expression Pack");

				GuiHelpers::PropText("Current Active Expression ID", &comp->m_CurrentActiveExpressionID, "%ld", comp->m_CurrentActiveExpressionID);

				// Slider float - custom, not a standard helper pattern
				ImGui::PushID(&comp->m_CurrentExpressionIntensity);
				ImGui::AlignTextToFramePadding();
				ImGui::TreeNodeEx("Current Active Expression Intensity", ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen, "Current Active Expression Intensity");
				ImGui::NextColumn();
				ImGui::AlignTextToFramePadding();
				char buffer[128];
				sprintf_s(buffer, "##SkeletonComponent_m_CurrentExpressionIntensity_%08X", (unsigned int)comp);
				ImGui::SliderFloat(buffer, &comp->m_CurrentExpressionIntensity, 0.0f, 1.0f);
				ImGui::NextColumn();
				ImGui::PopID();

				GuiHelpers::PropText("Skeleton Description Key", &comp->m_SkeletonDescKey, "%ld", comp->m_SkeletonDescKey);
				GuiHelpers::PropText("Bone LOD Key", &comp->m_BoneLODKey, "%ld", comp->m_BoneLODKey);

				ReflectReference<ManagedObject>(&comp->m_LookAtDataGeneralDefault, "Look At Data General Default");

				GuiHelpers::PropText("Look At Data", &comp->m_LookAtData, "%08X", comp->m_LookAtData);
				GuiHelpers::PropText("IK Ground", &comp->m_IKGround, "%08X", comp->m_IKGround);
				GuiHelpers::PropText("Biped Foot IK", &comp->m_BipedFootIK2, "%08X", comp->m_BipedFootIK2);
				GuiHelpers::PropText("Motion Smoother", &comp->m_MotionSmoother, "%08X", comp->m_MotionSmoother);

				ReflectHandle<SkeletonComponent>(&comp->m_SkeletonComponentHandleCache, "Skeleton Component Handle Cache");
				ReflectSmallPtrArray<BallJointChain>(&comp->m_BallJointChains, "BallJoint Chains", "BallJointChain");
				ReflectSmallArray<SkeletonPoseBlender>(&comp->m_PoseBlenders, "Pose Blenders", "SkeletonPoseBlender");
				ReflectSmallArray<BoneHandle>(&comp->m_BoneInstances, "Bone Instances", "BoneHandle");
				ReflectSmallArray<BoneHandle>(&comp->m_WrinkleBoneInstances, "Wrinkle Bone Instances", "BoneHandle");

				if (GuiHelpers::PropTreeBegin("Wind Force", &comp->m_WindForce, "%08X", &comp->m_WindForce))
				{
					ReflectObject<WindForce>(&comp->m_WindForce);
					GuiHelpers::PropTreePop();
				}

				ReflectSkeletonComponentFlags(comp);

				if (GuiHelpers::PropTreeBegin("Member Data", &comp->m_MemberData, "%08X", &comp->m_MemberData))
				{
					ReflectObject<SkeletonComponent::MemberData>(&comp->m_MemberData);
					GuiHelpers::PropTreePop();
				}

				GuiHelpers::PropDragFloat("Displacement Scale From AI", &comp->m_DisplacementScaleFromAI);
				GuiHelpers::PropCheckbox("Animating", &comp->m_Animating);

				if (GuiHelpers::PropTreeBegin("Reference Entity", &comp->m_RefEntity, "%08X", &comp->m_RefEntity))
				{
					ReflectObject<Entity>(comp->m_RefEntity);
					GuiHelpers::PropTreePop();
				}

				if (GuiHelpers::PropTreeBegin("Skeleton Descriptor", &comp->m_SkeletonDescriptor, "%08X", &comp->m_SkeletonDescriptor))
				{
					ReflectObject<void>(comp->m_SkeletonDescriptor);
					GuiHelpers::PropTreePop();
				}

				GuiHelpers::PropDragFloat("Entity Scale", &comp->m_EntityScale);

				GuiHelpers::PropTreePop();
			}
		}
		else
		{
			GuiHelpers::PropNull("Managed Object", object);
		}
	}

	template <>
	void ReflectManagedObject<Visual>(ManagedObject* object)
	{
		if (object)
		{
			ClassDescriptor* descriptor = object->GetClassDescriptor();
			Visual* comp = (Visual*)object;

			if (GuiHelpers::PropTreeBegin(descriptor->m_ClassName, (void*)(int)comp, "%08X", comp))
			{
				// Enabled checkbox - custom handling
				ImGui::PushID(((BYTE*)&comp->m_ObjectFlags) + 3);
				ImGui::AlignTextToFramePadding();
				ImGui::TreeNodeEx("Enabled", ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen);
				ImGui::NextColumn();
				ImGui::AlignTextToFramePadding();
				bool enabled = comp->GetEnabled();
				if (ImGui::Checkbox("##Enabled", &enabled))
				{
					comp->SetEnabled(!comp->GetEnabled());
				}
				ImGui::NextColumn();
				ImGui::PopID();

				GuiHelpers::PropText("Flags", &comp->m_ObjectFlags, "%08X", comp->m_ObjectFlags);

				if (comp->m_Object.m_HandleContainer)
				{
					if (comp->m_Object.m_HandleContainer->m_Object)
					{
						if (comp->m_Object.m_HandleContainer->m_Object->GetClassDescriptor() == Mesh::GetStaticClassDescriptor())
						{
							ReflectReference<Mesh>(&comp->m_Object, "Object");
						}
						else if (comp->m_Object.m_HandleContainer->m_Object->GetClassDescriptor() == LODSelector::GetStaticClassDescriptor())
						{
							ReflectReference<LODSelector>(&comp->m_Object, "Object");
						}
						else
						{
							ReflectReference<ManagedObject>(&comp->m_Object, "Object");
						}
					}
				}

				if (comp->m_InstanceData)
				{
					ClassDescriptor* instanceDataDescriptor = comp->m_InstanceData->GetClassDescriptor();
					if (instanceDataDescriptor == MeshInstanceData::GetStaticClassDescriptor())
					{
						ReflectObject<MeshInstanceData>((MeshInstanceData*)comp->m_InstanceData);
					}
					else if (instanceDataDescriptor == LODSelectorInstance::GetStaticClassDescriptor())
					{
						ReflectObject<LODSelectorInstance>((LODSelectorInstance*)comp->m_InstanceData);
					}
					else
					{
						ReflectObject<GraphicObjectInstanceData>(comp->m_InstanceData);
					}
				}

				// Mirror Axis - custom slider with enum names
				char buffer[128];
				ImGui::PushID(&comp->m_MirrorAxis);
				ImGui::AlignTextToFramePadding();
				ImGui::TreeNodeEx("Mirror Axis", ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen);
				ImGui::NextColumn();
				ImGui::AlignTextToFramePadding();
				const char* elems_names[Mirror_AxisCount] = { "None", "X", "Y", "Z" };
				const char* elem_name = "Unknown";
				if (comp->m_MirrorAxis >= 0 && comp->m_MirrorAxis < Mirror_AxisCount)
				{
					elem_name = elems_names[comp->m_MirrorAxis];
				}
				sprintf_s(buffer, "##Visual_m_MirrorAxis_Slider_%08X", (unsigned int)comp);
				ImGui::SliderInt(buffer, (int*)&comp->m_MirrorAxis, 0, Mirror_AxisCount - 1, elem_name, ImGuiSliderFlags_NoInput);
				ImGui::NextColumn();
				ImGui::PopID();

				// SliderFloat - custom
				ImGui::PushID(&comp->m_FloorOffsetFromPivot);
				ImGui::AlignTextToFramePadding();
				ImGui::TreeNodeEx("Floor Ofset From Pivot", ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen);
				ImGui::NextColumn();
				ImGui::AlignTextToFramePadding();
				sprintf_s(buffer, "##Visual_m_FloorOffsetFromPivot_%08X", (unsigned int)comp);
				ImGui::SliderFloat(buffer, &comp->m_FloorOffsetFromPivot, 0.0f, 1.0f);
				ImGui::NextColumn();
				ImGui::PopID();

				ImGui::PushID(&comp->m_FloorOffsetBias);
				ImGui::AlignTextToFramePadding();
				ImGui::TreeNodeEx("Floor Ofset Bias", ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen);
				ImGui::NextColumn();
				ImGui::AlignTextToFramePadding();
				sprintf_s(buffer, "##Visual_m_FloorOffsetBias_%08X", (unsigned int)comp);
				ImGui::SliderFloat(buffer, &comp->m_FloorOffsetBias, 0.0f, 1.0f);
				ImGui::NextColumn();
				ImGui::PopID();

				ReflectVisualFlags(comp);

				GuiHelpers::PropTreePop();
			}
		}
		else
		{
			GuiHelpers::PropNull("Managed Object", object);
		}
	}

	template <>
	void ReflectManagedObject<TextureSet>(ManagedObject* object)
	{
		if (object)
		{
			ClassDescriptor* descriptor = object->GetClassDescriptor();
			TextureSet* comp = (TextureSet*)object;

			if (GuiHelpers::PropTreeBegin(descriptor->m_ClassName, (void*)(int)comp, "%08X", comp))
			{
				ReflectReference<ManagedObject>(&comp->m_Diffuse, "Diffuse");
				ReflectReference<ManagedObject>(&comp->m_Normal, "Normal");
				ReflectReference<ManagedObject>(&comp->m_Specular, "Specular");
				ReflectReference<ManagedObject>(&comp->m_SpecularPower, "SpecularPower");
				ReflectReference<ManagedObject>(&comp->m_OffsetBump, "OffsetBump");
				ReflectReference<ManagedObject>(&comp->m_Emissive, "Emissive");
				ReflectReference<ManagedObject>(&comp->m_Transmission, "Transmission");
				ReflectReference<ManagedObject>(&comp->m_Occlusion, "Occlusion");
				ReflectReference<ManagedObject>(&comp->m_Mask1, "Mask1");
				ReflectReference<ManagedObject>(&comp->m_Mask2, "Mask2");
				ReflectReference<ManagedObject>(&comp->m_Generic, "Generic");
				ReflectHandle<ManagedObject>(&comp->m_Source, "Source");
				GuiHelpers::PropCheckbox("Dirty", &comp->m_DirtyFlag);

				GuiHelpers::PropTreePop();
			}
		}
		else
		{
			GuiHelpers::PropNull("Managed Object", object);
		}
	}

	template <>
	void ReflectManagedObject<TextureSelector>(ManagedObject* object)
	{
		if (object)
		{
			int step = 1;
			int stepFast = 10;

			ClassDescriptor* descriptor = object->GetClassDescriptor();
			TextureSelector* comp = (TextureSelector*)object;

			if (GuiHelpers::PropTreeBegin(descriptor->m_ClassName, (void*)(int)comp, "%08X", comp))
			{
				GuiHelpers::PropText("Unk 00", &comp->m_Unk00, "%08X", comp->m_Unk00);

				{
					BYTE val = comp->m_TextureSpecificationMethod;
					if (GuiHelpers::PropSliderByte("Texture Specification Method", &val, 0, 5))
					{
						comp->m_TextureSpecificationMethod = val;
					}
				}

				{
					BYTE val = comp->m_MapType;
					if (GuiHelpers::PropSliderByte("Map Type", &val, 0, 10))
					{
						comp->m_MapType = val;
					}
				}

				GuiHelpers::PropInputScalar("Frame Number", ImGuiDataType_U16, &comp->m_FrameNumber, &step);

				ReflectReference<TextureSet>(&comp->m_TextureSet, "Texture Set");
				ReflectReference<ManagedObject>(&comp->m_Texture, "Texture");
				GuiHelpers::PropText("Fire Item Unique ID", &comp->m_FireItemUniqueID, "%ls", comp->m_FireItemUniqueID.c_str());

				ReflectManagedObject<Material>((ManagedObject*)comp->m_OwnerMaterial);

				// Delete Texture button
				char buffer[128];
				ImGui::AlignTextToFramePadding();
				sprintf_s(buffer, "Delete Texture Map##TextureSelector_m_Button_DeleteTexture_TextureMap_%08X", (unsigned int)comp);
				ImGui::TreeNodeEx(buffer, ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen);
				ImGui::NextColumn();
				ImGui::AlignTextToFramePadding();
				sprintf_s(buffer, "Delete##TextureSelector_m_Button_DeleteTexture_%08X", (unsigned int)comp);
				if (ImGui::Button(buffer))
				{
					comp->DeleteTexture();
					comp->m_OwnerMaterial->UpdateAllProperties();
				}
				ImGui::NextColumn();

				// Load New Texture button
				ImGui::AlignTextToFramePadding();
				sprintf_s(buffer, "Load New Texture Map##TextureSelector_m_Button_LoadNewTexture_TextureMap_%08X", (unsigned int)comp);
				ImGui::TreeNodeEx(buffer, ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen);
				ImGui::NextColumn();
				ImGui::AlignTextToFramePadding();
				sprintf_s(buffer, "Load##TextureSelector_m_Button_LoadNewTexture_%08X", (unsigned int)comp);
				if (ImGui::Button(buffer))
				{
					comp->LoadTextureMap();
					comp->m_OwnerMaterial->UpdateAllProperties();
				}
				ImGui::NextColumn();

				GuiHelpers::PropTreePop();
			}
		}
		else
		{
			GuiHelpers::PropNull("Managed Object", object);
		}
	}

	template <>
	void ReflectObject<LODDescriptor>(LODDescriptor* object)
	{
		if (object)
		{
			LODDescriptor* lod = (LODDescriptor*)object;

			if (GuiHelpers::PropTreeBegin("LOD Descriptor", (void*)(int)lod, "LODDescriptor"))
			{
				Reference* ref = &lod->m_Object_CurrentGen;
				if (ref->IsValid() && ref->m_HandleContainer->m_Object)
				{
					if (ref->m_HandleContainer->m_Object->GetClassDescriptor() == Mesh::GetStaticClassDescriptor())
					{
						ReflectReference<Mesh>(&lod->m_Object_CurrentGen, "Object");
					}
					else if (ref->m_HandleContainer->m_Object->GetClassDescriptor() == LODSelector::GetStaticClassDescriptor())
					{
						ReflectReference<LODSelector>(&lod->m_Object_CurrentGen, "Object");
					}
					else
					{
						ReflectReference<GraphicObject>(&lod->m_Object_CurrentGen, "Object");
					}
				}
				else
				{
					ReflectReference<GraphicObject>(&lod->m_Object_CurrentGen, "Object");
				}

				GuiHelpers::PropDragFloat("Switch Distance", &lod->m_SwitchDistance_CurrentGen);
				GuiHelpers::PropDragFloat("Transition Zone Size", &lod->m_TransitionZoneSize);
				ReflectLODDescriptorFlags(lod);

				GuiHelpers::PropTreePop();
			}
		}
		else
		{
			GuiHelpers::PropNull("Object", object);
		}
	}

	template <>
	void ReflectObject<LODLut>(LODLut* object)
	{
		if (object)
		{
			int step = 1;
			int stepFast = 10;
			char buffer[128];

			LODLut* lod = (LODLut*)object;

			if (GuiHelpers::PropTreeBegin("LOD Lut", (void*)(int)lod, "LODLut"))
			{
				GuiHelpers::PropInputScalar("Character LOD Min LOD Index", ImGuiDataType_U32, &lod->m_CharacterLODMinLODIndex, &step);
				GuiHelpers::PropInputScalar("Blend Object Index", ImGuiDataType_U32, &lod->m_BlendObjectIndex, &step);

				// Blend Factor Scale Bias array
				ImGui::PushID(&lod->m_BlendFactorScaleBias);
				ImGui::AlignTextToFramePadding();
				sprintf_s(buffer, "Blend Factor Scale Bias##LODLut_m_BlendFactorScaleBias_%08X", (unsigned int)lod);
				bool m_BlendFactorScaleBias_node_open = ImGui::TreeNode(buffer);
				ImGui::NextColumn();
				ImGui::AlignTextToFramePadding();
				ImGui::Text("Vector2[5]");
				ImGui::NextColumn();
				if (m_BlendFactorScaleBias_node_open)
				{
					for (int i = 0; i < 5; i++)
					{
						GuiHelpers::ReflectVector2(&lod->m_BlendFactorScaleBias[i], ImGui::GetColumnWidth());
					}
					ImGui::TreePop();
				}
				ImGui::PopID();

				// Continuous To Real array
				ImGui::PushID(&lod->m_ContinuousToReal);
				ImGui::AlignTextToFramePadding();
				sprintf_s(buffer, "Continuous To Real##LODLut_m_ContinuousToReal_%08X", (unsigned int)lod);
				bool m_ContinuousToReal_node_open = ImGui::TreeNode(buffer);
				ImGui::NextColumn();
				ImGui::AlignTextToFramePadding();
				ImGui::Text("BYTE[5]");
				ImGui::NextColumn();
				if (m_ContinuousToReal_node_open)
				{
					for (int i = 0; i < 5; i++)
					{
						GuiHelpers::PropInputScalar("BYTE", ImGuiDataType_U8, &lod->m_ContinuousToReal[i], &step);
					}
					ImGui::TreePop();
				}
				ImGui::PopID();

				// Real To Continuous array
				ImGui::PushID(&lod->m_RealToContinuous);
				ImGui::AlignTextToFramePadding();
				sprintf_s(buffer, "Real To Continuous##LODLut_m_RealToContinuous_%08X", (unsigned int)lod);
				bool m_RealToContinuous_node_open = ImGui::TreeNode(buffer);
				ImGui::NextColumn();
				ImGui::AlignTextToFramePadding();
				ImGui::Text("BYTE[5]");
				ImGui::NextColumn();
				if (m_RealToContinuous_node_open)
				{
					for (int i = 0; i < 5; i++)
					{
						GuiHelpers::PropInputScalar("BYTE", ImGuiDataType_U8, &lod->m_RealToContinuous[i], &step);
					}
					ImGui::TreePop();
				}
				ImGui::PopID();

				GuiHelpers::PropInputScalar("Number Valid Levels", ImGuiDataType_U8, &lod->m_NbValidLevels, &step);

				GuiHelpers::PropTreePop();
			}
		}
		else
		{
			GuiHelpers::PropNull("Object", object);
		}
	}

	template <>
	void ReflectObject<GraphicObjectInstanceData>(GraphicObjectInstanceData* object)
	{
		if (object)
		{
			ClassDescriptor* descriptor = object->GetClassDescriptor();

			if (GuiHelpers::PropTreeBegin(descriptor->m_ClassName, (void*)(int)object, "%08X", object))
			{
				ReflectManagedObject<Visual>(object->m_Owner);
				GuiHelpers::PropText("HW Graphic Object Instance", &object->m_HWGraphicObjectInstance, "%08X", object->m_HWGraphicObjectInstance);
				ReflectGraphicObjectInstanceDataFlags(object);
				GuiHelpers::PropTreePop();
			}
		}
		else
		{
			GuiHelpers::PropNull("Object", object);
		}
	}

	template <>
	void ReflectObject<LODSelectorInstance>(LODSelectorInstance* object)
	{
		if (object)
		{
			ClassDescriptor* descriptor = object->GetClassDescriptor();
			LODSelectorInstance* instance = (LODSelectorInstance*)object;

			if (GuiHelpers::PropTreeBegin(descriptor->m_ClassName, (void*)(int)instance, "%08X", instance))
			{
				ReflectManagedObject<Visual>(instance->m_Owner);
				GuiHelpers::PropText("HW Graphic Object Instance", &instance->m_HWGraphicObjectInstance, "%08X", instance->m_HWGraphicObjectInstance);
				ReflectGraphicObjectInstanceDataFlags((GraphicObjectInstanceData*)instance);
				ReflectManagedObject<LODSelector>(instance->m_LODSelector);

				// LOD Instance Data array
				char buffer[128];
				ImGui::PushID(&instance->m_LODInstanceData);
				ImGui::AlignTextToFramePadding();
				sprintf_s(buffer, "LOD Instance Data##LODSelectorInstance_m_LODInstanceData_%08X", (unsigned int)instance);
				bool m_LODInstanceData_node_open = ImGui::TreeNode(buffer);
				ImGui::NextColumn();
				ImGui::AlignTextToFramePadding();
				ImGui::Text("GraphicObjectInstanceData[5]");
				ImGui::NextColumn();
				if (m_LODInstanceData_node_open)
				{
					for (int i = 0; i < 5; i++)
					{
						if (instance->m_LODInstanceData[i])
						{
							ClassDescriptor* instanceDescriptor = instance->m_LODInstanceData[i]->GetClassDescriptor();
							if (instanceDescriptor == MeshInstanceData::GetStaticClassDescriptor())
							{
								ReflectObject<MeshInstanceData>((MeshInstanceData*)instance->m_LODInstanceData[i]);
							}
							else if (instanceDescriptor == LODSelectorInstance::GetStaticClassDescriptor())
							{
								ReflectObject<LODSelectorInstance>((LODSelectorInstance*)instance->m_LODInstanceData[i]);
							}
							else
							{
								ReflectObject<GraphicObjectInstanceData>(instance->m_LODInstanceData[i]);
							}
						}
						else
						{
							ReflectObject<GraphicObjectInstanceData>(instance->m_LODInstanceData[i]);
						}
					}
					ImGui::TreePop();
				}
				ImGui::PopID();

				ReflectLODSelectorInstanceFlags(instance);
				GuiHelpers::PropDragFloat("Level Interpolation Factor", &instance->m_LevelInterpolationFactor);
				GuiHelpers::PropCheckbox("Interpolating Level", &instance->m_InterpolatingLevel);

				GuiHelpers::PropTreePop();
			}
		}
		else
		{
			GuiHelpers::PropNull("Object", object);
		}
	}

	template <>
	void ReflectObject<MeshInstanceData>(MeshInstanceData* object)
	{
		if (object)
		{
			ClassDescriptor* descriptor = object->GetClassDescriptor();
			MeshInstanceData* instance = (MeshInstanceData*)object;

			if (GuiHelpers::PropTreeBegin(descriptor->m_ClassName, (void*)(int)instance, "%08X", instance))
			{
				ReflectManagedObject<Visual>(instance->m_Owner);
				GuiHelpers::PropText("HW Graphic Object Instance", &instance->m_HWGraphicObjectInstance, "%08X", instance->m_HWGraphicObjectInstance);
				ReflectGraphicObjectInstanceDataFlags((GraphicObjectInstanceData*)instance);
				ReflectManagedObject<Mesh>(instance->m_Mesh);
				ReflectMeshInstanceDataFlags(instance);
				ReflectSmallArray<MeshInstanceMaterialInfo>(&instance->m_MaterialInfos, "Material Infos", "MeshInstanceMaterialInfo");
				ReflectObject<MeshInstanceExtraInfo>(instance->m_ExtraInfo);
				GuiHelpers::PropTreePop();
			}
		}
		else
		{
			GuiHelpers::PropNull("Object", object);
		}
	}

	template <>
	void ReflectObject<MeshInstanceMaterialInfo>(MeshInstanceMaterialInfo* object)
	{
		if (object)
		{
			if (GuiHelpers::PropTreeBegin("Mesh Instance Material Info", object, "%08X", object))
			{
				ClassDescriptor* instanceDataDescriptor = object->m_GraphicObjectInstance->GetClassDescriptor();
				if (instanceDataDescriptor == MeshInstanceData::GetStaticClassDescriptor())
				{
					ReflectObject<MeshInstanceData>((MeshInstanceData*)object->m_GraphicObjectInstance);
				}
				else
				{
					ReflectObject<GraphicObjectInstanceData>(object->m_GraphicObjectInstance);
				}

				ReflectHandle<Material>(&object->m_MeshMaterial, "Mesh Material");
				ReflectReference<Material>(&object->m_InstanceMaterial, "Instance Material");
				ReflectSmallReferenceArray<Material>(&object->m_OverlayMaterials, "Overlay Materials", "Material");
				GuiHelpers::PropTreePop();
			}
		}
		else
		{
			GuiHelpers::PropNull("Object", object);
		}
	}

	template <>
	void ReflectObject<MeshInstanceExtraInfo>(MeshInstanceExtraInfo* object)
	{
		if (object)
		{
			if (GuiHelpers::PropTreeBegin("Mesh Instance Extra Info", object, "%08X", object))
			{
				ReflectManagedObject<SkeletonComponent>(object->m_SkeletonComponent);
				ReflectSmallArray<unsigned int>(&object->m_MeshBoneToSkeletonTable, "Mesh Bone To Skeleton Table", "unsigned int");
				ReflectHandle<Component>(&object->m_MaterialOverrider, "Material Overrider");
				ReflectManagedObject<Material>(object->m_GlobalMaterialOverride);
				GuiHelpers::PropTreePop();
			}
		}
		else
		{
			GuiHelpers::PropNull("Object", object);
		}
	}

	template <>
	void ReflectObject<BoneHandle>(BoneHandle* object)
	{
		if (object)
		{
			if (GuiHelpers::PropTreeBegin("BoneHandle", object, "%08X", object))
			{
				ReflectHandle<SkeletonComponent>(&object->m_SkeletonComponent, "Skeleton Component");
				GuiHelpers::PropText("Bone Index", &object->m_BoneIndex, "%ld", object->m_BoneIndex);
				GuiHelpers::PropTreePop();
			}
		}
		else
		{
			GuiHelpers::PropNull("Object", object);
		}
	}

	template <>
	void ReflectObject<MeshBone>(MeshBone* object)
	{
		if (object)
		{
			if (GuiHelpers::PropTreeBegin("Mesh Bone", object, "%08X", object))
			{
				GuiHelpers::PropText("Bone ID", &object->m_BoneID, "%08X", object->m_BoneID);
				ReflectObject<PackedOrthonormalMatrix>(&object->m_PackedInitialMatrixInverse);
				GuiHelpers::PropTreePop();
			}
		}
		else
		{
			GuiHelpers::PropNull("Object", object);
		}
	}

	template <>
	void ReflectObject<Mask>(Mask* object)
	{
		if (object)
		{
			if (GuiHelpers::PropTreeBegin("Mask", object, "%08X", object))
			{
				GuiHelpers::PropText("Value", &object->m_Value, "%01X", object->m_Value);
				GuiHelpers::PropTreePop();
			}
		}
		else
		{
			GuiHelpers::PropNull("Object", object);
		}
	}

	template <>
	void ReflectObject<Mask16>(Mask16* object)
	{
		if (object)
		{
			if (GuiHelpers::PropTreeBegin("Mask 16", object, "%08X", object))
			{
				unsigned int* intFlags = (unsigned int*)object;
				GuiHelpers::PropFlag("Mask 01", intFlags, 1 << 0);
				GuiHelpers::PropFlag("Mask 02", intFlags, 1 << 1);
				GuiHelpers::PropFlag("Mask 03", intFlags, 1 << 2);
				GuiHelpers::PropFlag("Mask 04", intFlags, 1 << 3);
				GuiHelpers::PropFlag("Mask 05", intFlags, 1 << 4);
				GuiHelpers::PropFlag("Mask 06", intFlags, 1 << 5);
				GuiHelpers::PropFlag("Mask 07", intFlags, 1 << 6);
				GuiHelpers::PropFlag("Mask 08", intFlags, 1 << 7);
				GuiHelpers::PropFlag("Mask 09", intFlags, 1 << 8);
				GuiHelpers::PropFlag("Mask 10", intFlags, 1 << 9);
				GuiHelpers::PropFlag("Mask 11", intFlags, 1 << 10);
				GuiHelpers::PropFlag("Mask 12", intFlags, 1 << 11);
				GuiHelpers::PropFlag("Mask 13", intFlags, 1 << 12);
				GuiHelpers::PropFlag("Mask 14", intFlags, 1 << 13);
				GuiHelpers::PropFlag("Mask 15", intFlags, 1 << 14);
				GuiHelpers::PropFlag("Mask 16", intFlags, 1 << 15);
				GuiHelpers::PropTreePop();
			}
		}
		else
		{
			GuiHelpers::PropNull("Object", object);
		}
	}

	template <>
	void ReflectObject<PackedOrthonormalMatrix>(PackedOrthonormalMatrix* object)
	{
		if (object)
		{
			if (GuiHelpers::PropTreeBegin("Packed Orthonormal Matrix", object, "%08X", object))
			{
				GuiHelpers::PropText("J0", &object->m_J0, "%04X", object->m_J0);
				GuiHelpers::PropText("J1", &object->m_J1, "%04X", object->m_J1);
				GuiHelpers::PropText("J2", &object->m_J2, "%04X", object->m_J2);
				GuiHelpers::PropText("K0", &object->m_K0, "%04X", object->m_K0);
				GuiHelpers::PropText("K1", &object->m_K1, "%04X", object->m_K1);
				GuiHelpers::PropText("K2", &object->m_K2, "%04X", object->m_K2);
				GuiHelpers::PropText("Translation - A", &object->m_TransA, "%08X", object->m_TransA);
				GuiHelpers::PropText("Translation - B", &object->m_TransB, "%08X", object->m_TransB);
				GuiHelpers::PropTreePop();
			}
		}
		else
		{
			GuiHelpers::PropNull("Object", object);
		}
	}

	template <>
	void ReflectObject<LiteRagdollCapsule>(LiteRagdollCapsule* object)
	{
		if (object)
		{
			if (GuiHelpers::PropTreeBegin("LiteRagdollCapsule", object, "%08X", object))
			{
				// Local Matrix - custom vector display
				ImGui::PushID(&object->m_LocalMatrix);
				ImGui::AlignTextToFramePadding();
				ImGui::TreeNodeEx("Local Matrix", ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen, "Local Matrix");
				ImGui::NextColumn();
				ImGui::AlignTextToFramePadding();
				GuiHelpers::ReflectTransform(&object->m_LocalMatrix, ImGui::GetColumnWidth());
				ImGui::NextColumn();
				ImGui::PopID();

				GuiHelpers::PropText("Bone ID", &object->m_BoneID, "%08X", object->m_BoneID);
				GuiHelpers::PropDragFloat("Height", &object->m_Height);
				GuiHelpers::PropDragFloat("Radius", &object->m_Radius);
				GuiHelpers::PropText("Group Flags", &object->m_GroupFlags, "%04X", object->m_GroupFlags);

				GuiHelpers::PropTreePop();
			}
		}
		else
		{
			GuiHelpers::PropNull("Object", object);
		}
	}

	template <>
	void ReflectObject<LiteRagdollCapsuleInstance>(LiteRagdollCapsuleInstance* object)
	{
		if (object)
		{
			if (GuiHelpers::PropTreeBegin("LiteRagdollCapsuleInstance", object, "%08X", object))
			{
				RenderLiteRagdollCapsule(object);

				// Global End vectors - custom display
				ImGui::PushID(&object->m_GlobalEnd1);
				ImGui::AlignTextToFramePadding();
				ImGui::TreeNodeEx("Global End 1", ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen, "Global End 1");
				ImGui::NextColumn();
				ImGui::AlignTextToFramePadding();
				GuiHelpers::ReflectVector4(&object->m_GlobalEnd1, ImGui::GetColumnWidth());
				ImGui::NextColumn();
				ImGui::PopID();

				ImGui::PushID(&object->m_GlobalEnd2);
				ImGui::AlignTextToFramePadding();
				ImGui::TreeNodeEx("Global End 2", ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen, "Global End 2");
				ImGui::NextColumn();
				ImGui::AlignTextToFramePadding();
				GuiHelpers::ReflectVector4(&object->m_GlobalEnd2, ImGui::GetColumnWidth());
				ImGui::NextColumn();
				ImGui::PopID();

				if (GuiHelpers::PropTreeBegin("Capsule", &object->m_Capsule, "%08X", &object->m_Capsule))
				{
					ReflectObject<LiteRagdollCapsule>(object->m_Capsule);
					GuiHelpers::PropTreePop();
				}

				if (GuiHelpers::PropTreeBegin("Bone Instance", &object->m_BoneInstance, "%08X", &object->m_BoneInstance))
				{
					ReflectObject<BoneHandle>(&object->m_BoneInstance);
					GuiHelpers::PropTreePop();
				}

				GuiHelpers::PropTreePop();
			}
		}
		else
		{
			GuiHelpers::PropNull("Object", object);
		}
	}

	template <>
	void ReflectObject<LiteRagdollCapsulePreviousPosition>(LiteRagdollCapsulePreviousPosition* object)
	{
		if (object)
		{
			if (GuiHelpers::PropTreeBegin("LiteRagdollCapsulePreviousPosition", object, "%08X", object))
			{
				// Global End vectors - custom display
				ImGui::PushID(&object->m_GlobalEnd1);
				ImGui::AlignTextToFramePadding();
				ImGui::TreeNodeEx("Global End 1", ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen, "Global End 1");
				ImGui::NextColumn();
				ImGui::AlignTextToFramePadding();
				GuiHelpers::ReflectVector4(&object->m_GlobalEnd1, ImGui::GetColumnWidth());
				ImGui::NextColumn();
				ImGui::PopID();

				ImGui::PushID(&object->m_GlobalEnd2);
				ImGui::AlignTextToFramePadding();
				ImGui::TreeNodeEx("Global End 2", ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen, "Global End 2");
				ImGui::NextColumn();
				ImGui::AlignTextToFramePadding();
				GuiHelpers::ReflectVector4(&object->m_GlobalEnd2, ImGui::GetColumnWidth());
				ImGui::NextColumn();
				ImGui::PopID();

				GuiHelpers::PropTreePop();
			}
		}
		else
		{
			GuiHelpers::PropNull("Object", object);
		}
	}

	template <>
	void ReflectObject<LiteRagdollCapsuleInstance*>(LiteRagdollCapsuleInstance** object)
	{
		if (object)
		{
			return ReflectObject<LiteRagdollCapsuleInstance>(*object);
		}
		else
		{
			GuiHelpers::PropNull("Object", object);
		}
	}

	template <>
	void ReflectObject<LiteRagdollExternalCapsule>(LiteRagdollExternalCapsule* object)
	{
		if (object)
		{
			if (GuiHelpers::PropTreeBegin("LiteRagdollExternalCapsule", object, "%08X", object))
			{
				GuiHelpers::PropText("Group Flags", &object->m_GroupFlags, "%04X", object->m_GroupFlags);
				GuiHelpers::PropTreePop();
			}
		}
		else
		{
			GuiHelpers::PropNull("Object", object);
		}
	}

	template <>
	void ReflectObject<LiteRagdollInstance>(LiteRagdollInstance* object)
	{
		if (object)
		{
			if (GuiHelpers::PropTreeBegin("LiteRagdollInstance", object, "%08X", object))
			{
				GuiHelpers::PropText("Entity", &object->m_Entity, "%08X", object->m_Entity);

				if (GuiHelpers::PropTreeBegin("Skeleton Component", &object->m_SkeletonComponent, "%08X", &object->m_SkeletonComponent))
				{
					ReflectManagedObject<SkeletonComponent>(object->m_SkeletonComponent);
					GuiHelpers::PropTreePop();
				}

				if (GuiHelpers::PropTreeBegin("Ragdoll", &object->m_Ragdoll, "%08X", &object->m_Ragdoll))
				{
					ReflectManagedObject<LiteRagdoll>(object->m_Ragdoll);
					GuiHelpers::PropTreePop();
				}

				ReflectSmallPtrArray<LiteRagdollCapsuleInstance>(&object->m_ExternalCapsuleInstances, "External Capsule Instances", "LiteRagdollCapsuleInstance");
				ReflectSmallArray<LiteRagdollCapsuleInstance>(&object->m_CapsuleInstances, "Capsule Instances", "LiteRagdollCapsuleInstance");
				ReflectSmallArray<LiteRagdollCapsulePreviousPosition>(&object->m_CapsulePreviousPositions, "Capsule Previous Positions", "LiteRagdollCapsulePreviousPosition");
				GuiHelpers::PropText("In Lite Ragdoll Capsule Manager", &object->m_InLiteRagdollCapsuleManager, "%s", GuiHelpers::BoolToString(object->m_InLiteRagdollCapsuleManager));
				GuiHelpers::PropText("Updated External Capsules Frame Count", &object->m_UpdatedExternalCapsulesFrameCount, "%ld", object->m_UpdatedExternalCapsulesFrameCount);

				GuiHelpers::PropTreePop();
			}
		}
		else
		{
			GuiHelpers::PropNull("Object", object);
		}
	}

	template <>
	void ReflectObject<BallJointChain>(BallJointChain* object)
	{
		if (object)
		{
			ClassDescriptor* descriptor = object->GetClassDescriptor();

			if (GuiHelpers::PropTreeBegin(descriptor->m_ClassName, object, "%08X", object))
			{
				ReflectSmallPtrArray<BallJointBoneModifier>(&object->m_BallJointChain, "BallJoint Chain", "BallJointBoneModifier");

				if (GuiHelpers::PropTreeBegin("Lite Ragdoll Instance", &object->m_LiteRagdollInstance, "%08X", &object->m_LiteRagdollInstance))
				{
					ReflectObject<LiteRagdollInstance>(object->m_LiteRagdollInstance);
					GuiHelpers::PropTreePop();
				}

				if (GuiHelpers::PropTreeBegin("Member Data", &object->m_MemberData, "%08X", &object->m_MemberData))
				{
					ReflectObject<BallJointChain::MemberData>(&object->m_MemberData);
					GuiHelpers::PropTreePop();
				}

				GuiHelpers::PropDragFloat("Distance To Blend Init Pose Mass Factor", &object->m_DistanceToBlendInitPoseMassFactor);

				GuiHelpers::PropTreePop();
			}
		}
		else
		{
			GuiHelpers::PropNull("Object", object);
		}
	}

	template <>
	void ReflectObject<BallJointChain::MemberData>(BallJointChain::MemberData* object)
	{
		if (object)
		{
			if (GuiHelpers::PropTreeBegin("BallJointChain::MemberData", object, "%08X", object))
			{
				GuiHelpers::PropCheckbox("Updated", &object->m_Updated);
				GuiHelpers::PropCheckbox("FirstUpate", &object->m_FirstUpate);
				GuiHelpers::PropCheckbox("Last Teleported", &object->m_LastTeleported);

				// Last VDt - custom vector display
				ImGui::PushID(&object->m_LastVDt);
				ImGui::AlignTextToFramePadding();
				ImGui::TreeNodeEx("Last VDt", ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen, "Last VDt");
				ImGui::NextColumn();
				ImGui::AlignTextToFramePadding();
				GuiHelpers::ReflectVector4(&object->m_LastVDt, ImGui::GetColumnWidth());
				ImGui::NextColumn();
				ImGui::PopID();

				// Last Father Pos Quat - custom display
				ImGui::PushID(&object->m_LastFatherPosQuat);
				ImGui::AlignTextToFramePadding();
				ImGui::TreeNodeEx("Last Father Pos Quat", ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen, "Last Father Pos Quat");
				ImGui::NextColumn();
				ImGui::AlignTextToFramePadding();
				GuiHelpers::ReflectPosQuat(&object->m_LastFatherPosQuat, ImGui::GetColumnWidth());
				ImGui::NextColumn();
				ImGui::PopID();

				GuiHelpers::PropTreePop();
			}
		}
		else
		{
			GuiHelpers::PropNull("Object", object);
		}
	}

	template <>
	void ReflectObject<ComponentCache>(ComponentCache* object)
	{
		if (object)
		{
			if (GuiHelpers::PropTreeBegin("ComponentCache", object, "%08X", object))
			{
				{
					BYTE val = object->m_Index;
					if (GuiHelpers::PropSliderByte("Index", &val, 0, 255))
					{
						object->m_Index = val;
					}
				}
				{
					BYTE val = object->m_Version;
					if (GuiHelpers::PropSliderByte("Version", &val, 0, 255))
					{
						object->m_Version = val;
					}
				}
				GuiHelpers::PropTreePop();
			}
		}
		else
		{
			GuiHelpers::PropNull("Object", object);
		}
	}

	template <>
	void ReflectObject<SkeletonComponent::MemberData>(SkeletonComponent::MemberData* object)
	{
		if (object)
		{
			if (GuiHelpers::PropTreeBegin("SkeletonComponent::MemberData", object, "%08X", object))
			{
				GuiHelpers::PropDragFloat("Reference Rotation Delay", &object->m_ReferenceRotationDelay);
				GuiHelpers::PropDragFloat("Reference Rotation Delay Timer", &object->m_ReferenceRotationDelayTimer);

				// Reference Offset Start - custom vector display
				ImGui::PushID(&object->m_ReferenceOffsetStart);
				ImGui::AlignTextToFramePadding();
				ImGui::TreeNodeEx("Reference Offset Start", ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen, "Reference Offset Start");
				ImGui::NextColumn();
				ImGui::AlignTextToFramePadding();
				GuiHelpers::ReflectVector4(& object->m_ReferenceOffsetStart, ImGui::GetColumnWidth());
				ImGui::NextColumn();
				ImGui::PopID();

				ImGui::PushID(&object->m_ReferenceOffsetEnd);
				ImGui::AlignTextToFramePadding();
				ImGui::TreeNodeEx("Reference Offset End", ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen, "Reference Offset End");
				ImGui::NextColumn();
				ImGui::AlignTextToFramePadding();
				GuiHelpers::ReflectVector4(&object->m_ReferenceOffsetEnd, ImGui::GetColumnWidth());
				ImGui::NextColumn();
				ImGui::PopID();

				GuiHelpers::PropDragFloat("Reference Offset Time To Reach", &object->m_ReferenceOffsetTimeToReach);
				GuiHelpers::PropDragFloat("Reference Offset Time To Reach Timer", &object->m_ReferenceOffsetTimeToReachTimer);
				GuiHelpers::PropCheckbox("Reference Offset Active", &object->m_ReferenceOffsetActive);

				// Owner Global Pos-Quat At Update - custom display
				ImGui::PushID(&object->m_Owner_GlobalPosQuat_AtUpdate);
				ImGui::AlignTextToFramePadding();
				ImGui::TreeNodeEx("Owner Global Pos-Quat At Update", ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen, "Owner Global Pos-Quat At Update");
				ImGui::NextColumn();
				ImGui::AlignTextToFramePadding();
				GuiHelpers::ReflectPosQuat(&object->m_Owner_GlobalPosQuat_AtUpdate, ImGui::GetColumnWidth());
				ImGui::NextColumn();
				ImGui::PopID();

				GuiHelpers::PropDragFloat("Target Reference Additional Vertical Offset", &object->m_TargetReferenceAdditionalVerticalOffset);
				GuiHelpers::PropDragFloat("Reference Additional Vertical Offset", &object->m_ReferenceAdditionalVerticalOffset);
				GuiHelpers::PropDragFloat("Reference Additional Vertical Offset Change Speed", &object->m_ReferenceAdditionalVerticalOffsetChangeSpeed);

				GuiHelpers::PropTreePop();
			}
		}
		else
		{
			GuiHelpers::PropNull("Object", object);
		}
	}

	template <>
	void ReflectObject<WindForce>(WindForce* object)
	{
		if (object)
		{
			if (GuiHelpers::PropTreeBegin("WindForce", object, "%08X", object))
			{
				GuiHelpers::PropDragFloat("Scale", &object->m_Scale);
				GuiHelpers::PropCheckbox("Active", &object->m_Active);
				GuiHelpers::PropCheckbox("Entity Wind", &object->m_EntityWind);
				GuiHelpers::PropCheckbox("Entity Wind Exclusive", &object->m_EntityWindExclusive);
				ReflectHandle<ManagedObject>(&object->m_Owner, "Owner");

				if (GuiHelpers::PropTreeBegin("Wind Component Cache", &object->m_WindComponentCache, "%08X", &object->m_WindComponentCache))
				{
					ReflectObject<ComponentCache>(&object->m_WindComponentCache);
					GuiHelpers::PropTreePop();
				}

				GuiHelpers::PropTreePop();
			}
		}
		else
		{
			GuiHelpers::PropNull("Object", object);
		}
	}

	bool ReflectDynamicPropertiesValue(PropertyDescriptor* prop, void* data)
	{
		ClassDescriptor* classDescriptor = prop->GetClassDescriptor(data, true);

		switch (prop->m_PropertyAccessInfo.GetTypeID())
		{
			case bt_Bool:
				return GuiHelpers::ReflectDynamicPropertyData<bool>((bool*)data);

			case bt_Char:
			case bt_Signed_8:
				return GuiHelpers::ReflectDynamicPropertyData<char>((char*)data);

			case bt_Unsigned_8:
				return GuiHelpers::ReflectDynamicPropertyData<BYTE>((BYTE*)data);

			case bt_Signed_16:
				return GuiHelpers::ReflectDynamicPropertyData<short>((short*)data);

			case bt_Unsigned_16:
				return GuiHelpers::ReflectDynamicPropertyData<unsigned short>((unsigned short*)data);

			case bt_Signed_32:
			case bt_Enum:
				return GuiHelpers::ReflectDynamicPropertyData<int>((int*)data);

			case bt_Unsigned_32:
				return GuiHelpers::ReflectDynamicPropertyData<unsigned int>((unsigned int*)data);

			case bt_Signed_64:
				return GuiHelpers::ReflectDynamicPropertyData<long long>((long long*)data);

			case bt_Unsigned_64:
			case bt_ObjectID:
				return GuiHelpers::ReflectDynamicPropertyData<unsigned long long>((unsigned long long*)data);

			case bt_Float:
				return GuiHelpers::ReflectDynamicPropertyData<float>((float*)data);

			case bt_Vector2:
				return GuiHelpers::ReflectDynamicPropertyData<HookMath::Vector2>((HookMath::Vector2*)data);

			case bt_Vector3:
				return GuiHelpers::ReflectDynamicPropertyData<HookMath::Vector3>((HookMath::Vector3*)data);

			case bt_Vector4:
				return GuiHelpers::ReflectDynamicPropertyData<HookMath::Vector4>((HookMath::Vector4*)data);

			case bt_Quaternion:
				return GuiHelpers::ReflectDynamicPropertyData<HookMath::Quaternion>((HookMath::Quaternion*)data);

			case bt_Matrix33:
				return GuiHelpers::ReflectDynamicPropertyData<HookMath::Matrix3x3>((HookMath::Matrix3x3*)data);

			case bt_Matrix44:
				return GuiHelpers::ReflectDynamicPropertyData<HookMath::Transform>((HookMath::Transform*)data);

			case bt_Handle:
				ReflectHandle<Object>((Handle*)data, "Value");
				return false;

			case bt_Object:
				if (classDescriptor)
				{
					if (classDescriptor == TextureSelector::GetStaticClassDescriptor())
					{
						ReflectManagedObject<TextureSelector>((ManagedObject*)data);
					}
					else
					{
						return GuiHelpers::ReflectDynamicPropertyData<void>(data);
					}
				}
				else
				{
					return GuiHelpers::ReflectDynamicPropertyData<void>(data);
				}

				return false;

			case bt_Reference:
				ReflectReference<Object>((Reference*)data, "Value");
				return false;

			default:
				return GuiHelpers::ReflectDynamicPropertyData<void>(data);
		}
	}

	unsigned int ReflectDynamicProperties(DynamicProperties* props)
	{
		unsigned int changedProperty = 0;

		if (props)
		{
			char buffer[128];

			ImGui::PushID((int)props);
			ImGui::AlignTextToFramePadding();
			sprintf_s(buffer, "Dynamic Properties##DynamicProperties_%08X", (unsigned int)props);
			bool node_open = ImGui::TreeNode(buffer);

			ImGui::NextColumn();
			ImGui::AlignTextToFramePadding();
			ImGui::Text("%08X", props);
			ImGui::NextColumn();

			if (node_open)
			{
				for (int i = 0; i < props->m_Descriptors->m_Descriptors.GetSize(); i++)
				{
					DynamicPropertyDescriptor* descriptor = props->m_Descriptors->m_Descriptors.GetElement(i);
					PropertyDescriptor* propDescriptor = &descriptor->m_Descriptor;
					void* data = props->AccessData(descriptor);

					ImGui::AlignTextToFramePadding();
					sprintf_s(buffer, "Dynamic Property##DynamicProperties_Property_%08X", (unsigned int)data);
					bool dynprop_node_open = ImGui::TreeNode(buffer);

					ImGui::NextColumn();
					ImGui::AlignTextToFramePadding();
					ImGui::Text("%08X", data);
					ImGui::NextColumn();

					if (dynprop_node_open)
					{
						GuiHelpers::PropText("Flags", &propDescriptor->m_Flags, "%08X", propDescriptor->m_Flags);
						GuiHelpers::PropText("Property ID", &propDescriptor->m_PropertyID, "%08X", propDescriptor->m_PropertyID);

						if (ReflectDynamicPropertiesValue(propDescriptor, data))
						{
							changedProperty = propDescriptor->m_PropertyID;
						}

						ImGui::TreePop();
					}
				}

				ImGui::TreePop();
			}

			ImGui::PopID();
		}
		else
		{
			GuiHelpers::PropNull("Dynamic Properties", props);
		}

		return changedProperty;
	}

	void ReflectLODSelectorInstanceFlags(LODSelectorInstance* comp)
	{
		LODSelectorInstance::Flags* flags = &comp->m_Flags;

		if (GuiHelpers::PropTreeBegin("Flags", flags, "Bitfield %01X", flags))
		{
			unsigned int* intFlags = (unsigned int*)flags;

			{
				BYTE currentLODIndex = flags->m_CurrentLODIndex;
				if (GuiHelpers::PropSliderByte("Current LOD Index", &currentLODIndex, 0, 7))
				{
					currentLODIndex = currentLODIndex & 0x7;
					flags->m_CurrentLODIndex = currentLODIndex;
				}
			}

			GuiHelpers::PropFlag("Is Blending", intFlags, 1 << 3);
			GuiHelpers::PropFlag("Force No Blend", intFlags, 1 << 4);

			GuiHelpers::PropTreePop();
		}
	}

	void ReflectLODSelectorFlags(LODSelector* comp)
	{
		LODSelector::Flags* flags = &comp->m_Flags;

		if (GuiHelpers::PropTreeBegin("Flags", flags, "Bitfield %01X", flags))
		{
			unsigned int* intFlags = (unsigned int*)flags;
			GuiHelpers::PropFlag("Use Null Objects", intFlags, 1 << 0);
			GuiHelpers::PropFlag("Force No Blend", intFlags, 1 << 1);
			GuiHelpers::PropFlag("Force No Compute Blend Factor", intFlags, 1 << 2);
			GuiHelpers::PropFlag("Use Blend Factor With Default Transition", intFlags, 1 << 3);
			GuiHelpers::PropTreePop();
		}
	}

	void ReflectLODDescriptorFlags(LODDescriptor* comp)
	{
		LODDescriptor::Flags* flags = &comp->m_Flags;

		if (GuiHelpers::PropTreeBegin("Flags", flags, "Bitfield %01X", flags))
		{
			unsigned int* intFlags = (unsigned int*)flags;

			{
				BYTE fakeType = flags->m_FakeType;
				if (GuiHelpers::PropSliderByte("Fake Type", &fakeType, 0, 3))
				{
					fakeType = fakeType & 0x3;
					flags->m_FakeType = fakeType;
				}
			}

			GuiHelpers::PropFlag("Use Low Shader LOD", intFlags, 1 << 2);

			GuiHelpers::PropTreePop();
		}
	}

	void ReflectGraphicObjectInstanceDataFlags(GraphicObjectInstanceData* comp)
	{
		GraphicObjectInstanceData::Flags* flags = &comp->m_GraphicObjectFlags;

		if (GuiHelpers::PropTreeBegin("Flags", flags, "Bitfield %08X", flags))
		{
			unsigned int* intFlags = (unsigned int*)flags;

			GuiHelpers::PropFlag("Scheduled For Re-init", intFlags, 1 << 0);

			// Render Context Mask - read-only display
			ImGui::AlignTextToFramePadding();
			ImGui::Text("Render Context Mask");
			ImGui::NextColumn(); ImGui::AlignTextToFramePadding();
			ImGui::Text("%01X", (*intFlags >> 1) & 0xFF);
			ImGui::NextColumn();

			GuiHelpers::PropFlag("Use Low Shader LOD", intFlags, 1 << 9);

			// Scene Context - read-only display
			ImGui::AlignTextToFramePadding();
			ImGui::Text("Scene Context");
			ImGui::NextColumn(); ImGui::AlignTextToFramePadding();
			ImGui::Text("%01X", (*intFlags >> 10) & 0x1F);
			ImGui::NextColumn();

			GuiHelpers::PropFlag("Is Character", intFlags, 1 << 15);

			GuiHelpers::PropTreePop();
		}
	}

	void ReflectMeshInstanceDataFlags(MeshInstanceData* comp)
	{
		MeshInstanceData::Flags* flags = &comp->m_Flags;

		if (GuiHelpers::PropTreeBegin("Flags", flags, "Bitfield %08X", flags))
		{
			unsigned int* intFlags = (unsigned int*)flags;

			GuiHelpers::PropFlag("Vertices In Global", intFlags, 1 << 0);
			GuiHelpers::PropFlag("Activated", intFlags, 1 << 1);
			GuiHelpers::PropFlag("Is Fake", intFlags, 1 << 2);
			GuiHelpers::PropFlag("Is Near Fake", intFlags, 1 << 3);

			// Fake Mesh Index - read-only display
			ImGui::AlignTextToFramePadding();
			ImGui::Text("Fake Mesh Index");
			ImGui::NextColumn(); ImGui::AlignTextToFramePadding();
			ImGui::Text("%02X", (*intFlags >> 4) & 0xFFFF);
			ImGui::NextColumn();

			// Extra Info Index - read-only display
			ImGui::AlignTextToFramePadding();
			ImGui::Text("Extra Info Index");
			ImGui::NextColumn(); ImGui::AlignTextToFramePadding();
			ImGui::Text("%02X", (*intFlags >> 20) & 0x7FF);
			ImGui::NextColumn();

			GuiHelpers::PropTreePop();
		}
	}

	void ReflectMaterialFlags(Material* comp)
	{
		Material::Flags* flags = &comp->m_Flags;

		if (GuiHelpers::PropTreeBegin("Flags", flags, "Bitfield %08X", flags))
		{
			unsigned int* intFlags = (unsigned int*)flags;

			{
				BYTE blendMode = flags->m_BlendMode;
				if (GuiHelpers::PropSliderByte("Blend Mode", &blendMode, 0, 7))
				{
					blendMode = blendMode & 0x7;
					flags->m_BlendMode = blendMode;
				}
			}

			{
				BYTE alphaDisplayMode = flags->m_AlphaDisplayMode;
				if (GuiHelpers::PropSliderByte("Alpha Display Mode", &alphaDisplayMode, 0, 3))
				{
					alphaDisplayMode = alphaDisplayMode & 0x3;
					flags->m_AlphaDisplayMode = alphaDisplayMode;
				}
			}

			GuiHelpers::PropFlagCb("Invert Alpha", intFlags, 1 << 5, [&]() { comp->UpdateRenderContextMask(); });

			{
				BYTE alphaTestValue = flags->m_AlphaTestValue;
				if (GuiHelpers::PropSliderByte("Alpha Test Value", &alphaTestValue, 0, 255))
				{
					flags->m_AlphaTestValue = alphaTestValue;
				}
			}

			GuiHelpers::PropFlagCb("Z-Write Disabled Opaque", intFlags, 1 << 14, [&]() { comp->UpdateRenderContextMask(); });
			GuiHelpers::PropFlagCb("Z-Write Disabled Alpha", intFlags, 1 << 15, [&]() { comp->UpdateRenderContextMask(); });
			GuiHelpers::PropFlagCb("Z-Test Disabled", intFlags, 1 << 16, [&]() { comp->UpdateRenderContextMask(); });
			GuiHelpers::PropFlagCb("Layer Material", intFlags, 1 << 17, [&]() { comp->UpdateRenderContextMask(); });
			GuiHelpers::PropFlagCb("Layer Override Albedo", intFlags, 1 << 18, [&]() { comp->UpdateRenderContextMask(); });
			GuiHelpers::PropFlagCb("Layer Override Normal", intFlags, 1 << 19, [&]() { comp->UpdateRenderContextMask(); });
			GuiHelpers::PropFlagCb("Layer Override Emissive", intFlags, 1 << 20, [&]() { comp->UpdateRenderContextMask(); });
			GuiHelpers::PropFlagCb("Pre-Transparent", intFlags, 1 << 21, [&]() { comp->UpdateRenderContextMask(); });
			GuiHelpers::PropFlagCb("Invert Culling", intFlags, 1 << 22, [&]() { comp->UpdateRenderContextMask(); });
			GuiHelpers::PropFlagCb("Flip Normal On Back-Face", intFlags, 1 << 23, [&]() { comp->UpdateRenderContextMask(); });
			GuiHelpers::PropFlagCb("Shadow Caster Opaque", intFlags, 1 << 24, [&]() { comp->UpdateRenderContextMask(); });
			GuiHelpers::PropFlagCb("Shadow Caster Alpha", intFlags, 1 << 25, [&]() { comp->UpdateRenderContextMask(); });
			GuiHelpers::PropFlagCb("Is Atlas Material", intFlags, 1 << 26, [&]() { comp->UpdateRenderContextMask(); });
			GuiHelpers::PropFlagCb("Alpha Test Enabled", intFlags, 1 << 27, [&]() { comp->UpdateRenderContextMask(); });
			GuiHelpers::PropFlagCb("Two-Sided", intFlags, 1 << 28, [&]() { comp->UpdateRenderContextMask(); });
			GuiHelpers::PropFlagCb("Material Disabled", intFlags, 1 << 29, [&]() { comp->UpdateRenderContextMask(); });
			GuiHelpers::PropFlagCb("Per-Pixel Lighting", intFlags, 1 << 30, [&]() { comp->UpdateRenderContextMask(); });
			GuiHelpers::PropFlagCb("Mask Write Disabled", intFlags, 1 << 31, [&]() { comp->UpdateRenderContextMask(); });

			GuiHelpers::PropTreePop();
		}
	}

	void ReflectMeshFlags(Mesh* comp)
	{
		Mesh::Flags* flags = &comp->m_Flags;

		if (GuiHelpers::PropTreeBegin("Flags", flags, "Bitfield %01X", flags))
		{
			unsigned int* intFlags = (unsigned int*)flags;
			GuiHelpers::PropFlag("Dynamic", intFlags, 1 << 0);
			GuiHelpers::PropFlag("Use Fake Mesh Draw Prim Masking", intFlags, 1 << 1);
			GuiHelpers::PropFlag("Use Fake Mesh Vertex Format", intFlags, 1 << 2);
			GuiHelpers::PropTreePop();
		}
	}

	void ReflectVisualFlags(Visual* comp)
	{
		Visual::Flags* flags = &comp->m_Flags;

		if (GuiHelpers::PropTreeBegin("Flags", flags, "Bitfield %08X", flags))
		{
			unsigned int* intFlags = (unsigned int*)flags;
			GuiHelpers::PropFlag("Copy Object On Duplicate", intFlags, 1 << 0);
			GuiHelpers::PropFlag("Has Per-Pixel Lighting", intFlags, 1 << 1);
			GuiHelpers::PropFlag("Has Per-Vertex Lighting", intFlags, 1 << 2);
			GuiHelpers::PropFlag("Hidden", intFlags, 1 << 3);
			GuiHelpers::PropFlag("Is Proxy", intFlags, 1 << 4);
			GuiHelpers::PropFlag("Is Occlusion Query Proxy", intFlags, 1 << 5);
			GuiHelpers::PropFlag("Is Occlusion Depth Write Proxy", intFlags, 1 << 6);
			GuiHelpers::PropFlag("Can Be Occluder", intFlags, 1 << 7);
			GuiHelpers::PropFlag("Can Be Reflected", intFlags, 1 << 8);
			GuiHelpers::PropFlag("Can Be Shadow Caster", intFlags, 1 << 9);

			// Display Order - read-only display
			ImGui::AlignTextToFramePadding();
			ImGui::Text("Display Order");
			ImGui::NextColumn(); ImGui::AlignTextToFramePadding();
			ImGui::Text("%ld", (*intFlags >> 10) & 0xF);
			ImGui::NextColumn();

			GuiHelpers::PropTreePop();
		}
	}

	void ReflectSkeletonComponentFlags(SkeletonComponent* comp)
	{
		SkeletonComponent::Flags* flags = &comp->m_SkeletonComponentFlags;

		if (GuiHelpers::PropTreeBegin("Flags", flags, "Bitfield %08X", flags))
		{
			unsigned int* intFlags = (unsigned int*)flags;

			// Valid LOD Level - read-only display
			ImGui::AlignTextToFramePadding();
			ImGui::Text("Valid LOD Level");
			ImGui::NextColumn(); ImGui::AlignTextToFramePadding();
			ImGui::Text("%ld", (*intFlags >> 0) & 0x7);
			ImGui::NextColumn();

			// Stored LOD Level - read-only display
			ImGui::AlignTextToFramePadding();
			ImGui::Text("Stored LOD Level");
			ImGui::NextColumn(); ImGui::AlignTextToFramePadding();
			ImGui::Text("%ld", (*intFlags >> 3) & 0x7);
			ImGui::NextColumn();

			// Resolve LOD Level - read-only display
			ImGui::AlignTextToFramePadding();
			ImGui::Text("Resolve LOD Level");
			ImGui::NextColumn(); ImGui::AlignTextToFramePadding();
			ImGui::Text("%ld", (*intFlags >> 6) & 0x7);
			ImGui::NextColumn();

			GuiHelpers::PropFlag("Enable Displacement", intFlags, 1 << 9);
			GuiHelpers::PropFlag("Dynamic BV", intFlags, 1 << 10);
			GuiHelpers::PropFlag("Enable Procedural Bones", intFlags, 1 << 11);
			GuiHelpers::PropFlag("Downgraded", intFlags, 1 << 12);

			GuiHelpers::PropTreePop();
		}
	}

	void ReflectEntityFlags(Entity* ent)
	{
		Entity::Flags* flags = &ent->m_EntityFlags;

		if (GuiHelpers::PropTreeBegin("Flags", flags, "Bitfield %08X", flags))
		{
			unsigned int* intFlags = (unsigned int*)flags;
			unsigned int* intFlags2 = intFlags + 1;

			GuiHelpers::PropFlagCb("Skip Group Matrix Update", intFlags, 1 << 0, [&]() { ent->FlagsChanged(); });
			GuiHelpers::PropFlagCb("Use Manual Physic Matrix Update", intFlags, 1 << 1, [&]() { ent->FlagsChanged(); });
			GuiHelpers::PropFlagCb("Is Spawned", intFlags, 1 << 2, [&]() { ent->FlagsChanged(); });
			GuiHelpers::PropFlagCb("Is Visible", intFlags, 1 << 3, [&]() { ent->FlagsChanged(); });
			GuiHelpers::PropFlagCb("Was Visible", intFlags, 1 << 4, [&]() { ent->FlagsChanged(); });
			GuiHelpers::PropFlagCb("Is Phantom", intFlags, 1 << 5, [&]() { ent->FlagsChanged(); });
			GuiHelpers::PropFlagCb("Is Static", intFlags, 1 << 6, [&]() { ent->FlagsChanged(); });
			GuiHelpers::PropFlagCb("Is Hidden", intFlags, 1 << 7, [&]() { ent->FlagsChanged(); });
			GuiHelpers::PropFlagCb("Is Small Object", intFlags, 1 << 8, [&]() { ent->FlagsChanged(); });
			GuiHelpers::PropFlagCb("Is Medium Object", intFlags, 1 << 9, [&]() { ent->FlagsChanged(); });

			// Render Last - read-only display
			ImGui::AlignTextToFramePadding();
			ImGui::Text("Render Last");
			ImGui::NextColumn(); ImGui::AlignTextToFramePadding();
			ImGui::Text("%ld", (*intFlags >> 10) & 0x2);
			ImGui::NextColumn();

			GuiHelpers::PropFlagCb("Force Included In Reflection", intFlags, 1 << 12, [&]() { ent->ReflectionFlagsChanged(); ent->FlagsChanged(); });
			GuiHelpers::PropFlagCb("Force Excluded From Reflection", intFlags, 1 << 13, [&]() { ent->ReflectionFlagsChanged(); ent->FlagsChanged(); });
			GuiHelpers::PropFlagCb("Eagle Vision Is Main Target", intFlags, 1 << 14, [&]() { ent->FlagsChanged(); });
			GuiHelpers::PropFlagCb("Eagle Vision Can Be Assassinated", intFlags, 1 << 15, [&]() { ent->FlagsChanged(); });
			GuiHelpers::PropFlagCb("Was Hidden", intFlags, 1 << 16, [&]() { ent->FlagsChanged(); });
			GuiHelpers::PropFlagCb("Has Moved From Origin", intFlags, 1 << 17, [&]() { ent->FlagsChanged(); });
			GuiHelpers::PropFlagCb("Was Hidden By A Fake Entity", intFlags, 1 << 18, [&]() { ent->FlagsChanged(); });
			GuiHelpers::PropFlagCb("Is Initialized", intFlags, 1 << 19, [&]() { ent->FlagsChanged(); });

			// Current LOD Level - read-only display
			ImGui::AlignTextToFramePadding();
			ImGui::Text("Current LOD Level");
			ImGui::NextColumn(); ImGui::AlignTextToFramePadding();
			ImGui::Text("%ld", (*intFlags >> 20) & 0x7);
			ImGui::NextColumn();

			GuiHelpers::PropFlagCb("LOD Level Dirty", intFlags, 1 << 23, [&]() { ent->FlagsChanged(); });
			GuiHelpers::PropFlagCb("Is Character", intFlags, 1 << 24, [&]() { ent->FlagsChanged(); });
			GuiHelpers::PropFlagCb("Shadow Caster", intFlags, 1 << 25, [&]() { ent->ShadowFlagsChanged(); ent->FlagsChanged(); });
			GuiHelpers::PropFlagCb("Shadow Receiver", intFlags, 1 << 26, [&]() { ent->ShadowFlagsChanged(); ent->FlagsChanged(); });
			GuiHelpers::PropFlagCb("Sunlight Receiver", intFlags, 1 << 27, [&]() { ent->ShadowFlagsChanged(); ent->FlagsChanged(); });
			GuiHelpers::PropFlagCb("Dynamic Lights Receiver", intFlags, 1 << 28, [&]() { ent->ShadowFlagsChanged(); ent->FlagsChanged(); });
			GuiHelpers::PropFlagCb("Forbid Not Visible LOD From Ragdoll", intFlags, 1 << 29, [&]() { ent->FlagsChanged(); });
			GuiHelpers::PropFlagCb("Has Skeleton Component", intFlags, 1 << 30, [&]() { ent->FlagsChanged(); });
			GuiHelpers::PropFlagCb("Has Constraint Component", intFlags, 1 << 31, [&]() { ent->FlagsChanged(); });

			GuiHelpers::PropFlagCb("Use Visibility Queries", intFlags2, 1 << 0, [&]() { ent->FlagsChanged(); });
			GuiHelpers::PropFlagCb("Visibility Occluder", intFlags2, 1 << 1, [&]() { ent->FlagsChanged(); });
			GuiHelpers::PropFlagCb("Always Visibility Occluder", intFlags2, 1 << 2, [&]() { ent->FlagsChanged(); });
			GuiHelpers::PropFlagCb("Ignore Occlusion For LOD Level", intFlags2, 1 << 3, [&]() { ent->FlagsChanged(); });
			GuiHelpers::PropFlagCb("Can Use Previous Occlusion For LOD Level", intFlags2, 1 << 4, [&]() { ent->FlagsChanged(); });
			GuiHelpers::PropFlagCb("Can Use Occlusion For LOD Level", intFlags2, 1 << 5, [&]() { ent->FlagsChanged(); });
			GuiHelpers::PropFlagCb("Requires Culling Info", intFlags2, 1 << 6, [&]() { ent->FlagsChanged(); });
			GuiHelpers::PropFlagCb("Ignore User Culling Planes", intFlags2, 1 << 7, [&]() { ent->FlagsChanged(); });
			GuiHelpers::PropFlagCb("Is Hidden By User Culling Planes", intFlags2, 1 << 8, [&]() { ent->FlagsChanged(); });
			GuiHelpers::PropFlagCb("Use Exact Skeleton Update Thread Path", intFlags2, 1 << 9, [&]() { ent->FlagsChanged(); });
			GuiHelpers::PropFlagCb("Use Synched Displacement Thread Path", intFlags2, 1 << 10, [&]() { ent->FlagsChanged(); });
			GuiHelpers::PropFlagCb("Use AI Interaction Multi-Thread Path", intFlags2, 1 << 11, [&]() { ent->FlagsChanged(); });
			GuiHelpers::PropFlagCb("Lock LOD To Nearest", intFlags2, 1 << 12, [&]() { ent->FlagsChanged(); });
			GuiHelpers::PropFlagCb("Lock LOD To Farthest", intFlags2, 1 << 13, [&]() { ent->FlagsChanged(); });

			// Entity Category - read-only display
			ImGui::AlignTextToFramePadding();
			ImGui::Text("Entity Category");
			ImGui::NextColumn(); ImGui::AlignTextToFramePadding();
			ImGui::Text("%ld", (*intFlags2 >> 14) & 0x1F);
			ImGui::NextColumn();

			GuiHelpers::PropFlagCb("User Mask 1", intFlags2, 1 << 19, [&]() { ent->FlagsChanged(); });
			GuiHelpers::PropFlagCb("User Mask 2", intFlags2, 1 << 20, [&]() { ent->FlagsChanged(); });
			GuiHelpers::PropFlagCb("User Mask 3", intFlags2, 1 << 21, [&]() { ent->FlagsChanged(); });
			GuiHelpers::PropFlagCb("User Mask 4", intFlags2, 1 << 22, [&]() { ent->FlagsChanged(); });
			GuiHelpers::PropFlagCb("User Mask 5", intFlags2, 1 << 23, [&]() { ent->FlagsChanged(); });
			GuiHelpers::PropFlagCb("On Engine Start Flag", intFlags2, 1 << 24, [&]() { ent->FlagsChanged(); });
			GuiHelpers::PropFlagCb("Weather Exposed", intFlags2, 1 << 25, [&]() { ent->FlagsChanged(); });

			GuiHelpers::PropTreePop();
		}
	}

	void ReflectEntity(Entity* ent)
	{
		char buffer[512];

		if (ent->m_Hierarchy)
		{
			sprintf_s(buffer, "Hierarchy##Entity_m_Hierarchy_%08X", (unsigned int)ent);
			if (ImGui::CollapsingHeader(buffer))
			{
				GuiHelpers::ReflectTransform(&ent->m_Hierarchy->Matrix);
			}
		}

		sprintf_s(buffer, "Transform##Entity_m_GlobalMatrix_%08X", (unsigned int)ent);
		if (ImGui::CollapsingHeader(buffer))
		{
			if (GuiHelpers::ReflectTransform(&ent->m_GlobalMatrix))
			{
				ent->SetGlobalMatrixInternal(&ent->m_GlobalMatrix, true);
			}
		}

		ImGui::Separator();

		unsigned int* intCustomFlags = (unsigned int*)&ent->m_CustomFlags;
		unsigned int* intFlags = (unsigned int*)&ent->m_EntityFlags;
		unsigned int* intFlags2 = intFlags + 1;
		sprintf_s(buffer, "Display bones##Entity_m_RenderSkeleton_%08X", (unsigned int)ent);
		ImGui::CheckboxFlags(buffer, intCustomFlags, 1 << 1);

		ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(2, 2));
		ImGui::Columns(2);
		ImGui::Separator();

		ImGui::AlignTextToFramePadding();
		ImGui::Text("Data owner");
		ImGui::NextColumn(); ImGui::AlignTextToFramePadding();
		ImGui::Text("%08X", ent->m_DataOwner);

		ImGui::NextColumn(); ImGui::AlignTextToFramePadding();
		ImGui::Text("Associated world");
		ImGui::NextColumn(); ImGui::AlignTextToFramePadding();
		ImGui::Text("%08X", ent->m_AssociatedWorld);

		ImGui::NextColumn(); ImGui::AlignTextToFramePadding();
		ImGui::Text("Fake Cell Index");
		ImGui::NextColumn(); ImGui::AlignTextToFramePadding();
		ImGui::Text("%ld", ent->m_FakeCellIndex);

		ImGui::NextColumn(); ImGui::AlignTextToFramePadding();
		ImGui::Text("Scale");
		ImGui::NextColumn(); ImGui::AlignTextToFramePadding();
		sprintf_s(buffer, "##Entity_m_Scale_%08X", (unsigned int)ent);
		ImGui::DragFloat(buffer, &ent->m_Scale, 0.01f);

		ImGui::NextColumn(); ImGui::AlignTextToFramePadding();
		ImGui::Text("Camera Square Distance");
		ImGui::NextColumn(); ImGui::AlignTextToFramePadding();
		sprintf_s(buffer, "##Entity_m_CameraSquareDistance_%08X", (unsigned int)ent);
		ImGui::DragFloat(buffer, &ent->m_CameraSquareDistance, 0.01f);

		ImGui::NextColumn(); ImGui::AlignTextToFramePadding();
		ImGui::Text("Unshare Context");
		ImGui::NextColumn(); ImGui::AlignTextToFramePadding();
		ImGui::Text("%08X", ent->m_UnshareContext);

		ImGui::NextColumn(); ImGui::AlignTextToFramePadding();
		ImGui::Text("Graphic Node");
		ImGui::NextColumn(); ImGui::AlignTextToFramePadding();
		ImGui::Text("%08X", ent->m_GraphicNode);

		ImGui::NextColumn(); ImGui::AlignTextToFramePadding();
		ImGui::Text("Graphic World Index");
		ImGui::NextColumn(); ImGui::AlignTextToFramePadding();
		ImGui::Text("%ld", ent->m_GraphicWorldIndex);

		ImGui::NextColumn(); ImGui::AlignTextToFramePadding();
		ImGui::Text("Primal Associated World");
		ImGui::NextColumn(); ImGui::AlignTextToFramePadding();
		ImGui::Text("%08X", ent->m_PrimalAssociatedWorld);

		ImGui::NextColumn(); ImGui::AlignTextToFramePadding();
		ImGui::Text("Entity Manager Index");
		ImGui::NextColumn(); ImGui::AlignTextToFramePadding();
		ImGui::Text("%ld", ent->m_EntityManagerIndex);

		ImGui::NextColumn(); ImGui::AlignTextToFramePadding();
		ImGui::Text("Entity Sequence Number");
		ImGui::NextColumn(); ImGui::AlignTextToFramePadding();
		ImGui::Text("%ld", ent->m_EntitySequenceNumber);

		ImGui::NextColumn(); ImGui::AlignTextToFramePadding();
		ImGui::Text("World Operations Count");
		ImGui::NextColumn(); ImGui::AlignTextToFramePadding();
		ImGui::Text("%ld", ent->m_WorldOperationsCount);

		ImGui::NextColumn(); ImGui::AlignTextToFramePadding();
		ImGui::Text("Entity AI Lock");
		ImGui::NextColumn(); ImGui::AlignTextToFramePadding();
		ImGui::Text("%08X", ent->m_EntityAiLock);

		ImGui::NextColumn(); ImGui::AlignTextToFramePadding();
		ImGui::Text("AI Component");
		ImGui::NextColumn(); ImGui::AlignTextToFramePadding();
		ImGui::Text("%08X", ent->m_AIComponent);

		ImGui::NextColumn(); ImGui::AlignTextToFramePadding();
		ImGui::Text("Components Version");
		ImGui::NextColumn(); ImGui::AlignTextToFramePadding();
		ImGui::Text("%ld", ent->m_ComponentsVersion);

		ImGui::NextColumn(); ImGui::AlignTextToFramePadding();
		ImGui::Text("Is Occluded In Opaque");
		ImGui::NextColumn(); ImGui::AlignTextToFramePadding();
		sprintf_s(buffer, "##Entity_m_IsOccludedInOpaque_%08X", (unsigned int)ent);
		ImGui::Checkbox(buffer, &ent->m_IsOccludedInOpaque);

		ImGui::NextColumn(); ImGui::AlignTextToFramePadding();
		ImGui::Text("Is Occluded In Reflection");
		ImGui::NextColumn(); ImGui::AlignTextToFramePadding();
		sprintf_s(buffer, "##Entity_m_IsOccludedInReflection_%08X", (unsigned int)ent);
		ImGui::Checkbox(buffer, &ent->m_IsOccludedInReflection);

		ImGui::NextColumn();

		ReflectReference<ManagedObject>(&ent->Unk00, "Unknown reference");

		ReflectEntityFlags(ent);

		ImGui::Columns(1);
		ImGui::Separator();
		ImGui::PopStyleVar();

		sprintf_s(buffer, "Components##Entity_m_Components_%08X", (unsigned int)ent);
		if (ImGui::CollapsingHeader(buffer))
		{
			sprintf_s(buffer, "Components##Entity_m_Components_Columns_%08X", (unsigned int)ent);

			ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(2, 2));
			ImGui::Columns(2, buffer);
			ImGui::Separator();

			for (int i = 0; i < ent->m_Components.GetSize(); i++)
			{
				Component* comp = *(Component**)ent->m_Components.GetElement(i);

				if (!comp)
				{
					continue;
				}

				ClassDescriptor* descriptor = comp->GetClassDescriptor();

				if (descriptor == LiteRagdollComponent::GetStaticClassDescriptor())
				{
					ReflectManagedObject<LiteRagdollComponent>((ManagedObject*)comp);
				}
				else if (descriptor == SkeletonComponent::GetStaticClassDescriptor())
				{
					ReflectManagedObject<SkeletonComponent>((ManagedObject*)comp);
				}
				else if (descriptor == Visual::GetStaticClassDescriptor())
				{
					ReflectManagedObject<Visual>((ManagedObject*)comp);
				}
				else
				{
					ReflectManagedObject<Component>(comp);
				}
			}

			ImGui::Columns(1);
			ImGui::Separator();
			ImGui::PopStyleVar();
		}
	}

	void RenderSkeleton(Entity* ent, ImDrawList* draw_list)
	{
		ClassDescriptor* descriptor = SkeletonComponent::GetStaticClassDescriptor();

		if (!descriptor)
		{
			return;
		}

		SkeletonComponent* comp = (SkeletonComponent*)ent->GetComponentByType(descriptor);

		if (comp)
		{
			int count = comp->GetBoneCount();

			for (int i = 0; i < count; i++)
			{
				unsigned int boneId = comp->GetBoneID(i);

				BoneHandle* bone = comp->GetBoneByID(boneId);

				if (!bone)
				{
					continue;
				}

				if (!bone->HasFather())
				{
					continue;
				}

				BoneHandle* boneFather = bone->GetFather();

				if (!boneFather)
				{
					continue;
				}

				HookMath::Vector4 pos = bone->GetPosition();
				HookMath::Vector4 posFather = boneFather->GetPosition();

				HookMath::Vector3 coords;
				HookMath::Vector3 coordsFather;
				Camera::ToScreenSpace(&pos, &coords);
				Camera::ToScreenSpace(&posFather, &coordsFather);

				if (Camera::IsInScreenSpace(pos) || Camera::IsInScreenSpace(posFather))
					draw_list->AddLine(ImVec2(coords.x, coords.y), ImVec2(coordsFather.x, coordsFather.y), ImGui::ColorConvertFloat4ToU32(Settings.BonesColor), 2.0f);

				if (!bone->GetChildBoneCount())
				{
					float length = HookMath::Modulo(posFather - pos) * 0.5f;
					HookMath::Transform t = {};
					bone->GetTransform(&t);
					HookMath::Vector4 leafPos = pos + HookMath::Vector4{ t.M11, t.M12, t.M13 } *length;

					HookMath::Vector3 leafCoords;
					Camera::ToScreenSpace(&leafPos, &leafCoords);

					if (Camera::IsInScreenSpace(pos) || Camera::IsInScreenSpace(leafPos))
						draw_list->AddLine(ImVec2(coords.x, coords.y), ImVec2(leafCoords.x, leafCoords.y), ImGui::ColorConvertFloat4ToU32(Settings.BonesColor), 2.0f);
				}

				delete(bone);
				delete(boneFather);
			}
		}
	}
}
