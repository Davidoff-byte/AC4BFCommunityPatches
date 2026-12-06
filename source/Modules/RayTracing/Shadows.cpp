// Ray traced sun shadows, game side. The protocol is described in Shared/Protocol.h (ShadowState).
//
// The game's lighting buffer pass (see ShadowMask.cpp) writes o0.xyz = ambient * AO and o0.w = sun visibility,
// min(cascade shadow * cloud shadow, particle shadow), read by the sun light pass as t13. Right after it, on the same
// render thread context, two fullscreen passes run (Shaders/Shadows.hlsl):
// - the prepass converts the game's depth (t2) and normals (t1) of the main view into the worker's shared input
// - the composite rewrites o0.w with the worker's newest finished visibility in place of the cascade term
// Every D3D11 state the passes touch is saved and restored, the game's state cache never notices them.
//
// View depth is g_ReverseProjectionParams.w / (depth + .z) (the lighting pass' own reconstruction), read from the
// pixel shader $Globals shadow (OglESState+3344, offset 320). The camera is the vertex shader camera of the lighting
// pass, oriented with the engine camera like the draw list camera.
//
// Only the main view is processed: RenderSunLight also runs for the reflection view, at a smaller size.

#include "Shadows.h"
#include "Bridge.h"
#include "Capture.h"
#include "ShadowMask.h"

#include <AC4/Camera2.h>
#include <CommunityPatches/Module.h>
#include <Windows.h>
#include <d3d11_4.h>
#include <dxgi1_2.h>

#include <algorithm>
#include <atomic>
#include <cfloat>
#include <cmath>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include "ShadowsVS.h"
#include "ShadowsPrepassPS.h"
#include "ShadowsCompositePS.h"

namespace
{
	constexpr uint32_t StatePixelTextures = 352;
	constexpr uint32_t StatePSGlobals = 3344;
	constexpr uint32_t GlobalsReverseProjection = 320;
	constexpr uint32_t NormalsSlot = 1;
	constexpr uint32_t DepthSlot = 2;
	constexpr uint32_t CloudSlot = 6;
	constexpr uint32_t ParticleSlot = 7;
	constexpr uint32_t ShadowConstantsSlot = 1;
	constexpr uint64_t MaxCompositeAge = 60;
	volatile bool Freeze = false;
	volatile bool SameFrame = true;
	void (*SceneCallback)(uint64_t frame) = nullptr;
	constexpr int64_t SameFrameTimeoutUs = 8000;
	std::atomic<uint32_t> SameFrameCount = 0;
	std::atomic<uint32_t> LateCount = 0;
	volatile bool ShowRejected = false;
	constexpr uint32_t LightProjOffset = 256;

	struct SharedTexture
	{
		ID3D11Texture2D* Texture = nullptr;
		ID3D11ShaderResourceView* Srv = nullptr;
		ID3D11RenderTargetView* Rtv = nullptr;
		HANDLE Handle = nullptr;

		void Release()
		{
			if (Rtv) Rtv->Release();
			if (Srv) Srv->Release();
			if (Texture) Texture->Release();
			if (Handle) CloseHandle(Handle);
			*this = {};
		}
	};

	struct
	{
		std::mutex Mutex;
		ID3D11Device* Device = nullptr;
		const char* Problem = nullptr;
		// What the last main view frame was missing
		const char* Waiting = nullptr;
		bool Failed = false;

		ID3D11VertexShader* VertexShader = nullptr;
		ID3D11PixelShader* PrepassShader = nullptr;
		ID3D11PixelShader* CompositeShader = nullptr;
		ID3D11Buffer* PrepassConstants = nullptr;
		ID3D11Buffer* CompositeConstants = nullptr;
		ID3D11BlendState* AlphaWrite = nullptr;
		ID3D11BlendState* AlphaMin = nullptr;
		ID3D11DepthStencilState* NoDepth = nullptr;
		ID3D11RasterizerState* Rasterizer = nullptr;
		ID3D11Fence* Fence = nullptr;
		HANDLE FenceHandle = nullptr;
		ID3D11Fence* WorkerFence = nullptr;
		HANDLE WorkerFenceHandle = nullptr;
		// Wakes the worker's trace thread on every publish
		HANDLE ShadowEvent = nullptr;

		uint32_t Width = 0;
		uint32_t Height = 0;
		uint32_t Generation = 0;
		uint32_t MaxWidth = 0;
		SharedTexture Depth[rt::ShadowSlots];
		SharedTexture Visibility[rt::ShadowSlots];
		// The newest finished frame's visibility and depth, copied out of the shared slots while they can't be
		// rewritten (less than ShadowSlots frames old): the composite uses them however old they get, so a worker
		// that falls behind never lets the game's own shadows through (that was the flicker on the rocks)
		SharedTexture LatestVisibility;
		SharedTexture LatestDepth;
		uint64_t LatestFrame = 0;
		rt::ShadowCamera LatestCamera = {};
		// The camera each slot was written with: the composite reprojects the visibility of frame Done with
		// SlotCameras[Done % ShadowSlots], which isn't rewritten before frame Done + ShadowSlots
		rt::ShadowCamera SlotCameras[rt::ShadowSlots];
		std::unordered_map<ID3D11Resource*, ID3D11RenderTargetView*> MaskViews;

		// The frame whose slot waits for Present to signal the fence and publish it
		uint64_t PendingFrame = 0;
		uint64_t ProcessedFrame = 0;

		// Copies of the game's light projection (ShadowConstscb), read back a few frames later
		ID3D11Buffer* SunStaging[rt::ShadowSlots] = {};
		uint64_t SunStagingFrame[rt::ShadowSlots] = {};
		uint64_t SunFrame = 0;
		float Sun[4] = {};
		float LightZRow[4] = {};
	} S;

	volatile LONG CurrentMode = (LONG)Shadows::Mode::Off;
	uint32_t Flags = rt::ShadowBackfaces;
	float NormalBias = 0.05f;
	float DepthBias = 0.0005f;
	uint32_t Rays = 4;
	float SunRadius = 0.0087f;

	std::atomic<uint64_t> RenderFrame = 1;
	volatile LONG LogRequested = 0;

	std::mutex FallbackMutex;
	rt::ShadowCamera FallbackCamera = {};
	bool FallbackValid = false;
	const char* volatile CameraSource = "";
	std::atomic<float> ShaderCameraError = 0.0f;
	constexpr uint32_t GlobalsEyePosition = 640;
	// GfxView: the world to view matrix RenderSunLight inverts
	constexpr uint32_t ViewMatrix = 704;
	constexpr uint32_t GlobalsViewportScaleOffset = 288;
	std::atomic<uint32_t> Composited = 0;
	std::atomic<uint32_t> Skipped = 0;

	struct PrepassConstants
	{
		float ReverseProjection[2];
		float Padding[2];
	};

