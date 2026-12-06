#pragma once

#include "Global.h"
#include "Scimitar/Entity/Components/VisualComponent.h"
#include "Scimitar/Entity/Components/SkeletonComponent.h"
#include "Scimitar/ICustomShaderSetup.h"
#include "Material.h"

class Visual;

class PackedOrthonormalMatrix
{
public:
	WORD m_J0;
	WORD m_J1;
	WORD m_J2;
	WORD m_K0;
	WORD m_K1;
	WORD m_K2;
	unsigned int m_TransA;
	unsigned int m_TransB;
};

class MeshBone
{
public:
	unsigned int m_BoneID;
	PackedOrthonormalMatrix m_PackedInitialMatrixInverse;
};

class GraphicObject : public ManagedObject
{
public:
	Reference UnkBuildTable01;
	int ResourceCategory;
	Reference UnkBuildTable02;
	unsigned int Generated : 8;
	unsigned int m_MirrorAxis : 2;
	unsigned int m_ScheduledForReinit : 1;

	inline static ClassDescriptor* GetStaticClassDescriptor()
	{
		return Hook::CallCdeclMethod<ClassDescriptor*>(0x009260F0);
	}
};

class LightFlare : public Object
{
public:
	HookMath::Transform m_ObjectMatrix;
	HookMath::Vector4 m_OwnerPosition;
	Reference m_FlareTexture;
	float m_FlareWidth;
	float m_FlareHeight;
	float m_OcclusionWidth;
	float m_OcclusionHeight;
	float m_FlareIntensity;
	float m_FlareOffset;
	BlendMode m_BlendMode;
	Color m_FlareColor;
	bool m_Enabled;
	bool m_Scale;
	bool m_Fade;
	uint32_t m_TotalPixelsQuery;
	uint32_t m_ActualPixelsQuery;
	void* m_CachedFlarePlatformGfxTexture;
};

class Light : public GraphicObject
{
public:
	class Flags
	{
	public:
		uint32_t m_Dynamic : 1;
		uint32_t m_CastShadows : 1;
		uint32_t m_SpecularEnabled : 1;
		uint32_t m_AffectCharacters : 1;
		uint32_t m_AffectEnvironment : 1;
		uint32_t m_AffectDeferred : 1;
		uint32_t m_AffectUserMask1 : 1;
		uint32_t m_AffectUserMask2 : 1;
		uint32_t m_AffectUserMask3 : 1;
		uint32_t m_AffectUserMask4 : 1;
		uint32_t m_AffectUserMask5 : 1;
		uint32_t m_IsDirectLighting : 1;
		uint32_t m_IsIndirectLighting : 1;
		uint32_t m_Flickering : 1;
		uint32_t m_Active : 1;
		uint32_t m_DirtyFlag : 1;
	};

	char padding[4];
	Flags m_Flags;
	float m_Intensity;
	TimeOscillatorData m_IntensityOscillator;
	LightFlare m_Flare;
	uint32_t m_ShadowMapResolution;
	float m_NormalBias;
	float m_LightDirectionBias;
	float m_TwoSidedNormalBias;
	float m_FadeStart;
	float m_FadeEnd;
	Color m_LightColor;

	inline static ClassDescriptor* GetStaticClassDescriptor()
	{
		return Hook::CallCdeclMethod<ClassDescriptor*>(0x917680);
	}
};

class OmniLight : public Light
{
public:
	float m_Near;
	float m_Far;

	inline static ClassDescriptor* GetStaticClassDescriptor()
	{
		return Hook::CallCdeclMethod<ClassDescriptor*>(0x917730);
	}
};

class SpotLight : public Light
{
public:
	float m_LittleAlpha;
	float m_BigAlpha;
	Reference m_Cookie;
	float m_Near;
	float m_Far;
	int m_ProjectorIndex;
	bool m_NearFarAttenuation;

	inline static ClassDescriptor* GetStaticClassDescriptor()
	{
		return Hook::CallCdeclMethod<ClassDescriptor*>(0x9176A0);
	}
};

class DirectionalLight : public Light
{
public:
	inline static ClassDescriptor* GetStaticClassDescriptor()
	{
		return Hook::CallCdeclMethod<ClassDescriptor*>(0x917740);
	}
};

class SunLight : public DirectionalLight
{
public:
	bool m_UseCustomSpecularVector;
	HookMath::Vector4 m_CustomSpecularVector;

	inline static ClassDescriptor* GetStaticClassDescriptor()
	{
		return Hook::CallCdeclMethod<ClassDescriptor*>(0x917760);
	}
};

class Mesh : public GraphicObject
{
public:
	class Flags
	{
	public:
		BYTE m_Dynamic : 1;
		BYTE m_UseFakeMeshDrawPrimMasking : 1;
		BYTE m_UseFakeMeshVertexFormat : 1;
	};

