// The game's screen space sun shadow mask, where the ray traced shadows will go.
//
// GfxDeferredRenderer::RenderSunLight (sub_8446E0) calls sub_83D110 right before drawing the sun light (that call is
// the Performance module's, at 0x845094). sub_83D110 renders the deferred shadow pass (shader dword_1E77C90[variant],
// or NVIDIA ShadowLib's buffer through sub_867BA0 with soft shadows), then binds its result as pixel shader texture 13
// for the sun light pass: OglESSurface::SetAsSampler(surface, 13, GfxContext, 1) at 0x83DB0E, which goes through
// OglESTexture::UseTexture. The pixel shader textures are cached at OglESState+352 + 4 * slot as raw
// ID3D11ShaderResourceView* until CommitDeviceState flushes them (sub_874010, dirty mask +416). The OglESState is
// GfxContext+1240, its D3D11 context (immediate or deferred, per render thread) at +552.
//
// The bound pass is the lighting buffer pass: o0.xyz = ambient * AO, o0.w = sun visibility (cascade shadow * cloud
// shadow, min particle shadow). Shadows.cpp replaces the cascade term in o0.w right here. The test modes clear the
// whole buffer instead, and Save view logs the pass inputs and dumps the shaders around it.

#include "ShadowMask.h"
#include "Shadows.h"

#include <CommunityPatches/Module.h>
#include <Windows.h>
#include <d3d11.h>
#include <d3d11shader.h>