	struct CompositeConstants
	{
		rt::ShadowCamera Current;
		rt::ShadowCamera Traced;
		float Size[2];
		uint32_t Mode;
		// Bit 0: the game's lighting pass uses the cloud shadow (t6), bit 1: the particle shadow (t7)
		uint32_t Inputs;
		// g_ReverseProjectionParams.zw, the composite reads the game's depth itself
		float ReverseProjection[2];
		float Padding2[2];
	};

	void Fail(const char* problem)
	{
		if (!S.Failed)
		{
			cp::LogError("Ray tracing: shadows disabled, %s", problem);
		}

		S.Failed = true;
		S.Problem = problem;
	}

	bool CreatePipeline(ID3D11Device* device)
	{
		if (FAILED(device->CreateVertexShader(ShadowsVS, sizeof(ShadowsVS), nullptr, &S.VertexShader)) ||
			FAILED(device->CreatePixelShader(ShadowsPrepassPS, sizeof(ShadowsPrepassPS), nullptr, &S.PrepassShader)) ||
			FAILED(device->CreatePixelShader(ShadowsCompositePS, sizeof(ShadowsCompositePS), nullptr, &S.CompositeShader)))
		{
			return false;
		}

		D3D11_BUFFER_DESC bufferDesc = {};
		bufferDesc.Usage = D3D11_USAGE_DYNAMIC;
		bufferDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
		bufferDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
		bufferDesc.ByteWidth = (sizeof(PrepassConstants) + 15) & ~15u;

		if (FAILED(device->CreateBuffer(&bufferDesc, nullptr, &S.PrepassConstants)))
		{
			return false;
		}

		bufferDesc.ByteWidth = (sizeof(CompositeConstants) + 15) & ~15u;

		if (FAILED(device->CreateBuffer(&bufferDesc, nullptr, &S.CompositeConstants)))
		{
			return false;
		}

		D3D11_BLEND_DESC blendDesc = {};
		blendDesc.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALPHA;

		if (FAILED(device->CreateBlendState(&blendDesc, &S.AlphaWrite)))
		{
			return false;
		}

		D3D11_RENDER_TARGET_BLEND_DESC& target = blendDesc.RenderTarget[0];
		target.BlendEnable = TRUE;
		target.SrcBlend = D3D11_BLEND_ONE;
		target.DestBlend = D3D11_BLEND_ONE;
		target.BlendOp = D3D11_BLEND_OP_ADD;
		target.SrcBlendAlpha = D3D11_BLEND_ONE;
		target.DestBlendAlpha = D3D11_BLEND_ONE;
		target.BlendOpAlpha = D3D11_BLEND_OP_MIN;

		if (FAILED(device->CreateBlendState(&blendDesc, &S.AlphaMin)))
		{
			return false;
		}

		D3D11_DEPTH_STENCIL_DESC depthDesc = {};

		if (FAILED(device->CreateDepthStencilState(&depthDesc, &S.NoDepth)))
		{
			return false;
		}

		D3D11_RASTERIZER_DESC rasterizerDesc = {};
		rasterizerDesc.FillMode = D3D11_FILL_SOLID;
		rasterizerDesc.CullMode = D3D11_CULL_NONE;
		rasterizerDesc.DepthClipEnable = TRUE;

		if (FAILED(device->CreateRasterizerState(&rasterizerDesc, &S.Rasterizer)))
		{
			return false;
		}

		ID3D11Device5* device5 = nullptr;

		if (FAILED(device->QueryInterface(__uuidof(ID3D11Device5), reinterpret_cast<void**>(&device5))))
		{
			return false;
		}

		HRESULT result = device5->CreateFence(0, D3D11_FENCE_FLAG_SHARED, __uuidof(ID3D11Fence), reinterpret_cast<void**>(&S.Fence));
		HRESULT workerResult = device5->CreateFence(0, D3D11_FENCE_FLAG_SHARED, __uuidof(ID3D11Fence), reinterpret_cast<void**>(&S.WorkerFence));
		device5->Release();
		wchar_t name[128];
		wchar_t workerName[128];
		rt::MakeName(name, std::size(name), rt::ShadowFenceName, GetCurrentProcessId());
		rt::MakeName(workerName, std::size(workerName), rt::WorkerFenceName, GetCurrentProcessId());

		// Created with the other channels, before the worker started
		S.ShadowEvent = Bridge::GetShadowEvent();

		return S.ShadowEvent && SUCCEEDED(result) && SUCCEEDED(workerResult) && SUCCEEDED(S.Fence->CreateSharedHandle(nullptr, GENERIC_ALL, name, &S.FenceHandle)) &&
			SUCCEEDED(S.WorkerFence->CreateSharedHandle(nullptr, GENERIC_ALL, workerName, &S.WorkerFenceHandle));
	}

	bool CreateShared(ID3D11Device* device, DXGI_FORMAT format, UINT bind, const wchar_t* baseName, uint32_t slot, SharedTexture& texture)
	{
		D3D11_TEXTURE2D_DESC desc = {};
		desc.Width = S.Width;
		desc.Height = S.Height;
		desc.MipLevels = 1;
		desc.ArraySize = 1;
		desc.Format = format;
		desc.SampleDesc.Count = 1;
		desc.Usage = D3D11_USAGE_DEFAULT;
		desc.BindFlags = bind;
		desc.MiscFlags = D3D11_RESOURCE_MISC_SHARED | D3D11_RESOURCE_MISC_SHARED_NTHANDLE;

		if (FAILED(device->CreateTexture2D(&desc, nullptr, &texture.Texture)))
		{
			return false;
		}

		IDXGIResource1* resource = nullptr;
		wchar_t name[128];
		rt::MakeShadowName(name, std::size(name), baseName, slot, S.Generation, GetCurrentProcessId());

		if (FAILED(texture.Texture->QueryInterface(__uuidof(IDXGIResource1), reinterpret_cast<void**>(&resource))))
		{
			return false;
		}

		HRESULT result = resource->CreateSharedHandle(nullptr, DXGI_SHARED_RESOURCE_READ | DXGI_SHARED_RESOURCE_WRITE, name, &texture.Handle);
		resource->Release();

		if (FAILED(result) || FAILED(device->CreateShaderResourceView(texture.Texture, nullptr, &texture.Srv)))
		{
			return false;
		}

		return !(bind & D3D11_BIND_RENDER_TARGET) || SUCCEEDED(device->CreateRenderTargetView(texture.Texture, nullptr, &texture.Rtv));
	}

	bool CreatePrivate(ID3D11Device* device, DXGI_FORMAT format, SharedTexture& texture)
	{
		D3D11_TEXTURE2D_DESC desc = {};
		desc.Width = S.Width;
		desc.Height = S.Height;
		desc.MipLevels = 1;
		desc.ArraySize = 1;
		desc.Format = format;
		desc.SampleDesc.Count = 1;
		desc.Usage = D3D11_USAGE_DEFAULT;
		desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

		return SUCCEEDED(device->CreateTexture2D(&desc, nullptr, &texture.Texture)) &&
			SUCCEEDED(device->CreateShaderResourceView(texture.Texture, nullptr, &texture.Srv));
	}