	SmallArray<void*> m_SubMeshes;
	int m_DynamicMeshVertexCount;
	int m_DynamicMeshIndexCount;
	int m_UserCategory;
	void* m_CompiledMesh;
	SmallArray<Reference> m_CompiledMeshMaterials;
	SmallArray<MeshBone> m_Bones;
	Flags m_Flags;

	inline static ClassDescriptor* GetStaticClassDescriptor()
	{
		return Hook::CallCdeclMethod<ClassDescriptor*>(0x00931060);
	}
};

class LODDescriptor
{
public:
	class Flags
	{
	public:
		BYTE m_FakeType : 2;
		BYTE m_UseLowShaderLOD : 1;
	};

	Reference m_Object_CurrentGen;
	float m_SwitchDistance_CurrentGen;
	float m_TransitionZoneSize;
	Flags m_Flags;
};

class LODLut
{
public:
	unsigned int m_CharacterLODMinLODIndex;
	unsigned int m_BlendObjectIndex;
	HookMath::Vector2 m_BlendFactorScaleBias[5];
	BYTE m_ContinuousToReal[5];
	BYTE m_RealToContinuous[5];
	BYTE m_NbValidLevels;
};

class LODSelector : public GraphicObject
{
public:
	class Flags
	{
	public:
		BYTE m_UseNullObjects : 1;
		BYTE m_ForceNoBlend_CurrentGen : 1;
		BYTE m_ForceNoComputeBlendFactor : 1;
		BYTE m_UseBlendFactorWithDefaultTransition : 1;
	};

	LODDescriptor m_LODDescs[5];
	Flags m_Flags;
	LODLut m_LODLut;

	inline static ClassDescriptor* GetStaticClassDescriptor()
	{
		return Hook::CallCdeclMethod<ClassDescriptor*>(0x00866CD0);
	}
};

class MeshInstanceExtraInfo
{
public:
	SkeletonComponent* m_SkeletonComponent;
	SmallArray<unsigned int> m_MeshBoneToSkeletonTable;
	Handle m_MaterialOverrider;
	Material* m_GlobalMaterialOverride;
};

class GraphicObjectInstanceData : public Object
{
public:
	class Flags
	{
	public:
		unsigned int m_ScheduledForReinit : 1;
		unsigned int m_RenderContextMask : 8;
		unsigned int m_UseLowShaderLOD : 1;
		unsigned int m_SceneContext : 5;
		unsigned int m_IsCharacter : 1;
	};

	Visual* m_Owner;
	void* m_HWGraphicObjectInstance;
	Flags m_GraphicObjectFlags;

	inline static ClassDescriptor* GetStaticClassDescriptor()
	{
		return Hook::CallCdeclMethod<ClassDescriptor*>(0x00926100);
	}
};

class MeshInstanceMaterialInfo
{
public:
	GraphicObjectInstanceData* m_GraphicObjectInstance;
	Handle m_MeshMaterial;
	Reference m_InstanceMaterial;
	SmallArray<Reference> m_OverlayMaterials;

	inline static ClassDescriptor* GetStaticClassDescriptor()
	{
		return Hook::CallCdeclMethod<ClassDescriptor*>(0x0082A6F0);
	}
};

class MeshInstanceData : public GraphicObjectInstanceData
{
public:
	class Flags
	{
	public:
		unsigned int m_VerticesInGlobal : 1;
		unsigned int m_Activated : 1;
		unsigned int m_IsFake : 1;
		unsigned int m_IsNearFake : 1;
		unsigned int m_FakeMeshIndex : 16;
		unsigned int m_ExtraInfoIndex : 11;
	};

	Mesh* m_Mesh;
	Flags m_Flags;
	SmallArray<MeshInstanceMaterialInfo> m_MaterialInfos;
	MeshInstanceExtraInfo* m_ExtraInfo;

	inline static ClassDescriptor* GetStaticClassDescriptor()
	{
		return Hook::CallCdeclMethod<ClassDescriptor*>(0x00935920);
	}
};

class LODSelectorInstance : public GraphicObjectInstanceData
{
public:
	class Flags
	{
	public:
		BYTE m_CurrentLODIndex : 3;
		BYTE m_IsBlending : 1;
		BYTE m_ForceNoBlend : 1;
	};

	LODSelector* m_LODSelector;
	GraphicObjectInstanceData* m_LODInstanceData[5];
	Flags m_Flags;
	float m_LevelInterpolationFactor;
	bool m_InterpolatingLevel;

	inline static ClassDescriptor* GetStaticClassDescriptor()
	{
		return Hook::CallCdeclMethod<ClassDescriptor*>(0x00866CE0);
	}
};
