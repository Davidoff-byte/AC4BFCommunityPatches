#pragma once

// Entity inspector reflection, see Reflection.cpp

#include "GuiHelpers.h"
#include <AC4/Global.h>
#include <AC4/GraphicObject.h>
#include <AC4/Material.h>
#include <AC4/DynamicProperties.h>
#include <AC4/Scimitar/Entity/Entity.h>
#include <AC4/Scimitar/Entity/Components/LiteRagdollComponent.h>
#include <AC4/Scimitar/Entity/LiteRagdoll/LiteRagdoll.h>
#include <AC4/Scimitar/Entity/LiteRagdoll/LiteRagdollCapsule.h>
#include <AC4/Scimitar/Entity/LiteRagdoll/LiteRagdollExternalCapsule.h>
#include <AC4/Scimitar/Entity/Components/SkeletonComponent.h>
#include <AC4/Scimitar/Entity/Components/VisualComponent.h>

namespace Gui
{
	template <typename T>
	void ReflectReference(Reference* ref, const char* name);

	template <typename T>
	void ReflectHandle(Handle* ref, const char* name);

	template <typename T>
	void ReflectHandleContainer(HandleContainer* container);

	template <typename T>
	void ReflectObject(T* object);

	template <typename T>
	void ReflectManagedObject(ManagedObject* object);

	template <typename T>
	void ReflectSmallArray(SmallArray<T>* array, const char* name, const char* objectName = "Object");

	template <>
	void ReflectSmallArray<unsigned int>(SmallArray<unsigned int>* array, const char* name, const char* objectName);

	template <typename T>
	void ReflectSmallPtrArray(SmallArray<T*>* array, const char* name, const char* objectName = "Object");

	template <typename T>
	void ReflectSmallReferencePtrArray(SmallArray<Reference*>* array, const char* name, const char* objectName = "Object");
	template <typename T>
	void ReflectSmallReferenceArray(SmallArray<Reference>* array, const char* name, const char* objectName = "Object");

	template <>
	void ReflectObject<LODLut>(LODLut* object);

	template <>
	void ReflectObject<LODDescriptor>(LODDescriptor* object);

	template <>
	void ReflectObject<GraphicObjectInstanceData>(GraphicObjectInstanceData* object);

	template <>
	void ReflectObject<MeshInstanceData>(MeshInstanceData* object);

	template <>
	void ReflectObject<BoneHandle>(BoneHandle* object);

	template <>
	void ReflectObject<LiteRagdollCapsule>(LiteRagdollCapsule* object);

	template <>
	void ReflectObject<LiteRagdollCapsuleInstance>(LiteRagdollCapsuleInstance* object);

	template <>
	void ReflectObject<LiteRagdollCapsulePreviousPosition>(LiteRagdollCapsulePreviousPosition* object);

	template <>
	void ReflectObject<LiteRagdollCapsuleInstance*>(LiteRagdollCapsuleInstance** object);

	template <>
	void ReflectObject<LiteRagdollExternalCapsule>(LiteRagdollExternalCapsule* object);

	template <>
	void ReflectObject<LiteRagdollInstance>(LiteRagdollInstance* object);

	template <>
	void ReflectObject<BallJointChain>(BallJointChain* object);

	template <>
	void ReflectObject<BallJointChain::MemberData>(BallJointChain::MemberData* object);

	template <>
	void ReflectObject<ComponentCache>(ComponentCache* object);

	template <>
	void ReflectObject<WindForce>(WindForce* object);

	template <>
	void ReflectObject<SkeletonComponent::MemberData>(SkeletonComponent::MemberData* object);

	template <>
	void ReflectObject<MeshBone>(MeshBone* object);

	template <>
	void ReflectObject<Mask16>(Mask16* object);

	template <>
	void ReflectObject<Mask>(Mask* object);

	template <>
	void ReflectObject<PackedOrthonormalMatrix>(PackedOrthonormalMatrix* object);

	template <>
	void ReflectObject<LODSelectorInstance>(LODSelectorInstance* object);

	template <>
	void ReflectManagedObject<LODSelector>(ManagedObject* object);

	template <>
	void ReflectManagedObject<Component>(ManagedObject* object);

	template <>
	void ReflectManagedObject<LiteRagdoll>(ManagedObject* object);

	template <>
	void ReflectManagedObject<LiteRagdollComponent>(ManagedObject* object);

	template <>
	void ReflectManagedObject<SkeletonComponent>(ManagedObject* object);

	template <>
	void ReflectManagedObject<Visual>(ManagedObject* object);

	template <>
	void ReflectManagedObject<Mesh>(ManagedObject* object);

	template <>
	void ReflectManagedObject<Material>(ManagedObject* object);

	template <>
	void ReflectManagedObject<TextureSet>(ManagedObject* object);

	template <>
	void ReflectManagedObject<TextureSelector>(ManagedObject* object);

	bool ReflectDynamicPropertiesValue(PropertyDescriptor* prop, void* data);

	unsigned int ReflectDynamicProperties(DynamicProperties* props);

	void ReflectLODSelectorInstanceFlags(LODSelectorInstance* comp);

	void ReflectLODSelectorFlags(LODSelector* comp);

	void ReflectLODDescriptorFlags(LODDescriptor* comp);

	void ReflectGraphicObjectInstanceDataFlags(GraphicObjectInstanceData* comp);

	void ReflectMeshInstanceDataFlags(MeshInstanceData* comp);

	template <>
	void ReflectObject<MeshInstanceMaterialInfo>(MeshInstanceMaterialInfo* object);

	template <>
	void ReflectObject<MeshInstanceExtraInfo>(MeshInstanceExtraInfo* object);

	void ReflectMaterialFlags(Material* comp);

	void ReflectSkeletonComponentFlags(SkeletonComponent* comp);

	void ReflectMeshFlags(Mesh* comp);

	void ReflectVisualFlags(Visual* comp);

	void ReflectEntityFlags(Entity* ent);

	void ReflectEntity(Entity* ent);

	void RenderSkeleton(Entity* ent, ImDrawList* draw_list);

	// Queues the capsule to be drawn by the debug renderer on the next frame, see Renderer.cpp
	void RenderLiteRagdollCapsule(LiteRagdollCapsuleInstance* instance);
	void RenderLiteRagdoll(LiteRagdollInstance* instance);
}