	bool EnsureTextures(ID3D11Device* device, uint32_t width, uint32_t height, rt::FrameHeader* header)
	{
		if (S.Width == width && S.Height == height && S.Depth[0].Texture)
		{
			return true;
		}

		for (uint32_t i = 0; i < rt::ShadowSlots; i++)
		{
			S.Depth[i].Release();
			S.Visibility[i].Release();
		}

		S.LatestVisibility.Release();
		S.LatestDepth.Release();
		S.LatestFrame = 0;

		S.Width = width;
		S.Height = height;
		S.Generation++;

		for (uint32_t i = 0; i < rt::ShadowSlots; i++)
		{
			if (!CreateShared(device, DXGI_FORMAT_R16G16B16A16_UINT, D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET, rt::ShadowDepthName, i, S.Depth[i]) ||
				!CreateShared(device, DXGI_FORMAT_R8_UNORM, D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS, rt::ShadowVisibilityName, i, S.Visibility[i]))
			{
				return false;
			}
		}

		rt::ShadowState& shadows = header->Shadows;

		for (rt::ShadowSlot& slot : shadows.Slots)
		{
			InterlockedExchange64(reinterpret_cast<volatile LONG64*>(&slot.Frame), 0);
		}

		shadows.Width = width;
		shadows.Height = height;
		MemoryBarrier();
		shadows.Generation = S.Generation;

		if (!CreatePrivate(device, DXGI_FORMAT_R8_UNORM, S.LatestVisibility) || !CreatePrivate(device, DXGI_FORMAT_R16G16B16A16_UINT, S.LatestDepth))
		{
			return false;
		}

		cp::Log("Ray tracing: shadow textures %ux%u (generation %u)", width, height, S.Generation);

		return true;
	}

	ID3D11RenderTargetView* GetMaskView(ID3D11Device* device, ID3D11ShaderResourceView* srv, ID3D11Texture2D* texture)
	{
		auto it = S.MaskViews.find(texture);

		if (it != S.MaskViews.end())
		{
			return it->second;
		}

		D3D11_SHADER_RESOURCE_VIEW_DESC viewDesc = {};
		srv->GetDesc(&viewDesc);
		D3D11_RENDER_TARGET_VIEW_DESC rtvDesc = {};
		rtvDesc.Format = viewDesc.Format;
		rtvDesc.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
		ID3D11RenderTargetView* rtv = nullptr;
		device->CreateRenderTargetView(texture, &rtvDesc, &rtv);

		// Keeps the texture alive, the game only recreates it when the resolution changes
		texture->AddRef();
		S.MaskViews[texture] = rtv;

		return rtv;
	}

	// The D3D11 state the passes change, restored afterwards
	struct SavedState
	{
		ID3D11RenderTargetView* RenderTargets[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT] = {};
		ID3D11DepthStencilView* DepthStencil = nullptr;
		ID3D11BlendState* Blend = nullptr;
		float BlendFactor[4] = {};
		UINT SampleMask = 0;
		ID3D11DepthStencilState* DepthState = nullptr;
		UINT StencilRef = 0;
		ID3D11RasterizerState* Rasterizer = nullptr;
		D3D11_VIEWPORT Viewports[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE] = {};
		UINT ViewportCount = D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE;
		ID3D11InputLayout* Layout = nullptr;
		D3D11_PRIMITIVE_TOPOLOGY Topology = D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED;
		ID3D11VertexShader* VertexShader = nullptr;
		ID3D11GeometryShader* GeometryShader = nullptr;
		ID3D11HullShader* HullShader = nullptr;
		ID3D11DomainShader* DomainShader = nullptr;
		ID3D11PixelShader* PixelShader = nullptr;
		ID3D11ShaderResourceView* Textures[3] = {};
		ID3D11Buffer* Constants = nullptr;

		void Save(ID3D11DeviceContext* context)
		{
			context->OMGetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, RenderTargets, &DepthStencil);
			context->OMGetBlendState(&Blend, BlendFactor, &SampleMask);
			context->OMGetDepthStencilState(&DepthState, &StencilRef);
			context->RSGetState(&Rasterizer);
			context->RSGetViewports(&ViewportCount, Viewports);
			context->IAGetInputLayout(&Layout);
			context->IAGetPrimitiveTopology(&Topology);
			context->VSGetShader(&VertexShader, nullptr, nullptr);
			context->GSGetShader(&GeometryShader, nullptr, nullptr);
			context->HSGetShader(&HullShader, nullptr, nullptr);
			context->DSGetShader(&DomainShader, nullptr, nullptr);
			context->PSGetShader(&PixelShader, nullptr, nullptr);
			context->PSGetShaderResources(0, 3, Textures);
			context->PSGetConstantBuffers(0, 1, &Constants);
		}

		void Restore(ID3D11DeviceContext* context)
		{
			context->OMSetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, RenderTargets, DepthStencil);
			context->OMSetBlendState(Blend, BlendFactor, SampleMask);
			context->OMSetDepthStencilState(DepthState, StencilRef);
			context->RSSetState(Rasterizer);
			context->RSSetViewports(ViewportCount, Viewports);
			context->IASetInputLayout(Layout);
			context->IASetPrimitiveTopology(Topology);
			context->VSSetShader(VertexShader, nullptr, 0);
			context->GSSetShader(GeometryShader, nullptr, 0);
			context->HSSetShader(HullShader, nullptr, 0);
			context->DSSetShader(DomainShader, nullptr, 0);
			context->PSSetShader(PixelShader, nullptr, 0);
			context->PSSetShaderResources(0, 3, Textures);
			context->PSSetConstantBuffers(0, 1, &Constants);

			for (ID3D11RenderTargetView* view : RenderTargets)
			{
				if (view) view->Release();
			}

			IUnknown* objects[] = { DepthStencil, Blend, DepthState, Rasterizer, Layout, VertexShader, GeometryShader, HullShader, DomainShader, PixelShader,
				Textures[0], Textures[1], Textures[2], Constants };