#include <cstdio>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace
{
	constexpr uintptr_t SetAsSamplerCallAddr = 0x83DB0E;
	constexpr uint32_t ContextState = 1240;
	constexpr uint32_t StateContext = 552;
	constexpr uint32_t StatePixelTextures = 352;
	constexpr uint32_t StatePixelShader = 972;
	constexpr uint32_t ShadowMaskSlot = 13;

	// Pixel shader creation, like the vertex shaders (see Capture.cpp): sub_96D0F0 (this, desc: +8 DXBC, +12 size) by a
	// tail jmp at 0x901B46, sub_96D150 (this, DXBC, size, ?, ?) by a call at 0x8EFC15. The ID3D11PixelShader is at +8.
	constexpr uintptr_t CreatePixelShaderJumpAddr = 0x901B46;
	constexpr uintptr_t CreatePixelShaderAddr = 0x96D0F0;
	constexpr uintptr_t CreatePixelShader2CallAddr = 0x8EFC15;

	// OglESState::Draw - push ebp; mov ebp, esp; push esi; mov esi, [ebp+8], only hooked for the shader dump
	constexpr uintptr_t DrawAddr = 0x877320;
	constexpr size_t DrawSize = 7;
	uintptr_t DrawJumpBack = DrawAddr + DrawSize;

	// Draws after the mask is bound whose pixel shaders are dumped, the sun light draw is among them
	constexpr LONG DumpDraws = 3;

	using SetAsSamplerFunc = unsigned int(__thiscall*)(void* surface, int slot, uint8_t* gfxContext, int a4);
	SetAsSamplerFunc SetAsSamplerOriginal = nullptr;
	using CreatePixelShaderFunc = void*(__thiscall*)(void* shader, const uint8_t* desc);
	CreatePixelShaderFunc CreatePixelShader = reinterpret_cast<CreatePixelShaderFunc>(CreatePixelShaderAddr);
	using CreatePixelShader2Func = void*(__thiscall*)(void* shader, const void* code, uint32_t size, int a4, int a5);
	CreatePixelShader2Func CreatePixelShader2 = nullptr;

	volatile LONG Mode = (LONG)ShadowMask::TestMode::Off;
	volatile LONG LogRequested = 0;

	// DXBC of every pixel shader, for the dump, and the texture slots each one reads (GetPixelShaderTextures)
	std::mutex ShadersMutex;
	std::unordered_map<const void*, std::vector<uint8_t>> PixelShaders;
	std::unordered_map<const void*, uint32_t> PixelShaderTextures;

	// The state whose next draws are dumped
	const uint8_t* volatile DumpState = nullptr;
	volatile LONG DumpRemaining = 0;
	std::string DumpPath;

	using D3DDisassembleFunc = HRESULT(WINAPI*)(const void* data, SIZE_T size, UINT flags, const char* comments, ID3DBlob** disassembly);

	void StoreShader(void* shader, const void* code, uint32_t size)
	{
		const void* d3dShader = shader ? static_cast<void**>(shader)[2] : nullptr;

		if (!d3dShader || !code || !size)
		{
			return;
		}

		const uint8_t* bytes = static_cast<const uint8_t*>(code);
		std::lock_guard lock(ShadersMutex);
		PixelShaders[d3dShader].assign(bytes, bytes + size);
	}

	void* __fastcall CreatePixelShaderHook(void* shader, void*, const uint8_t* desc)
	{
		void* result = CreatePixelShader(shader, desc);
		StoreShader(shader, *reinterpret_cast<const void* const*>(desc + 8), *reinterpret_cast<const uint32_t*>(desc + 12));

		return result;
	}

	void* __fastcall CreatePixelShader2Hook(void* shader, void*, const void* code, uint32_t size, int a4, int a5)
	{
		void* result = CreatePixelShader2(shader, code, size, a4, a5);
		StoreShader(shader, code, size);

		return result;
	}

	// Appends the disassembly of the pixel shader bound in state to the dump file
	void DumpPixelShader(const uint8_t* state, const char* title)
	{
		const void* shader = *reinterpret_cast<const void* const*>(state + StatePixelShader);
		std::vector<uint8_t> code;

		{
			std::lock_guard lock(ShadersMutex);
			auto it = PixelShaders.find(shader);

			if (it != PixelShaders.end())
			{
				code = it->second;
			}
		}

		FILE* file = fopen(DumpPath.c_str(), "a");

		if (!file)
		{
			return;
		}

		fprintf(file, "==== %s, pixel shader %p\n", title, shader);
		HMODULE compiler = GetModuleHandleW(L"d3dcompiler_47.dll");
		auto disassemble = compiler ? reinterpret_cast<D3DDisassembleFunc>(GetProcAddress(compiler, "D3DDisassemble")) : nullptr;
		ID3DBlob* blob = nullptr;

		if (code.empty())
		{
			fprintf(file, "(bytecode not captured)\n\n");
		}
		else if (!disassemble || FAILED(disassemble(code.data(), code.size(), 0, nullptr, &blob)) || !blob)
		{
			fprintf(file, "(disassembly failed)\n\n");
		}
		else
		{
			fwrite(blob->GetBufferPointer(), 1, blob->GetBufferSize(), file);
			fprintf(file, "\n\n");
			blob->Release();
		}

		fclose(file);
	}

	void __stdcall OnDraw(const uint8_t* state)
	{
		if (state != DumpState)
		{
			return;
		}

		LONG remaining = InterlockedDecrement(&DumpRemaining);

		if (remaining < 0)
		{
			DumpState = nullptr;

			return;
		}

		char title[64];
		snprintf(title, sizeof(title), "Draw %d after the mask is bound", (int)(DumpDraws - remaining));
		DumpPixelShader(state, title);

		if (remaining == 0)
		{
			DumpState = nullptr;
			cp::Log("Ray tracing: shaders written to %s", DumpPath.c_str());
		}
	}

	__declspec(naked) void DrawStub()
	{
		__asm
		{
			pushad
			pushfd
			push ecx
			call OnDraw
			popfd
			popad

			push ebp
			mov ebp, esp
			push esi
			mov esi, [ebp + 8]
			jmp DrawJumpBack
		}
	}

	std::mutex ViewsMutex;
	// Render target views of the masks the test modes clear, keyed by texture. They keep the texture alive, the game
	// only recreates the mask when the resolution changes.
	std::unordered_map<ID3D11Resource*, ID3D11RenderTargetView*> MaskViews;

	const char* DimensionName(D3D11_RESOURCE_DIMENSION dimension)
	{
		switch (dimension)
		{
		case D3D11_RESOURCE_DIMENSION_BUFFER:
			return "buffer";
		case D3D11_RESOURCE_DIMENSION_TEXTURE1D:
			return "1D";
		case D3D11_RESOURCE_DIMENSION_TEXTURE2D:
			return "2D";
		case D3D11_RESOURCE_DIMENSION_TEXTURE3D:
			return "3D";
		default:
			return "?";
		}
	}

	void LogInputs(uint8_t* state, ID3D11DeviceContext* context)
	{
		cp::Log("Ray tracing: sun light inputs (%s context)", context && context->GetType() == D3D11_DEVICE_CONTEXT_IMMEDIATE ? "immediate" : "deferred");

		for (uint32_t slot = 0; slot < 16; slot++)
		{
			auto* srv = *reinterpret_cast<ID3D11ShaderResourceView**>(state + StatePixelTextures + slot * 4);

			if (!srv)
			{
				continue;
			}

			D3D11_SHADER_RESOURCE_VIEW_DESC viewDesc = {};
			srv->GetDesc(&viewDesc);
			ID3D11Resource* resource = nullptr;
			srv->GetResource(&resource);
			D3D11_RESOURCE_DIMENSION dimension = D3D11_RESOURCE_DIMENSION_UNKNOWN;
			resource->GetType(&dimension);

			if (dimension == D3D11_RESOURCE_DIMENSION_TEXTURE2D)
			{
				D3D11_TEXTURE2D_DESC desc = {};
				static_cast<ID3D11Texture2D*>(resource)->GetDesc(&desc);
				cp::Log("  t%u%s: %ux%u, %u mips, %u slices, texture format %u, view format %u, bind %X, misc %X", slot,
					slot == ShadowMaskSlot ? " (shadow mask)" : "", desc.Width, desc.Height, desc.MipLevels, desc.ArraySize, desc.Format, viewDesc.Format,
					desc.BindFlags, desc.MiscFlags);
			}
			else
			{
				cp::Log("  t%u: %s resource, view format %u", slot, DimensionName(dimension), viewDesc.Format);
			}

			resource->Release();
		}

	}

	ID3D11RenderTargetView* GetMaskView(ID3D11ShaderResourceView* srv)
	{
		ID3D11Resource* resource = nullptr;
		srv->GetResource(&resource);

		std::lock_guard lock(ViewsMutex);
		auto it = MaskViews.find(resource);

		if (it != MaskViews.end())
		{
			resource->Release();

			return it->second;
		}

		ID3D11RenderTargetView* rtv = nullptr;
		D3D11_RESOURCE_DIMENSION dimension = D3D11_RESOURCE_DIMENSION_UNKNOWN;
		resource->GetType(&dimension);

		if (dimension == D3D11_RESOURCE_DIMENSION_TEXTURE2D)
		{
			D3D11_TEXTURE2D_DESC desc = {};
			static_cast<ID3D11Texture2D*>(resource)->GetDesc(&desc);
			D3D11_SHADER_RESOURCE_VIEW_DESC viewDesc = {};
			srv->GetDesc(&viewDesc);

			if (desc.BindFlags & D3D11_BIND_RENDER_TARGET)
			{
				ID3D11Device* device = nullptr;
				resource->GetDevice(&device);

				D3D11_RENDER_TARGET_VIEW_DESC rtvDesc = {};
				rtvDesc.Format = viewDesc.Format;
				rtvDesc.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;

				if (FAILED(device->CreateRenderTargetView(resource, &rtvDesc, &rtv)))
				{
					cp::LogWarning("Ray tracing: can't create a render target view of the shadow mask (format %u)", viewDesc.Format);
				}

				device->Release();
			}
			else
			{
				cp::LogWarning("Ray tracing: the shadow mask isn't a render target (bind %X)", desc.BindFlags);
			}
		}

		// Kept even when null so the warning is only logged once
		MaskViews[resource] = rtv;

		return rtv;
	}

	// view = the GfxView, through the unused fastcall register (see SetAsSamplerStub)
	unsigned int __fastcall SetAsSamplerHook(void* surface, const uint8_t* view, int slot, uint8_t* gfxContext, int a4)
	{
		unsigned int result = SetAsSamplerOriginal(surface, slot, gfxContext, a4);
		uint8_t* state = gfxContext ? *reinterpret_cast<uint8_t**>(gfxContext + ContextState) : nullptr;

		if (!state)
		{
			return result;
		}

		auto* context = *reinterpret_cast<ID3D11DeviceContext**>(state + StateContext);
		auto* mask = *reinterpret_cast<ID3D11ShaderResourceView**>(state + StatePixelTextures + ShadowMaskSlot * 4);

		if (InterlockedExchange(&LogRequested, 0))
		{
			LogInputs(state, context);

			if (FILE* file = fopen(DumpPath.c_str(), "w"))
			{
				fclose(file);
			}

			// The pixel shader still bound is the one that wrote the mask
			DumpPixelShader(state, "Shadow mask pass");
			DumpRemaining = DumpDraws;
			DumpState = state;
		}

		LONG mode = Mode;

		if (mode == (LONG)ShadowMask::TestMode::Off)
		{
			Shadows::OnLightingBuffer(state, view, context, mask);
		}
		else if (mask && context)
		{
			if (ID3D11RenderTargetView* rtv = GetMaskView(mask))
			{
				float value = mode == (LONG)ShadowMask::TestMode::Lit ? 1.0f : 0.0f;
				float color[4] = { value, value, value, value };
				context->ClearRenderTargetView(rtv, color);
			}
		}

		return result;
	}

	// sub_83D110 keeps its incoming esp in ebx (aligned frame), [ebx+8] = its arg0, the GfxView RenderSunLight passes
	// on. It goes to the hook in edx, which a thiscall doesn't use.
	__declspec(naked) void SetAsSamplerStub()
	{
		__asm
		{
			mov edx, [ebx + 8]
			jmp SetAsSamplerHook
		}
	}
}

