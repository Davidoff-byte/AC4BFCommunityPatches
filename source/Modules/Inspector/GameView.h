#pragma once

// Game types and helpers the inspector and the debug renderer need that the shared SDK doesn't have: the player
// lookup (Player.cpp of AC4Tweaker), the camera view and its screen space projections (Camera.cpp) and the graphics
// device classes (Renderer.h). Local copies so this module doesn't depend on the Cheats and Freecam modules.

#include <AC4/Global.h>
#include <AC4/HookMath.h>
#include <d3d11.h>

class Entity;

namespace Player
{
	// World::GetPlayer (sub_70E810) of the current world, nullptr while no world is loaded
	Entity* GetPlayer();
}

namespace Camera
{
	struct ReverseProjectionParameters
	{
		float m_Z1 = 0.0f;
		float m_Z2 = 0.0f;
		float m_InvW = 0.0f;
		float m_InvH = 0.0f;
		float m_LR = 0.0f;
		float m_TB = 0.0f;
	};

	struct CameraFrustum
	{
		HookMath::Plane m_Near = {};
		HookMath::Plane m_Up = {};
		HookMath::Plane m_Down = {};
		HookMath::Plane m_Left = {};
		HookMath::Plane m_Right = {};
		HookMath::Plane m_Far = {};
	};

	struct CameraView
	{
		HookMath::Transform m_ViewMatrix = {};
		float m_FOV = 0.8075f;
		float m_Near = 0.1f;
		float m_Far = 1200.0f;
		float m_AspectRatio = 1.78f;
		int m_ProjectionType = 0;
		float m_OrthoZoom = 0.0f;
		int m_AspectType = 0;
		int* m_ViewToTrack = NULL;
		int* m_World = NULL;
		float m_LastWidth = 1920.0f;
		float m_LastHeight = 1080.0f;
		float m_SuperSamplingFactor = 1.0f;
		int m_ViewIndex = 0;
		HookMath::Rect m_Viewport = {};
		HookMath::Rect m_ViewportCropArea = {};
		HookMath::Rect m_EffectiveViewport = {};
		bool m_MainView = false;
		bool m_Skip = false;
		bool m_SizeChanged = false;
		char padding_0000 = 0;
		float m_UsedAspectRatio = 1.78f;
		__declspec(align(8)) HookMath::Transform m_ViewProjectionMatrix = {};
		HookMath::Transform m_ProjectionMatrix = {};
		HookMath::Transform m_EmptyMatrix = {};
		HookMath::Transform m_InverseViewMatrix = {};
		ReverseProjectionParameters m_ReverseProjectionParams = {};
		int* m_ViewSurface = NULL;
		__declspec(align(8)) CameraFrustum m_Frustum = {};
		int* m_RenderBatch = NULL;
		float m_AnimatedNear = 0.0f;
		bool m_IsInWorldTransition = false;
		char m_GraphicViewTasks[1988] = {};
	};

	// The main camera view, nullptr before the first view is created
	CameraView* GetView();
	void ToScreenSpace(HookMath::Vector4* pos, HookMath::Vector3* coords);
	void ScreenToWorldSpace(HookMath::Vector2* point, HookMath::Vector4* origin, HookMath::Vector4* direction);
	bool IsInScreenSpace(HookMath::Vector4 pos);
}

class GfxContextInterface
{
public:
	int (**vtbl)(...);
	void* m_UnkID3D11Resource;
	ID3D11DeviceContext* m_MainContext;
	ID3D11DeviceContext* m_SecondaryContext;
};

class GfxContext
{
public:
	int (**vtbl)(...);
	GfxContextInterface* m_ContextInterface;
};

class GfxDevice
{
public:
	int (**vtbl)(...);
	ID3D11Device* m_Device;
};

class GfxHardware
{
public:
	GfxDevice* m_MainDevice;

	inline static GfxHardware* Get()
	{
		return *(GfxHardware**)0x04DCF634;
	}
};

class GfxDirectDisplay
{
public:
	int (**vtbl)(...);
	void* m_Renderer;
	void* m_Device;
	bool m_ScreenMode;
	void* m_CurrentVertexPtr;
	uint32_t m_NbVertex;
	bool m_CoordsInPixel;
	int m_CurrentPrimitive;
	uint32_t m_Granularity;
	bool m_KeepShader;
	bool m_KeepConstantsAndRenderStates;
	HookMath::Vector4 m_LightDirection;
	bool m_DiscardBuffer;
	uint32_t m_RequestedPickingID;
	int m_CurrentVertexFormat;
	uint32_t m_CustomVertexSize;
	HookMath::Vector4 m_Color;
	HookMath::Vector4 m_ColorAdd;
	HookMath::Vector4 m_ColorMul;
	bool m_UseGreenAsAlpha;
	bool m_IsAntiAliasFireFont;
	bool m_UseDotColor;
	bool m_OverrideTexture;
	HookMath::Vector4 m_TextBlurWeights;
	uint32_t m_ViewportWidth;
	uint32_t m_ViewportHeight;
	float m_ViewportX;
	float m_ViewportY;
	float m_ViewportW;
	float m_ViewportH;
	HookMath::Transform m_PixelToScreenMatrix;
	uint64_t m_DirectShaderKey;
	uint64_t m_NoColorDirectShaderKey;
	uint64_t m_FaceNormalDirectShaderKey;
	GfxContext* m_Context;
	Reference m_OverridenMaterial;
	bool m_OverrideWorldMatrix;
	HookMath::Transform m_World;
	bool m_CustomTextureMatrix;
	HookMath::Transform m_TextureMatrix;
};

class GfxDeviceOptions
{
public:
	bool m_SupportsR16G16;
	bool m_SupportsMRT;
	bool m_SupportsShaderModel3;
	bool m_SupportsR16F;
	bool m_SupportsFloat16Blending;
	bool m_SupportsInteger16Blending;
	bool m_SupportsMinAnisotropic;
	bool m_SupportsMagAnisotropic;
	bool m_SupportsDec3N;
	bool m_SupportsNullRenderTarget;
	bool m_SupportsDepthTexture;
	bool m_SupportsFeatureLevelDX11;
};

class GfxGraphicDevice
{
public:
	int (**vtbl)(...);
	Camera::CameraView* m_CurrentView;
	void* m_CurrentViewSurface;
	uint32_t m_MaxNumProjectors;
	uint32_t m_ShadowMapSize;
	GfxDirectDisplay* m_DirectDisplay;
	GfxDeviceOptions m_DeviceOptions;

	inline static GfxGraphicDevice* Get()
	{
		return (GfxGraphicDevice*)0x02ACE6B0;
	}
};