			for (IUnknown* object : objects)
			{
				if (object) object->Release();
			}
		}
	};

	template <typename T>
	bool WriteConstants(ID3D11DeviceContext* context, ID3D11Buffer* buffer, const T& constants)
	{
		D3D11_MAPPED_SUBRESOURCE mapped;

		if (FAILED(context->Map(buffer, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped)))
		{
			return false;
		}

		memcpy(mapped.pData, &constants, sizeof(constants));
		context->Unmap(buffer, 0);

		return true;
	}

	// The lighting pass' vertex shader camera, oriented like the draw list camera: the shader axes are the basis of a
	// camera looking down -Z, flipped when they face away from the engine camera
	bool GetShaderCamera(const uint8_t* state, rt::ShadowCamera& camera)
	{
		Capture::Camera shaderCamera;

		if (!Capture::ReadCamera(state, shaderCamera))
		{
			return false;
		}

		HookMath::Vector4 direction = {};

		if (!Camera2::GetCurrentCamera())
		{
			return false;
		}

		Camera2::GetViewDir(&direction);
		float facing = shaderCamera.Forward[0] * direction.x + shaderCamera.Forward[1] * direction.y + shaderCamera.Forward[2] * direction.z;
		float sign = facing < 0.0f ? -1.0f : 1.0f;

		for (int i = 0; i < 4; i++)
		{
			camera.Right[i] = shaderCamera.Right[i] * sign;
			camera.Up[i] = shaderCamera.Up[i] * sign;
			camera.Forward[i] = shaderCamera.Forward[i] * sign;
			camera.Eye[i] = shaderCamera.Eye[i];
		}

		return true;
	}

	float Length(const float v[3])
	{
		return std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
	}

	// The camera of the GfxView being lit, from its world to view matrix. The lighting pass' shader camera fields aren't
	// used by its vertex shader, so they hold whatever an earlier draw left (often another frame's camera, which made
	// the shadows slide while turning). The matrix layout (rows or columns) is picked by which eye matches the
	// lighting pixel shader's g_EyePosition. Axes as in the shader camera: Forward = view direction, Right and Up
	// scaled by the tangents of the half field of view (g_ReverseProjectionParams.xy), Right = Forward x Up.
	bool GetViewCamera(const uint8_t* state, const uint8_t* view, rt::ShadowCamera& camera)
	{
		if (!view || !Camera2::GetCurrentCamera())
		{
			return false;
		}

		const float* matrix = reinterpret_cast<const float*>(view + ViewMatrix);
		const float* shaderEye = reinterpret_cast<const float*>(state + StatePSGlobals + GlobalsEyePosition);
		const float* reverse = reinterpret_cast<const float*>(state + StatePSGlobals + GlobalsReverseProjection);
		float bestDistance = FLT_MAX;
		float axes[3][3] = {};
		float eye[3] = {};

		for (int layout = 0; layout < 2; layout++)
		{
			float candidate[3][3];
			float translation[3];

			for (int i = 0; i < 3; i++)
			{
				for (int j = 0; j < 3; j++)
				{
					candidate[i][j] = layout == 0 ? matrix[i * 4 + j] : matrix[j * 4 + i];
				}

				translation[i] = layout == 0 ? matrix[i * 4 + 3] : matrix[12 + i];
			}

			float candidateEye[3];
			float distance = 0.0f;

			for (int j = 0; j < 3; j++)
			{
				candidateEye[j] = -(candidate[0][j] * translation[0] + candidate[1][j] * translation[1] + candidate[2][j] * translation[2]);
				distance += (candidateEye[j] - shaderEye[j]) * (candidateEye[j] - shaderEye[j]);
			}

			if (distance < bestDistance)
			{
				bestDistance = distance;
				memcpy(axes, candidate, sizeof(axes));
				memcpy(eye, candidateEye, sizeof(eye));
			}
		}

		float forwardLength = Length(axes[2]);
		float upLength = Length(axes[1]);

		if (!(bestDistance < 0.25f) || !(forwardLength > 1e-6f) || !(upLength > 1e-6f) || !(std::fabs(reverse[0]) > 1e-6f) || !(std::fabs(reverse[1]) > 1e-6f))
		{
			return false;
		}

		HookMath::Vector4 direction = {};
		Camera2::GetViewDir(&direction);
		float forward[3];
		float up[3];

		for (int i = 0; i < 3; i++)
		{
			forward[i] = axes[2][i] / forwardLength;
			up[i] = axes[1][i] / upLength;
		}

		float forwardSign = forward[0] * direction.x + forward[1] * direction.y + forward[2] * direction.z < 0.0f ? -1.0f : 1.0f;
		float upSign = up[2] < 0.0f ? -1.0f : 1.0f;

		for (int i = 0; i < 3; i++)
		{
			forward[i] *= forwardSign;
			up[i] *= upSign;
		}

		float right[3] = { forward[1] * up[2] - forward[2] * up[1], forward[2] * up[0] - forward[0] * up[2], forward[0] * up[1] - forward[1] * up[0] };
		float rightLength = Length(right);

		if (!(rightLength > 0.9f))
		{
			return false;
		}

		for (int i = 0; i < 3; i++)
		{
			camera.Right[i] = right[i] / rightLength * std::fabs(reverse[0]);
			camera.Up[i] = up[i] * std::fabs(reverse[1]);
			camera.Forward[i] = forward[i];
			camera.Eye[i] = eye[i];
		}

		camera.Right[3] = camera.Up[3] = camera.Forward[3] = 0.0f;
		camera.Eye[3] = 1.0f;

		return true;
	}

	bool GetCamera(const uint8_t* state, const uint8_t* view, rt::ShadowCamera& camera)
	{
		rt::ShadowCamera shaderCamera;
		bool shaderValid = GetShaderCamera(state, shaderCamera);

		if (GetViewCamera(state, view, camera))
		{
			CameraSource = "view";

			if (shaderValid)
			{
				float length = Length(shaderCamera.Forward);
				float cosine = length > 1e-6f ? (shaderCamera.Forward[0] * camera.Forward[0] + shaderCamera.Forward[1] * camera.Forward[1] +
					shaderCamera.Forward[2] * camera.Forward[2]) / length : -1.0f;
				float degrees = std::acos(std::clamp(cosine, -1.0f, 1.0f)) * 57.29578f;

				if (degrees > ShaderCameraError.load())
				{
					ShaderCameraError = degrees;
				}
			}

			return true;
		}

		if (shaderValid)
		{
			CameraSource = "shader";
			camera = shaderCamera;

			return true;
		}

		// The draw list camera of the last frame
		std::lock_guard lock(FallbackMutex);
		camera = FallbackCamera;
		CameraSource = "draw list";

		return FallbackValid;
	}

	// The sun of the game's own cascades: the lighting pass projects into the shadow atlas with
	// g_Shadows.m_WorldToLightProj (ShadowConstscb, PS b1, offset 256), an orthographic projection whose z row is the
	// light direction. g_SunDirection isn't used: no vertex shader uses it, and the values at its offsets are other
	// layouts' leftovers. The constants are copied to staging buffers and read back once the GPU is past them.
	void UpdateSun(ID3D11Device* device, ID3D11DeviceContext* context, uint64_t frame)
	{
		for (uint32_t i = 0; i < rt::ShadowSlots; i++)
		{
			D3D11_MAPPED_SUBRESOURCE mapped;

			if (!S.SunStagingFrame[i] || S.SunStagingFrame[i] <= S.SunFrame ||
				FAILED(context->Map(S.SunStaging[i], 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &mapped)))
			{
				continue;
			}

			const float* row = static_cast<const float*>(mapped.pData) + 8;
			float length = std::sqrt(row[0] * row[0] + row[1] * row[1] + row[2] * row[2]);

			if (length > 1e-12f && std::isfinite(length))
			{
				// Flipped to point above the horizon
				float sign = row[2] < 0.0f ? -1.0f : 1.0f;

				for (int j = 0; j < 3; j++)
				{
					S.Sun[j] = row[j] * sign / length;
				}

				S.Sun[3] = 0.0f;
				memcpy(S.LightZRow, row, sizeof(S.LightZRow));
				S.SunFrame = S.SunStagingFrame[i];
			}

			context->Unmap(S.SunStaging[i], 0);
		}

		ID3D11Buffer* constants = nullptr;
		context->PSGetConstantBuffers(ShadowConstantsSlot, 1, &constants);

		if (!constants)
		{
			return;
		}

		D3D11_BUFFER_DESC desc = {};
		constants->GetDesc(&desc);
		uint32_t index = (uint32_t)(frame % rt::ShadowSlots);

		if (desc.ByteWidth >= LightProjOffset + 64 && !S.SunStaging[index])
		{
			D3D11_BUFFER_DESC stagingDesc = {};
			stagingDesc.ByteWidth = 64;
			stagingDesc.Usage = D3D11_USAGE_STAGING;
			stagingDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
			device->CreateBuffer(&stagingDesc, nullptr, &S.SunStaging[index]);
		}

		if (desc.ByteWidth >= LightProjOffset + 64 && S.SunStaging[index])
		{
			D3D11_BOX box = { LightProjOffset, 0, 0, LightProjOffset + 64, 1, 1 };
			context->CopySubresourceRegion(S.SunStaging[index], 0, 0, 0, 0, constants, 0, &box);
			S.SunStagingFrame[index] = frame;
		}

		constants->Release();
	}

	// Unit vector toward the sun, false until the first read back
	bool GetSun(float sun[4])
	{
		memcpy(sun, S.Sun, sizeof(S.Sun));

		return S.SunFrame != 0;
	}
}

