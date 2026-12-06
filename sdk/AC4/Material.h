#pragma once

#include "Global.h"
#include "DynamicProperties.h"
#include "HandleManager.h"

class Material;

class TextureBase : public ManagedObject
{
public:
};

class TextureSelector : public TextureBase
{
public:
	unsigned int m_Unk00;
	BYTE m_TextureSpecificationMethod;
	BYTE m_MapType;
	WORD m_FrameNumber;
	Reference m_TextureSet;
	Reference m_Texture;
	LString m_FireItemUniqueID;
	Material* m_OwnerMaterial;

	inline static ClassDescriptor* GetStaticClassDescriptor()
	{
		return Hook::CallCdeclMethod<ClassDescriptor*>(0x0094A910);
	}

	inline void DeleteTexture()
	{
		if (m_Texture.IsValid())
		{
			m_Texture.DeleteObject();
		}
	}

	bool LoadTextureMap();
};

class TextureSet : public ManagedObject
{
public:
	Reference m_Diffuse;
	Reference m_Normal;
	Reference m_Specular;
	Reference m_SpecularPower;
	Reference m_OffsetBump;
	Reference m_Emissive;
	Reference m_Transmission;
	Reference m_Occlusion;
	Reference m_Mask1;
	Reference m_Mask2;
	Reference m_Generic;
	Handle m_Source;
	bool m_DirtyFlag;

	inline static ClassDescriptor* GetStaticClassDescriptor()
	{
		return Hook::CallCdeclMethod<ClassDescriptor*>(0x0096ABB0);
	}
};

class Material : public ManagedObject
{
public:
	class CustomVectorUpdater
	{
		bool m_IsDynamic;
		unsigned int m_DynamicPropID;
		void* m_Operator;
		SmallArray<HookMath::Vector4> m_Vectors;
	};

	class Flags
	{
	public:
		unsigned int m_BlendMode : 3;
		unsigned int m_AlphaDisplayMode : 2;
		unsigned int m_InvertAlpha : 1;
		unsigned int m_AlphaTestValue : 8;
		unsigned int m_ZWriteDisabledOpaque : 1;
		unsigned int m_ZWriteDisabledAlpha : 1;
		unsigned int m_ZTestDisabled : 1;
		unsigned int m_LayerMaterial : 1;
		unsigned int m_LayerOverrideAlbedo : 1;
		unsigned int m_LayerOverrideNormal : 1;
		unsigned int m_LayerOverrideEmissive : 1;
		unsigned int m_PreTransparent : 1;
		unsigned int m_InvertCulling : 1;
		unsigned int m_FlipNormalOnBackFace : 1;
		unsigned int m_ShadowCasterOpaque : 1;
		unsigned int m_ShadowCasterAlpha : 1;
		unsigned int m_IsAtlasMaterial : 1;
		unsigned int m_AlphaTestEnabled : 1;
		unsigned int m_TwoSided : 1;
		unsigned int m_MaterialDisabled : 1;
		unsigned int m_PerPixelLighting : 1;
		unsigned int m_MaskWriteDisabled : 1;
	};

	class ResourceFlags
	{
		BYTE m_HasPendingDelayedResources : 1;
		BYTE m_IsLinkedToPendingDelayedResources : 1;
		BYTE m_MustUpdateAfterReset : 1;
	};

	Reference m_MaterialTemplate;
	Reference m_TextureSet;
	Flags m_Flags;
	SmallArray<void*> m_MaterialAddons;
	Reference m_BackFaceMaterial;
	float m_FogFarFactorTransparent;
	float m_FogMistFactorTransparent;
	float m_FogHeightFactorTransparent;
	int m_Category;
	Mask m_Mask;
	Mask16 m_MaterialMatchMask;
	bool m_DirtyFlag;
	DynamicProperties m_DynamicProperties;
	unsigned int m_ChangeID;
	SmallArray<CustomVectorUpdater> m_CustomVectorUpdaters;
	BYTE m_RenderContextMask;
	bool m_MustUpdateAfterReset;
	void* m_HWMaterial;
	SmallArray<Reference> m_DuplicatedMaterialsWithPendingDelayedResources;
	SmallArray<void> m_ProxiesInUse;
	ResourceFlags m_ResourceFlags;

	inline static ClassDescriptor* GetStaticClassDescriptor()
	{
		return Hook::CallCdeclMethod<ClassDescriptor*>(0x008AF640);
	}

	int UpdateRenderContextMask();
	void UpdateAllProperties();
	void UpdateProperty(unsigned int propertyID);
};