namespace ShadowMask
{
	uint32_t GetPixelShaderTextures(const uint8_t* state)
	{
		const void* shader = *reinterpret_cast<const void* const*>(state + StatePixelShader);
		std::lock_guard lock(ShadersMutex);
		auto cached = PixelShaderTextures.find(shader);

		if (cached != PixelShaderTextures.end())
		{
			return cached->second;
		}

		auto code = PixelShaders.find(shader);
		using D3DReflectFunc = HRESULT(WINAPI*)(const void* data, SIZE_T size, REFIID iid, void** reflector);
		HMODULE compiler = GetModuleHandleW(L"d3dcompiler_47.dll");
		auto reflect = compiler ? reinterpret_cast<D3DReflectFunc>(GetProcAddress(compiler, "D3DReflect")) : nullptr;
		// {8d536ca1-0cca-4956-a837-786963755584}
		const GUID shaderReflection = { 0x8d536ca1, 0x0cca, 0x4956, { 0xa8, 0x37, 0x78, 0x69, 0x63, 0x75, 0x55, 0x84 } };
		ID3D11ShaderReflection* reflection = nullptr;
		uint32_t textures = ~0u;

		if (code != PixelShaders.end() && reflect &&
			SUCCEEDED(reflect(code->second.data(), code->second.size(), shaderReflection, reinterpret_cast<void**>(&reflection))) && reflection)
		{
			textures = 0;
			D3D11_SHADER_DESC desc = {};
			reflection->GetDesc(&desc);

			for (UINT i = 0; i < desc.BoundResources; i++)
			{
				D3D11_SHADER_INPUT_BIND_DESC bind = {};
				reflection->GetResourceBindingDesc(i, &bind);

				if (bind.Type == D3D_SIT_TEXTURE && bind.BindPoint < 32)
				{
					textures |= 1u << bind.BindPoint;
				}
			}

			reflection->Release();
		}

		PixelShaderTextures[shader] = textures;

		return textures;
	}