namespace
{
	// ---- Game side flicker probe (Save view): for ProbeFrames frames, reads back the module's copy of the traced
	// visibility and the lighting buffer's alpha after the composite, and records which pixels ever differ from the
	// first frame. Stalls the game for that time, it's only a diagnostic.

	constexpr int ProbeFrames = 30;
	volatile LONG ProbeRequested = 0;

	struct
	{
		int Remaining = 0;
		ID3D11Texture2D* VisibilityStaging = nullptr;
		ID3D11Texture2D* MaskStaging = nullptr;
		std::vector<uint8_t> FirstVisibility;
		std::vector<uint8_t> FirstAlpha;
		std::vector<uint8_t> Changed;
		uint32_t Width = 0;
		uint32_t Height = 0;
	} Probe;

	ID3D11Texture2D* CreateStaging(ID3D11Device* device, ID3D11Texture2D* source)
	{
		D3D11_TEXTURE2D_DESC desc = {};
		source->GetDesc(&desc);
		desc.Usage = D3D11_USAGE_STAGING;
		desc.BindFlags = 0;
		desc.MiscFlags = 0;
		desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
		ID3D11Texture2D* staging = nullptr;
		device->CreateTexture2D(&desc, nullptr, &staging);

		return staging;
	}

	// One channel of a texture, as bytes
	bool ReadChannel(ID3D11DeviceContext* context, ID3D11Texture2D* staging, uint32_t bytesPerPixel, uint32_t channel, std::vector<uint8_t>& output)
	{
		D3D11_MAPPED_SUBRESOURCE mapped;

		if (FAILED(context->Map(staging, 0, D3D11_MAP_READ, 0, &mapped)))
		{
			return false;
		}

		output.resize((size_t)Probe.Width * Probe.Height);

		for (uint32_t y = 0; y < Probe.Height; y++)
		{
			const uint8_t* row = static_cast<const uint8_t*>(mapped.pData) + (size_t)mapped.RowPitch * y;

			for (uint32_t x = 0; x < Probe.Width; x++)
			{
				output[(size_t)y * Probe.Width + x] = row[x * bytesPerPixel + channel];
			}
		}

		context->Unmap(staging, 0);

		return true;
	}

	void WriteProbeImage(const std::vector<uint8_t>& visibility)
	{
		std::wstring path = (cp::GetDirectory() / L"RayTracingShadow_GameSide.bmp").wstring();
		FILE* file = _wfopen(path.c_str(), L"wb");

		if (!file)
		{
			return;
		}

		uint32_t stride = (Probe.Width * 3 + 3) & ~3u;
		uint32_t size = stride * Probe.Height;
		uint8_t header[54] = { 'B', 'M' };
		*reinterpret_cast<uint32_t*>(header + 2) = 54 + size;
		*reinterpret_cast<uint32_t*>(header + 10) = 54;
		*reinterpret_cast<uint32_t*>(header + 14) = 40;
		*reinterpret_cast<int32_t*>(header + 18) = (int32_t)Probe.Width;
		*reinterpret_cast<int32_t*>(header + 22) = (int32_t)Probe.Height;
		*reinterpret_cast<uint16_t*>(header + 26) = 1;
		*reinterpret_cast<uint16_t*>(header + 28) = 24;
		*reinterpret_cast<uint32_t*>(header + 34) = size;
		fwrite(header, 1, sizeof(header), file);
		std::vector<uint8_t> row(stride);

		for (int y = (int)Probe.Height - 1; y >= 0; y--)
		{
			for (uint32_t x = 0; x < Probe.Width; x++)
			{
				size_t i = (size_t)y * Probe.Width + x;
				uint8_t grey = (uint8_t)(visibility[i] / 3 + 40);
				// BGR: red = the copied visibility changed, yellow = only the lighting buffer alpha changed
				uint8_t* pixel = &row[x * 3];
				pixel[0] = Probe.Changed[i] ? 0 : grey;
				pixel[1] = Probe.Changed[i] == 2 ? 255 : Probe.Changed[i] ? 0 : grey;
				pixel[2] = Probe.Changed[i] ? 255 : grey;
			}

			fwrite(row.data(), 1, stride, file);
		}

		fclose(file);
		cp::Log("Ray tracing: game side probe written to %ls", path.c_str());
	}

	void RunProbe(ID3D11Device* device, ID3D11DeviceContext* context, ID3D11Texture2D* latestVisibility, ID3D11Texture2D* mask, uint64_t latestFrame)
	{
		if (InterlockedExchange(&ProbeRequested, 0))
		{
			if (Probe.VisibilityStaging) Probe.VisibilityStaging->Release();
			if (Probe.MaskStaging) Probe.MaskStaging->Release();
			Probe.VisibilityStaging = CreateStaging(device, latestVisibility);
			Probe.MaskStaging = CreateStaging(device, mask);
			D3D11_TEXTURE2D_DESC desc = {};
			latestVisibility->GetDesc(&desc);
			Probe.Width = desc.Width;
			Probe.Height = desc.Height;
			Probe.Remaining = Probe.VisibilityStaging && Probe.MaskStaging ? ProbeFrames : 0;
			Probe.FirstVisibility.clear();
			Probe.Changed.assign((size_t)Probe.Width * Probe.Height, 0);
		}

		if (Probe.Remaining <= 0)
		{
			return;
		}

		D3D11_TEXTURE2D_DESC maskDesc = {};
		mask->GetDesc(&maskDesc);

		// RGBA8 lighting buffer only
		if (maskDesc.Width != Probe.Width || maskDesc.Height != Probe.Height || maskDesc.SampleDesc.Count != 1 ||
			(maskDesc.Format != DXGI_FORMAT_R8G8B8A8_UNORM && maskDesc.Format != DXGI_FORMAT_R8G8B8A8_TYPELESS))
		{
			cp::Log("Ray tracing: game side probe skipped, lighting buffer format %u", maskDesc.Format);
			Probe.Remaining = 0;

			return;
		}

		context->CopyResource(Probe.VisibilityStaging, latestVisibility);
		context->CopyResource(Probe.MaskStaging, mask);
		std::vector<uint8_t> visibility;
		std::vector<uint8_t> alpha;

		if (!ReadChannel(context, Probe.VisibilityStaging, 1, 0, visibility) || !ReadChannel(context, Probe.MaskStaging, 4, 3, alpha))
		{
			Probe.Remaining = 0;

			return;
		}

		if (Probe.FirstVisibility.empty())
		{
			Probe.FirstVisibility = visibility;
			Probe.FirstAlpha = alpha;
		}

		uint32_t visibilityChanged = 0;
		uint32_t alphaChanged = 0;

		for (size_t i = 0; i < visibility.size(); i++)
		{
			bool visibilityDiffers = visibility[i] != Probe.FirstVisibility[i];
			bool alphaDiffers = std::abs((int)alpha[i] - (int)Probe.FirstAlpha[i]) > 8;
			visibilityChanged += visibilityDiffers;
			alphaChanged += alphaDiffers;
			Probe.Changed[i] = visibilityDiffers ? 1 : alphaDiffers && !Probe.Changed[i] ? 2 : Probe.Changed[i];
		}

		cp::Log("Ray tracing: game side probe, traced frame %llu: %u visibility pixels and %u lighting buffer alpha pixels differ from the first",
			(unsigned long long)latestFrame, visibilityChanged, alphaChanged);

		if (--Probe.Remaining == 0)
		{
			WriteProbeImage(Probe.FirstVisibility);
		}
	}
}

namespace Shadows
{
	void SetMode(Mode mode)
	{
		CurrentMode = (LONG)mode;
	}

	void RequestLog()
	{
		LogRequested = 1;
		ProbeRequested = 1;
	}

	void SetFallbackCamera(const float right[4], const float up[4], const float forward[4], const float eye[4])
	{
		std::lock_guard lock(FallbackMutex);
		memcpy(FallbackCamera.Right, right, sizeof(FallbackCamera.Right));
		memcpy(FallbackCamera.Up, up, sizeof(FallbackCamera.Up));
		memcpy(FallbackCamera.Forward, forward, sizeof(FallbackCamera.Forward));
		memcpy(FallbackCamera.Eye, eye, sizeof(FallbackCamera.Eye));
		FallbackValid = true;
	}

	void SetSameFrame(bool sameFrame)
	{
		SameFrame = sameFrame;
	}

	void SetSceneCallback(void (*callback)(uint64_t frame))
	{
		SceneCallback = callback;
	}

	void SetDebug(bool freeze, bool showRejected)
	{
		Freeze = freeze;
		ShowRejected = showRejected;
	}

	void SetFlags(uint32_t flags, float normalBias, float depthBias, uint32_t rays, float sunSize)
	{
		Rays = rays < 1 ? 1 : rays > 64 ? 64 : rays;
		SunRadius = std::tan(sunSize * 0.5f * 0.01745329f);
		Flags = flags;
		NormalBias = normalBias;
		DepthBias = depthBias;
	}