	bool GetPixelShaderCode(const void* shader, std::vector<uint8_t>& code)
	{
		std::lock_guard lock(ShadersMutex);
		auto it = PixelShaders.find(shader);

		if (it == PixelShaders.end())
		{
			return false;
		}

		code = it->second;

		return true;
	}

	bool Install()
	{
		DumpPath =(cp::GetDirectory() / L"RayTracing_Shaders.txt").string();
		SetAsSamplerOriginal = reinterpret_cast<SetAsSamplerFunc>(cp::Patch::Call(SetAsSamplerCallAddr, &SetAsSamplerStub));

		if (!SetAsSamplerOriginal)
		{
			cp::LogError("Ray tracing: shadow mask hook failed");

			return false;
		}

		// The shader dump is optional, the mask works without it
		CreatePixelShader2 = reinterpret_cast<CreatePixelShader2Func>(cp::Patch::Call(CreatePixelShader2CallAddr, &CreatePixelShader2Hook));

		uint8_t expectedJump[5] = { 0xE9 };
		int32_t expectedRel = (int32_t)(CreatePixelShaderAddr - (CreatePixelShaderJumpAddr + 5));
		memcpy(expectedJump + 1, &expectedRel, 4);
		uint8_t jump[5] = { 0xE9 };
		int32_t rel = (int32_t)(reinterpret_cast<uintptr_t>(&CreatePixelShaderHook) - (CreatePixelShaderJumpAddr + 5));
		memcpy(jump + 1, &rel, 4);
		bool shadersOk = CreatePixelShader2 && cp::Api->PatchBytes(cp::Self, CreatePixelShaderJumpAddr, expectedJump, jump, sizeof(jump));
		bool drawOk = cp::Patch::Jump(DrawAddr, DrawSize, &DrawStub, { 0x55, 0x8B, 0xEC, 0x56, 0x8B, 0x75, 0x08 });

		if (!shadersOk || !drawOk)
		{
			cp::LogWarning("Ray tracing: shader dump hooks failed (pixel shaders %d, draws %d)", shadersOk, drawOk);
		}

		return true;
	}

	void OnDrawIndexed(const uint8_t* state)
	{
		if (DumpState)
		{
			OnDraw(state);
		}
	}

	void SetTestMode(TestMode mode)
	{
		Mode = (LONG)mode;
	}

	void RequestLog()
	{
		LogRequested = 1;
	}
}