	void OnLightingBuffer(const uint8_t* state, const uint8_t* view, ID3D11DeviceContext* context, ID3D11ShaderResourceView* mask)
	{
		Mode mode = (Mode)CurrentMode;
		rt::FrameHeader* header = Bridge::GetMutableHeader();

		if (mode == Mode::Off || !header || !context || !mask)
		{
			return;
		}

		std::lock_guard lock(S.Mutex);
		uint64_t frame = RenderFrame;

		// Once per frame, and not before the previous frame was presented
		if (S.Failed || S.ProcessedFrame == frame || S.PendingFrame)
		{
			return;
		}

		ID3D11Resource* resource = nullptr;
		mask->GetResource(&resource);
		D3D11_TEXTURE2D_DESC maskDesc = {};
		static_cast<ID3D11Texture2D*>(resource)->GetDesc(&maskDesc);
		ID3D11Texture2D* maskTexture = static_cast<ID3D11Texture2D*>(resource);

		// The reflection view is smaller than the main view
		S.MaxWidth = maskDesc.Width > S.MaxWidth ? maskDesc.Width : S.MaxWidth;

		if (maskDesc.Width < S.MaxWidth)
		{
			resource->Release();

			return;
		}

		S.ProcessedFrame = frame;

		auto* depth = *reinterpret_cast<ID3D11ShaderResourceView* const*>(state + StatePixelTextures + DepthSlot * 4);
		auto* normals = *reinterpret_cast<ID3D11ShaderResourceView* const*>(state + StatePixelTextures + NormalsSlot * 4);
		rt::ShadowCamera camera;
		float sun[4];

		if (!S.Device)
		{
			resource->GetDevice(&S.Device);

			if (!CreatePipeline(S.Device))
			{
				resource->Release();
				Fail("creating the shadow pipeline failed (needs Windows 10 1703 or later)");

				return;
			}
		}

		UpdateSun(S.Device, context, frame);

		const char* waiting = !depth || !normals ? "the depth and normals" : !GetCamera(state, view, camera) ? "the camera" : !GetSun(sun) ? "the sun" : nullptr;
		S.Waiting = waiting;

		if (waiting)
		{
			resource->Release();
			Skipped++;

			return;
		}

		if (!EnsureTextures(S.Device, maskDesc.Width, maskDesc.Height, header))
		{
			resource->Release();
			Fail("creating the shared shadow textures failed");

			return;
		}

		ID3D11RenderTargetView* maskView = GetMaskView(S.Device, mask, maskTexture);
		resource->Release();

		if (!maskView)
		{
			Fail("the lighting buffer can't be rendered to");

			return;
		}

		if (InterlockedExchange(&LogRequested, 0))
		{
			const float* reverse = reinterpret_cast<const float*>(state + StatePSGlobals + GlobalsReverseProjection);
			const float* viewport = reinterpret_cast<const float*>(state + StatePSGlobals + GlobalsViewportScaleOffset);
			cp::Log("Ray tracing: shadow frame %llu, reverse projection %.6f %.6f %.6f %.6f, viewport scale offset %.4f %.4f %.4f %.4f",
				(unsigned long long)frame, reverse[0], reverse[1], reverse[2], reverse[3], viewport[0], viewport[1], viewport[2], viewport[3]);
			float curvature[4] = {};
			float curvatureUp[4] = {};
			bool curvatureValid = Capture::GetEarthCurvature(curvature, curvatureUp);
			cp::Log("  earth curvature%s %g %g %g %g, up %g %g %g %g", curvatureValid ? "" : " (none seen)", curvature[0], curvature[1], curvature[2],
				curvature[3], curvatureUp[0], curvatureUp[1], curvatureUp[2], curvatureUp[3]);
			cp::Log("  light projection z row %g %g %g %g (frame %llu), toward sun %.3f %.3f %.3f", S.LightZRow[0], S.LightZRow[1], S.LightZRow[2],
				S.LightZRow[3], (unsigned long long)S.SunFrame, sun[0], sun[1], sun[2]);
			cp::Log("  camera eye %.2f %.2f %.2f forward %.3f %.3f %.3f right %.3f %.3f %.3f up %.3f %.3f %.3f", camera.Eye[0], camera.Eye[1], camera.Eye[2],
				camera.Forward[0], camera.Forward[1], camera.Forward[2], camera.Right[0], camera.Right[1], camera.Right[2], camera.Up[0], camera.Up[1],
				camera.Up[2]);
			rt::ShadowCamera shaderCamera = {};
			bool shaderValid = GetShaderCamera(state, shaderCamera);
			cp::Log("  camera from the %s; shader camera%s eye %.2f %.2f %.2f forward %.3f %.3f %.3f right %.3f %.3f %.3f up %.3f %.3f %.3f",
				(const char*)CameraSource, shaderValid ? "" : " (invalid)", shaderCamera.Eye[0], shaderCamera.Eye[1], shaderCamera.Eye[2],
				shaderCamera.Forward[0], shaderCamera.Forward[1], shaderCamera.Forward[2], shaderCamera.Right[0], shaderCamera.Right[1],
				shaderCamera.Right[2], shaderCamera.Up[0], shaderCamera.Up[1], shaderCamera.Up[2]);

			if (view)
			{
				const float* m = reinterpret_cast<const float*>(view + ViewMatrix);
				const float* eye = reinterpret_cast<const float*>(state + StatePSGlobals + GlobalsEyePosition);
				cp::Log("  view matrix [%.3f %.3f %.3f %.3f] [%.3f %.3f %.3f %.3f] [%.3f %.3f %.3f %.3f] [%.3f %.3f %.3f %.3f], g_EyePosition %.2f %.2f %.2f",
					m[0], m[1], m[2], m[3], m[4], m[5], m[6], m[7], m[8], m[9], m[10], m[11], m[12], m[13], m[14], m[15], eye[0], eye[1], eye[2]);
			}

			D3D11_SHADER_RESOURCE_VIEW_DESC depthDesc = {};
			D3D11_SHADER_RESOURCE_VIEW_DESC normalsDesc = {};
			depth->GetDesc(&depthDesc);
			normals->GetDesc(&normalsDesc);
			cp::Log("  depth view format %u, normals view format %u, done %llu", depthDesc.Format, normalsDesc.Format, (unsigned long long)header->Shadows.Done);
		}

		rt::ShadowState& shadows = header->Shadows;
		uint32_t slotIndex = (uint32_t)(frame % rt::ShadowSlots);
		rt::ShadowSlot& slot = shadows.Slots[slotIndex];

		// Take the slot back from the worker unless it's tracing it right now
		uint64_t old = (uint64_t)InterlockedExchange64(reinterpret_cast<volatile LONG64*>(&slot.Frame), 0);
		MemoryBarrier();
		bool writeSlot = !(old && shadows.Processing == old);

		uint64_t done = shadows.Done;
		uint32_t doneSlot = (uint32_t)(done % rt::ShadowSlots);
		// A new finished frame: copied while its slot can't be rewritten (the game writes slot frame % ShadowSlots this
		// frame, the worker only frames after done, neither is done's slot while frame - done < ShadowSlots)
		ID3D11DeviceContext4* context4 = nullptr;
		bool canWait = SUCCEEDED(context->QueryInterface(__uuidof(ID3D11DeviceContext4), reinterpret_cast<void**>(&context4)));

		if (!Freeze && canWait && done && shadows.DoneGeneration == S.Generation && done > S.LatestFrame && frame > done && frame - done < rt::ShadowSlots)
		{
			// Already reached (Done is published after the worker's GPU finished), the wait orders the D3D12 writes
			// before the copy for the driver
			context4->Wait(S.WorkerFence, done);
			context->CopyResource(S.LatestVisibility.Texture, S.Visibility[doneSlot].Texture);
			context->CopyResource(S.LatestDepth.Texture, S.Depth[doneSlot].Texture);
			S.LatestFrame = done;
			S.LatestCamera = S.SlotCameras[doneSlot];
		}

		SavedState saved;
		saved.Save(context);

		D3D11_VIEWPORT viewport = { 0.0f, 0.0f, (float)S.Width, (float)S.Height, 0.0f, 1.0f };
		context->RSSetViewports(1, &viewport);
		context->RSSetState(S.Rasterizer);
		context->OMSetDepthStencilState(S.NoDepth, 0);
		context->IASetInputLayout(nullptr);
		context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
		context->VSSetShader(S.VertexShader, nullptr, 0);
		context->GSSetShader(nullptr, nullptr, 0);
		context->HSSetShader(nullptr, nullptr, 0);
		context->DSSetShader(nullptr, nullptr, 0);

		bool sameFrame = SameFrame && !Freeze && canWait && context->GetType() == D3D11_DEVICE_CONTEXT_IMMEDIATE;

		// The frame's scene first, the worker updates it while the prepass runs
		if (writeSlot && sameFrame && SceneCallback)
		{
			SceneCallback(frame);
		}

		if (writeSlot)
		{
			const float* reverseProjection = reinterpret_cast<const float*>(state + StatePSGlobals + GlobalsReverseProjection);
			PrepassConstants constants = { { reverseProjection[2], reverseProjection[3] } };

			if (WriteConstants(context, S.PrepassConstants, constants))
			{
				context->OMSetRenderTargets(1, &S.Depth[slotIndex].Rtv, nullptr);
				context->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFF);
				context->PSSetShader(S.PrepassShader, nullptr, 0);
				context->PSSetConstantBuffers(0, 1, &S.PrepassConstants);
				ID3D11ShaderResourceView* inputs[2] = { depth, normals };
				context->PSSetShaderResources(0, 2, inputs);
				context->Draw(3, 0);

				slot.Camera = camera;
				S.SlotCameras[slotIndex] = camera;
				memcpy(slot.SunDirection, sun, sizeof(slot.SunDirection));

				if (!Capture::GetEarthCurvature(slot.EarthCurvature, slot.EarthCurvatureUp))
				{
					memset(slot.EarthCurvature, 0, sizeof(slot.EarthCurvature));
					memset(slot.EarthCurvatureUp, 0, sizeof(slot.EarthCurvatureUp));
				}
				shadows.Flags = Flags | (Rays << rt::ShadowRaysShift);
				shadows.SunRadius = SunRadius;
				shadows.NormalBias = NormalBias;
				shadows.DepthBias = DepthBias;
				// t = w / (d + z): dt/dd = t^2 / w
				shadows.DepthStep = std::fabs(reverseProjection[3]) > 1e-6f ? 1.0f / (std::fabs(reverseProjection[3]) * 16777216.0f) : 0.0f;
				S.PendingFrame = frame;

				// Same frame: hand the frame over right away and use its own trace, nothing reprojected
				if (sameFrame)
				{
					context4->Signal(S.Fence, frame);
					context->Flush();
					MemoryBarrier();
					InterlockedExchange64(reinterpret_cast<volatile LONG64*>(&slot.Frame), (LONG64)frame);
					S.PendingFrame = 0;
					SetEvent(S.ShadowEvent);

					// The worker submits within a fraction of a millisecond. Only once it did can the game's GPU wait
					// for it, a worker that doesn't answer can't hang the game.
					LARGE_INTEGER start;
					LARGE_INTEGER now;
					LARGE_INTEGER frequency;
					QueryPerformanceCounter(&start);
					QueryPerformanceFrequency(&frequency);
					int64_t timeout = frequency.QuadPart * SameFrameTimeoutUs / 1000000;

					do
					{
						if (shadows.Submitted >= frame)
						{
							break;
						}

						YieldProcessor();
						QueryPerformanceCounter(&now);
					}
					while (now.QuadPart - start.QuadPart < timeout);

					if (shadows.Submitted >= frame)
					{
						context4->Wait(S.WorkerFence, frame);
						context->CopyResource(S.LatestVisibility.Texture, S.Visibility[slotIndex].Texture);
						context->CopyResource(S.LatestDepth.Texture, S.Depth[slotIndex].Texture);
						S.LatestFrame = frame;
						S.LatestCamera = camera;
						SameFrameCount++;
					}
					else
					{
						LateCount++;
					}
				}
			}
		}

		if (context4)
		{
			context4->Release();
		}

		// Older than about a second the reprojection would be mostly wrong, the game's shadows instead
		bool composite = S.LatestFrame && (Freeze || frame - S.LatestFrame < MaxCompositeAge);

		if (composite)
		{
			CompositeConstants constants = {};
			constants.Current = camera;
			constants.Traced = S.LatestCamera;
			constants.Size[0] = (float)S.Width;
			constants.Size[1] = (float)S.Height;
			constants.Mode = (mode == Mode::Combined ? 1u : 0u) | (ShowRejected ? 2u : 0u);
			// The game's shader variant without PhysX effects has no particle shadow, t7 is unbound (reads 0) then
			uint32_t textures = ShadowMask::GetPixelShaderTextures(state);
			auto* pixelTextures = reinterpret_cast<ID3D11ShaderResourceView* const*>(state + StatePixelTextures);
			constants.Inputs = ((textures & (1u << CloudSlot)) && pixelTextures[CloudSlot] ? 1u : 0u) |
				((textures & (1u << ParticleSlot)) && pixelTextures[ParticleSlot] ? 2u : 0u);
			const float* reverseProjection = reinterpret_cast<const float*>(state + StatePSGlobals + GlobalsReverseProjection);
			constants.ReverseProjection[0] = reverseProjection[2];
			constants.ReverseProjection[1] = reverseProjection[3];

			if (WriteConstants(context, S.CompositeConstants, constants))
			{
				// The render target first, it unbinds the prepass target before it's read
				context->OMSetRenderTargets(1, &maskView, nullptr);
				context->OMSetBlendState(mode == Mode::Combined ? S.AlphaMin : S.AlphaWrite, nullptr, 0xFFFFFFFF);
				context->PSSetShader(S.CompositeShader, nullptr, 0);
				context->PSSetConstantBuffers(0, 1, &S.CompositeConstants);
				ID3D11ShaderResourceView* inputs[3] = { S.LatestVisibility.Srv, depth, S.LatestDepth.Srv };
				context->PSSetShaderResources(0, 3, inputs);
				context->Draw(3, 0);
				Composited++;
			}
		}
		else
		{
			Skipped++;
		}

		saved.Restore(context);

		if (composite)
		{
			RunProbe(S.Device, context, S.LatestVisibility.Texture, maskTexture, S.LatestFrame);
		}
	}

	void OnPresent()
	{
		uint64_t frame = RenderFrame;

		{
			std::lock_guard lock(S.Mutex);
			rt::FrameHeader* header = Bridge::GetMutableHeader();

			if (S.PendingFrame && header && S.Device && S.Fence)
			{
				ID3D11DeviceContext* immediate = nullptr;
				S.Device->GetImmediateContext(&immediate);
				ID3D11DeviceContext4* context4 = nullptr;

				if (immediate && SUCCEEDED(immediate->QueryInterface(__uuidof(ID3D11DeviceContext4), reinterpret_cast<void**>(&context4))))
				{
					// Everything the game recorded this frame was executed before Present
					context4->Signal(S.Fence, S.PendingFrame);
					context4->Release();
					MemoryBarrier();
					InterlockedExchange64(reinterpret_cast<volatile LONG64*>(&header->Shadows.Slots[S.PendingFrame % rt::ShadowSlots].Frame),
						(LONG64)S.PendingFrame);
					SetEvent(S.ShadowEvent);
				}

				if (immediate)
				{
					immediate->Release();
				}
			}

			S.PendingFrame = 0;
		}

		RenderFrame = frame + 1;
	}

	Stats GetStats()
	{
		Stats stats = {};
		stats.Frame = RenderFrame;
		const rt::FrameHeader* header = Bridge::GetHeader();

		if (header)
		{
			stats.Done = header->Shadows.Done;
			stats.TraceMs = header->Shadows.TraceMs;
		}

		stats.Width = S.Width;
		stats.Height = S.Height;
		stats.Composited = Composited.exchange(0);
		stats.SameFrame = SameFrameCount.exchange(0);
		stats.Late = LateCount.exchange(0);
		stats.Skipped = Skipped.exchange(0);
		stats.CameraSource = CameraSource;
		// Largest over the last second
		static float shownError = 0.0f;
		static ULONGLONG shownTime = 0;
		ULONGLONG now = GetTickCount64();

		if (now - shownTime >= 1000)
		{
			shownError = ShaderCameraError.exchange(0.0f);
			shownTime = now;
		}

		stats.ShaderCameraError = shownError;
		stats.Problem = S.Problem;
		stats.Waiting = S.Waiting;

		return stats;
	}
}
