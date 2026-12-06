// Engine hooks that feed the ray tracing worker: static geometry when it's created and released, and every
// DrawIndexed with the state needed to place it in the scene.
//
// Buffers: scimitar::OglESGraphicDevice::CreateBuffer (sub_904C60, vertex) and sub_904D20 (index) construct an
// OglESBuffer around the ID3D11Buffer. A buffer is immutable when it gets initial data without flag 8, only those are
// streamed (dynamic buffers change after creation). Buffers are identified by their OglESBuffer, which is what
// OglESState caches for the draw. Every OglESBuffer destructor (sub_9043E0, also reached by the derived classes)
// calls vtable slot 2 (ReleaseResources, a nullsub for buffers), the module takes over that slot to release the
// geometry in the worker.
//
// Input layouts: sub_908CB0 builds the ID3D11InputLayout from the engine's element list (28 byte elements: semantic,
// index, DXGI format, slot, offset) and stores it at +8 of its object. The draw state holds the layout as either, both
// are registered. Layouts with BLENDINDICES/BLENDWEIGHT are skinned in the vertex shader, their vertex buffer only has
// the bind pose: they're sent as skinned draws with the bone palette, the worker poses them.
//
// Bone palettes: the skinning vertex shaders read g_BoneMatrixArray (SkinMatricescb, b5, 42 bones of 3 float4 rows)
// and g_SkinConsts (SkinningConstscb, b7, m_SkinConstants.x = position scale). The engine fills its constant buffers
// through sub_903EA0 / sub_903EE0, which map them straight into driver memory, so there's no CPU copy to read. The
// Map call (sub_8C6AE0, ctx->Map) of buffers that size is redirected into module memory and copied over at Unmap
// (sub_8C6B30), which keeps a copy of each buffer's latest contents. CommitDeviceState binds the VS constant buffers
// from OglESState+0x464 (raw ID3D11Buffer per slot).
//
// Vertex shaders: sub_96CFE0 and sub_96D040 create the ID3D11VertexShader from DXBC and store it at +8 of their
// object, CommitDeviceState binds OglESState+968. Every shader is reflected when it's created: the shadow of the
// vertex constants (OglESState+1424) holds the bound shader's $Globals (b0), whose layout differs between shaders, so
// g_World and the camera fields are read at the bound shader's own offsets. Reflection marks many of them unused, but
// they still hold valid values (filtering on D3D_SVF_USED lost a third of the scene), so the flag is ignored. Draws
// whose shader has no g_World are skipped.
//
// Draws: OglESState::DrawIndexed (sub_8772C0) calls ctx->DrawIndexed(indexCount, a6 = startIndex, a3 = baseVertex)
// after flushing the state cache. The geometry comes from the cache (OglESState+996 vertex buffers, +1048 index
// buffer, the index buffer is always bound at offset 0).
//
// Simulated geometry: SoftBodyLODInstance::UpdateSubMeshInternal, in its cloth and soft body versions, locks the
// instance's mesh through sub_8AF5E0, writes all vertices (float3 position, float3 normal) and unlocks through sub_935930.
// Those buffers are dynamic, so the static capture doesn't have them. As with the bone palettes the lock is redirected
// into module memory (reading the driver's write combined memory would be slow) and copied over at the unlock, which
// keeps each buffer's latest contents. The index buffer of those meshes is created empty and filled once, it's read back
// from the GPU at the first draw.
//
// The render threads draw in parallel: each one records into its own list, merged at Present, and the lookups are
// flat hash tables under reader locks.

#include "Capture.h"
#include "AlphaTextures.h"
#include "Bridge.h"
#include "PointerMap.h"
#include "ShadowMask.h"

#include <CommunityPatches/Module.h>
#include <Windows.h>
#include <d3d11.h>
#include <d3d11shader.h>

#include <algorithm>
#include <atomic>
#include <cfloat>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <tuple>
#include <unordered_map>
#include <unordered_set>

namespace
{
	// OglESGraphicDevice::CreateVertexBuffer call in sub_967A90
	constexpr uintptr_t CreateVertexBufferCallAddr = 0x967AC8;
	// sub_904D20 (index buffer) calls in sub_908F50 and sub_9679E0
	constexpr uintptr_t CreateIndexBufferCallAddrs[] = { 0x908F6E, 0x967A5B };
	// sub_908CB0 (input layout) call in sub_8D7C50
	constexpr uintptr_t CreateInputLayoutCallAddr = 0x8D7C82;
	// OglESBuffer vtable (off_25938FC) slot 2, nullsub_1426100
	constexpr uintptr_t BufferReleaseSlotAddr = 0x2593904;
	constexpr uintptr_t BufferReleaseOriginal = 0x1426100;
	// Vertex shader creation: sub_96CFE0 (this, desc: +8 DXBC, +12 size) is only reached by a tail jmp at 0x901B86,
	// sub_96D040 (this, DXBC, size, ?, ?) by a call at 0x8EFC55
	constexpr uintptr_t CreateVertexShaderJumpAddr = 0x901B86;
	constexpr uintptr_t CreateVertexShaderAddr = 0x96CFE0;
	constexpr uintptr_t CreateVertexShader2CallAddr = 0x8EFC55;

	// Constant buffer Map (sub_8C6AE0) in sub_903EA0, Unmap (sub_8C6B30) in sub_903EE0
	constexpr uintptr_t MapCallAddr = 0x903EC6;
	constexpr uintptr_t UnmapCallAddrs[] = { 0x903EEE, 0x903F02 };
	constexpr uint32_t BonesSize = rt::MaxBones * 48;
	constexpr uint32_t SkinConstantsSize = 192;

	// sub_8AF5E0 / sub_935930 calls in UpdateSubMeshInternal<ClothRemappingPolicy> and its soft body version, ecx = mesh
	constexpr uintptr_t SimulationLockCallAddrs[] = { 0x578CD4, 0x5787D7 };
	constexpr uintptr_t SimulationUnlockCallAddrs[] = { 0x57923A, 0x578C2D };
	constexpr uint32_t SimulationStride = 24;
	// Dynamic geometry object ([mesh+8] & ~1): flags byte, ring of vertex buffers, flags >> 5 & 3 = the one being written
	constexpr uint32_t GeometryFlags = 120;
	constexpr uint32_t GeometryVertexBuffers = 124;
	// CPU memory instead of a map: the unlock creates a buffer, which the static capture sees
	constexpr uint8_t GeometryFlagCpuCopy = 4;
	// An index buffer per vertex buffer, rewritten too. Not seen with cloth, those draws are skipped.
	constexpr uint8_t GeometryFlagDynamicIndices = 2;

	// OglESState::DrawIndexed - push ebp; mov ebp, esp; push esi; mov esi, [ebp+8]
	constexpr uintptr_t DrawIndexedAddr = 0x8772C0;
	constexpr size_t DrawIndexedSize = 7;
	uintptr_t DrawIndexedJumpBack = DrawIndexedAddr + DrawIndexedSize;

	// OglESState
	constexpr uint32_t StateVertexShader = 968;
	constexpr uint32_t StateInputLayout = 988;
	constexpr uint32_t StateVertexBuffers = 996;
	constexpr uint32_t StateVertexOffsets = 1012;
	constexpr uint32_t StateVertexStrides = 1028;
	constexpr uint32_t StateIndexBuffer = 1048;
	constexpr uint32_t StateIndexFormat = 1052;
	constexpr uint32_t StateVSGlobals = 1424;
	constexpr uint32_t StateVSConstantBuffers = 0x464;
	constexpr uint32_t BonesSlot = 5;
	constexpr uint32_t SkinConstantsSlot = 7;
	// Size of the shadow, $Globals offsets past it are ignored
	constexpr uint32_t VSGlobalsSize = 1600;
	// What CommitDeviceState really keeps (0x780 bytes), the common variables above are in the first 1600
	constexpr uint32_t VSGlobalsShadowSize = 1920;
	constexpr uint32_t StatePixelTextures = 352;
	constexpr uint32_t StatePixelShader = 972;
	constexpr uint32_t StatePSGlobals = 3344;
	// As the vertex shaders' (0x780 bytes, CommitDeviceState)
	constexpr uint32_t PSGlobalsSize = 1920;

	constexpr uint32_t TopologyTriangleList = 4;

	// OglESState render states (OglESState::SetRenderStateBits, 0x8838A0): bit fields in 64 bit words at +560, each
	// described by a 16 byte entry of a table the engine fills at startup: byte 0 = word, byte 1 = shift, +8 = mask
	constexpr uint32_t StateRenderStates = 560;
	constexpr uintptr_t RenderStateTableAddr = 0x4DD03F0;
	constexpr int RenderStateBlendEnable0 = 0;
	constexpr int RenderStateColorWriteMask0 = 15;
	constexpr int RenderStateDepthWrite = 23;
	constexpr int RenderStateAlphaTest = 37;

	uint32_t ReadRenderState(const uint8_t* state, int token)
	{
		const uint8_t* entry = reinterpret_cast<const uint8_t*>(RenderStateTableAddr) + token * 16;
		uint64_t mask;
		uint64_t bits;
		memcpy(&mask, entry + 8, sizeof(mask));
		memcpy(&bits, state + StateRenderStates + entry[0] * 8, sizeof(bits));

		return (uint32_t)((bits & mask) >> entry[1]);
	}
	constexpr uint32_t MaxThreadItems = 100000;
	constexpr uint32_t MaxFrameCameras = 16;
	constexpr uint32_t MaxNoWorldShaders = 8;

	using CreateVertexBufferFunc = void*(__thiscall*)(void* buffer, void* device, uint32_t size, int flags, const void* data);
	using CreateIndexBufferFunc = void*(__thiscall*)(void* buffer, void* device, uint32_t size, int flags, int format, const void* data);
	using CreateInputLayoutFunc = void*(__thiscall*)(void* layout, void* device, const uint8_t* elements);
	using CreateVertexShaderFunc = void*(__thiscall*)(void* shader, const uint8_t* desc);
	using CreateVertexShader2Func = void*(__thiscall*)(void* shader, const void* code, uint32_t size, int a4, int a5);
	using MapFunc = int(__thiscall*)(void* context, ID3D11Resource* resource, int subresource, void** data, uint32_t* rowPitch, uint32_t* depthPitch,
		int mapType, int flags);
	using UnmapFunc = int(__thiscall*)(void* context, ID3D11Resource* resource, int subresource);
	MapFunc MapOriginal = nullptr;
	UnmapFunc UnmapOriginal = nullptr;

	CreateVertexBufferFunc CreateVertexBuffer = nullptr;
	CreateIndexBufferFunc CreateIndexBuffer = nullptr;
	CreateInputLayoutFunc CreateInputLayout = nullptr;
	CreateVertexShaderFunc CreateVertexShader = reinterpret_cast<CreateVertexShaderFunc>(CreateVertexShaderAddr);
	CreateVertexShader2Func CreateVertexShader2 = nullptr;

	struct LayoutInfo
	{
		uint16_t PositionFormat;
		bool Skinned;
		// Skinned with R8G8B8A8_UINT indices and R8G8B8A8_UNORM weights in stream 0 and an R16G16B16A16_SNORM position
		bool SkinSupported;
		uint8_t IndexOffset[2];
		uint8_t WeightOffset[2];
		// Of an R16G16_SNORM TEXCOORD0 in stream 0, -1 if the layout has another or none
		int16_t TexcoordOffset;
		// See rt::DrawItem
		uint8_t WindNormalOffset;
		uint8_t WindAOffset;
		uint8_t WindBOffset;
		uint8_t WindFlags;
	};

	// The latest contents of a bone or skinning constant buffer
	struct ConstantShadow
	{
		uint32_t Size;
		// The driver's memory while the game has the buffer mapped
		void* Pending;
		alignas(16) uint8_t Data[BonesSize];
	};

	// Byte offsets into $Globals, -1 if the shader doesn't have the variable
	struct ShaderInfo
	{
		int16_t World;
		int16_t EyeXAxis;
		int16_t EyeYAxis;
		int16_t EyeZAxis;
		int16_t EyeWorldPosition;
		int16_t WorldViewProj;
		// Only if the shader uses them (they're global per frame, an unused slot holds another layout's leftovers)
		int16_t EarthCurvature;
		int16_t EarthCurvatureUp;
		// Layer0UVScale, -1 if the shader only has the fixed scale of the UV format
		int16_t UvScale;
		// Only if the shader uses them. The material's two have a generated number at the end of their names.
		int16_t WindFactor;
		int16_t WindNoise;
		int16_t GlobalWind;
		int16_t CurrentTime;
		int16_t WeatherInfo;
	};

	// How a pixel shader cuts holes, see AnalyzePixelShader
	struct PixelAlpha
	{
		// Of g_AlphaTestValue in $Globals, -1 if the shader isn't alpha tested the way the worker can repeat
		int16_t ThresholdOffset;
		// The texture whose alpha is tested
		int16_t Slot;
	};

	PointerMap<uint32_t, 18> BufferIds;
	PointerMap<LayoutInfo, 14> Layouts;
	// The latest contents of a vertex buffer the simulation writes
	struct SimulatedShadow
	{
		uint8_t* Data;
		uint32_t Size;
		bool DynamicIndices;
	};

	using SimulationLockFunc = void*(__thiscall*)(void* mesh);
	using SimulationUnlockFunc = int(__thiscall*)(void* mesh);
	SimulationLockFunc SimulationLockOriginal = nullptr;
	SimulationUnlockFunc SimulationUnlockOriginal = nullptr;

	// By OglESBuffer. Freed by TakeFrame after the buffer's release, a frame's draws can still point at it until then.
	PointerMap<SimulatedShadow*, 12> Simulated;
	std::mutex RetiredShadowsMutex;
	std::vector<SimulatedShadow*> RetiredShadows;

	// The lock in progress on this thread, the unlock is in the same function
	thread_local SimulatedShadow* LockedShadow = nullptr;
	thread_local void* LockedDriverMemory = nullptr;

	// Index buffers being read back: 1 from the first request until the buffer's release
	PointerMap<uint8_t, 12> IndexRequests;
	std::mutex IndexQueueMutex;
	std::vector<const uint8_t*> IndexQueue;

	struct IndexCopy
	{
		const uint8_t* Buffer;
		ID3D11Buffer* Staging;
		uint32_t Size;
	};

	// Only touched by the presenting thread
	std::vector<IndexCopy> IndexCopies;

	PointerMap<ShaderInfo, 16> Shaders;
	PointerMap<PixelAlpha, 14> PixelAlphas;
	// Vertex buffers seen drawn at their pass' eye
	PointerMap<uint8_t, 12> CameraAttached;
	// By ID3D11Buffer, never freed (a few hundred dynamic constant buffers at most)
	PointerMap<ConstantShadow*, 12> ConstantShadows;

	// Variable names of the shaders without g_World, for the camera log
	std::mutex ShaderNamesMutex;
	std::unordered_map<const void*, std::string> NoWorldShaderNames;
	// Resources, used constants and bytecode of every vertex shader, elements of every layout, for the Save view logs
	std::unordered_map<const void*, std::string> ShaderDescriptions;
	std::unordered_map<const void*, std::string> LayoutDescriptions;
	std::unordered_map<const void*, std::vector<uint8_t>> VertexShaderCode;

	// Skinned draws per shader and layout over one frame, logged on Save view: 1 = requested, 2 = collecting
	struct SkinnedEntry
	{
		uint32_t Draws = 0;
		uint32_t Triangles = 0;
		uint32_t Stride = 0;
	};

	volatile LONG SkinnedLogState = 0;
	std::mutex SkinnedLogMutex;
	std::map<std::pair<const void*, const void*>, SkinnedEntry> SkinnedDraws;

	// Opaque draws per pixel shader, vertex shader and layout over a few frames (a cascade is only drawn on its update
	// frames), written on Save view: 0 = off, 1 = write it at the next TakeFrame, more = frames left + 1
	constexpr LONG AlphaLogFrames = 20;

	struct AlphaSample
	{
		uint32_t VertexBuffer;
		uint32_t IndexBuffer;
		uint32_t StartIndex;
		uint32_t Triangles;
	};

	struct AlphaEntry
	{
		uint32_t Draws = 0;
		uint32_t Triangles = 0;
		uint32_t Orthographic = 0;
		uint32_t Skinned = 0;
		uint32_t AlphaTestState = 0;
		uint32_t ColorWrite = 0;
		uint32_t Stride = 0;
		// From the first draw
		std::string Textures;
		std::vector<uint8_t> PixelGlobals;
		std::vector<AlphaSample> Samples;
	};

	volatile LONG AlphaLogState = 0;
	std::mutex AlphaLogMutex;
	std::map<std::tuple<const void*, const void*, const void*>, AlphaEntry> AlphaDraws;

	// Save view report of the draws using buffers that aren't captured or that the cloth simulation writes, over the same
	// frames. The simulation (SoftBodyLODInstance::UpdateSubMeshInternal, Cloth and SoftBody versions, called once each
	// from ClothLODInstance::UpdateSubMesh and sub_57D630) writes the instance's mesh (+8): its dynamic geometry object
	// ([mesh+8] & ~1, what sub_920D60 / sub_91FF40 lock and unlock) has a ring of (flags >> 3) & 3 buffers from +124,
	// flags = byte at +120.
	constexpr uintptr_t ClothUpdateCallAddr = 0x52D626;
	constexpr uintptr_t SoftBodyUpdateCallAddr = 0x57D638;
	using UpdateSubMeshFunc = void(__thiscall*)(void* instance, int a2);
	UpdateSubMeshFunc ClothUpdateOriginal = nullptr;
	UpdateSubMeshFunc SoftBodyUpdateOriginal = nullptr;
	// Buffer -> 1 cloth, 2 soft body in the high byte, its geometry object's flags in the low one
	PointerMap<uint16_t, 12> SimulatedBuffers;
	std::atomic<uint32_t> SimulationUpdates = 0;
	// Of those, with the shared state's +276 set: the update locks and writes the vertex buffer
	std::atomic<uint32_t> SimulationWrites = 0;

	struct BufferDrawEntry
	{
		uint32_t Draws = 0;
		uint32_t Triangles = 0;
		uint32_t PrimitiveTypes = 0;
		uint32_t Blended = 0;
		uint32_t Orthographic = 0;
		uint32_t ColorWrite = 0;
		uint32_t DepthWrite = 0;
		uint32_t AlphaTest = 0;
		// From the first draw
		std::string Streams;
		std::string Textures;
		std::string World;
		bool IndexCaptured = false;
	};

	std::mutex BufferDrawsMutex;
	std::map<std::tuple<uint32_t, const void*, const void*, const void*>, BufferDrawEntry> BufferDraws;

	std::atomic<uint32_t> ShadersReflected = 0;
	std::atomic<uint32_t> ShadersWithWorld = 0;
	std::atomic<uint32_t> ShadersWithCamera = 0;

	struct CameraEntry
	{
		Capture::Camera Camera;
		uint32_t Draws;
	};

	// One per render thread, only locked against TakeFrame
	struct ThreadFrame
	{
		SRWLOCK Lock = SRWLOCK_INIT;
		std::vector<rt::DrawItem> Items;
		std::vector<rt::SkinnedItem> SkinnedItems;
		// PassKey of each skinned item
		std::vector<uint32_t> SkinnedPasses;
		std::vector<std::pair<rt::DrawItem, const SimulatedShadow*>> SimulatedItems;
		// Index into Cameras of each item, 0xFF if the table was full
		std::vector<uint8_t> ItemCameras;
		// PassKey of each item
		std::vector<uint32_t> ItemPasses;
		CameraEntry Cameras[MaxFrameCameras];
		uint32_t CameraCount = 0;
		const void* NoWorldShaders[MaxNoWorldShaders];
		uint32_t NoWorldDraws[MaxNoWorldShaders];
		uint32_t NoWorldCount = 0;
	};

	std::mutex ThreadsMutex;
	std::vector<ThreadFrame*> Threads;
	thread_local ThreadFrame* LocalFrame = nullptr;

	volatile bool Enabled = true;

	std::atomic<int64_t> HookTicks = 0;
	std::atomic<uint32_t> DrawCount = 0;
	std::atomic<uint32_t> SkippedSkinned = 0;
	std::atomic<uint32_t> SkippedUncaptured = 0;
	std::atomic<uint32_t> SkippedFormat = 0;
	std::atomic<uint32_t> SkippedNoWorld = 0;
	std::atomic<uint32_t> SkippedCameraAttached = 0;
	std::atomic<uint32_t> SkippedNoBones = 0;
	std::atomic<uint32_t> SkippedBlended = 0;
	std::atomic<uint32_t> SimulatedWaiting = 0;
	// g_EarthCurvatureParams and g_EarthCurvatureUpVector of the last draw whose shader uses them, torn reads only mix
	// two frames' nearly equal values
	float EarthCurvature[8] = {};
	volatile bool EarthCurvatureValid = false;
	// g_CurrentTime.x, g_WeatherInfo.w of the last draw whose shader has wind, likewise
	float WindConstants[2] = {};

	// {8d536ca1-0cca-4956-a837-786963755584}
	const GUID IID_ShaderReflection = { 0x8d536ca1, 0x0cca, 0x4956, { 0xa8, 0x37, 0x78, 0x69, 0x63, 0x75, 0x55, 0x84 } };
	using D3DReflectFunc = HRESULT(WINAPI*)(const void* data, SIZE_T size, REFIID iid, void** reflector);

	D3DReflectFunc GetReflect()
	{
		static D3DReflectFunc reflect = []
		{
			HMODULE module = GetModuleHandleW(L"d3dcompiler_47.dll");
			module = module ? module : LoadLibraryW(L"d3dcompiler_47.dll");

			return module ? reinterpret_cast<D3DReflectFunc>(GetProcAddress(module, "D3DReflect")) : nullptr;
		}();

		return reflect;
	}

	void ReflectShader(const void* d3dShader, const void* code, uint32_t size)
	{
		D3DReflectFunc reflect = GetReflect();

		if (!d3dShader || !code || size < 4 || !reflect)
		{
			return;
		}

		ID3D11ShaderReflection* reflection = nullptr;

		if (FAILED(reflect(code, size, IID_ShaderReflection, reinterpret_cast<void**>(&reflection))) || !reflection)
		{
			return;
		}

		ShaderInfo info = { -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1 };
		std::string names;
		D3D11_SHADER_INPUT_BIND_DESC bind = {};

		// Only $Globals in b0 is shadowed at OglESState+1424
		if (SUCCEEDED(reflection->GetResourceBindingDescByName("$Globals", &bind)) && bind.BindPoint == 0)
		{
			ID3D11ShaderReflectionConstantBuffer* globals = reflection->GetConstantBufferByName("$Globals");
			D3D11_SHADER_BUFFER_DESC bufferDesc = {};
			globals->GetDesc(&bufferDesc);

			for (UINT i = 0; i < bufferDesc.Variables; i++)
			{
				D3D11_SHADER_VARIABLE_DESC variable = {};
				globals->GetVariableByIndex(i)->GetDesc(&variable);

				// The material's UV scale is past the common variables. Its name has a generated number at the end,
				// the normal map has its own.
				if (strncmp(variable.Name, "Layer0UVScale", 13) == 0 && strncmp(variable.Name, "Layer0UVScaleNormal", 19) != 0 && (variable.uFlags & D3D_SVF_USED) &&
					variable.StartOffset + variable.Size <= VSGlobalsShadowSize)
				{
					info.UvScale = (int16_t)variable.StartOffset;
				}

				if ((variable.uFlags & D3D_SVF_USED) && variable.StartOffset + variable.Size <= VSGlobalsShadowSize)
				{
					if (strncmp(variable.Name, "windFactor", 10) == 0)
					{
						info.WindFactor = (int16_t)variable.StartOffset;
					}
					else if (strncmp(variable.Name, "NGWindNoise", 11) == 0)
					{
						info.WindNoise = (int16_t)variable.StartOffset;
					}
					else if (strcmp(variable.Name, "g_GlobalWindVS") == 0)
					{
						info.GlobalWind = (int16_t)variable.StartOffset;
					}
					else if (strcmp(variable.Name, "g_CurrentTime") == 0)
					{
						info.CurrentTime = (int16_t)variable.StartOffset;
					}
					else if (strcmp(variable.Name, "g_WeatherInfo") == 0)
					{
						info.WeatherInfo = (int16_t)variable.StartOffset;
					}
				}

				if (variable.StartOffset + variable.Size > VSGlobalsSize)
				{
					continue;
				}

				int16_t offset = (int16_t)variable.StartOffset;

				if (strcmp(variable.Name, "g_World") == 0)
				{
					info.World = offset;
				}
				else if (strcmp(variable.Name, "g_EyeXAxis") == 0)
				{
					info.EyeXAxis = offset;
				}
				else if (strcmp(variable.Name, "g_EyeYAxis") == 0)
				{
					info.EyeYAxis = offset;
				}
				else if (strcmp(variable.Name, "g_EyeZAxis") == 0)
				{
					info.EyeZAxis = offset;
				}
				else if (strcmp(variable.Name, "g_EyeWorldPosition") == 0)
				{
					info.EyeWorldPosition = offset;
				}
				else if (strcmp(variable.Name, "g_WorldViewProj") == 0)
				{
					info.WorldViewProj = offset;
				}
				else if (strcmp(variable.Name, "g_EarthCurvatureParams") == 0 && (variable.uFlags & D3D_SVF_USED))
				{
					info.EarthCurvature = offset;
				}
				else if (strcmp(variable.Name, "g_EarthCurvatureUpVector") == 0 && (variable.uFlags & D3D_SVF_USED))
				{
					info.EarthCurvatureUp = offset;
				}

				if (names.size() < 400)
				{
					names += names.empty() ? "" : " ";
					names += variable.Name;
				}
			}
		}
		else
		{
			names = "(no $Globals in b0)";
		}

		// Every resource and used constant, for the skinned draw log
		std::string description;
		D3D11_SHADER_DESC shaderDesc = {};
		reflection->GetDesc(&shaderDesc);
		char text[256];

		for (UINT i = 0; i < shaderDesc.BoundResources; i++)
		{
			D3D11_SHADER_INPUT_BIND_DESC resource = {};
			reflection->GetResourceBindingDesc(i, &resource);
			const char* prefix = resource.Type == D3D_SIT_CBUFFER ? "b" : resource.Type == D3D_SIT_SAMPLER ? "s" : "t";
			snprintf(text, sizeof(text), "%s%s %s%u", description.empty() ? "" : ", ", resource.Name, prefix, resource.BindPoint);
			description += text;
		}

		for (UINT i = 0; i < shaderDesc.ConstantBuffers; i++)
		{
			ID3D11ShaderReflectionConstantBuffer* buffer = reflection->GetConstantBufferByIndex(i);
			D3D11_SHADER_BUFFER_DESC bufferDesc = {};
			buffer->GetDesc(&bufferDesc);
			snprintf(text, sizeof(text), "\n      cbuffer %s (%u bytes), used:", bufferDesc.Name, bufferDesc.Size);
			description += text;

			for (UINT j = 0; j < bufferDesc.Variables; j++)
			{
				D3D11_SHADER_VARIABLE_DESC variable = {};
				buffer->GetVariableByIndex(j)->GetDesc(&variable);

				if (variable.uFlags & D3D_SVF_USED)
				{
					snprintf(text, sizeof(text), " %s@%u+%u", variable.Name, variable.StartOffset, variable.Size);
					description += text;
				}
			}
		}

		reflection->Release();

		{
			std::lock_guard lock(ShaderNamesMutex);
			ShaderDescriptions[d3dShader] = std::move(description);
			const uint8_t* bytes = static_cast<const uint8_t*>(code);
			VertexShaderCode[d3dShader].assign(bytes, bytes + size);
		}

		ShadersReflected++;
		ShadersWithWorld += info.World >= 0;
		ShadersWithCamera += info.EyeXAxis >= 0 && info.EyeYAxis >= 0 && info.EyeZAxis >= 0 && info.EyeWorldPosition >= 0;
		Shaders.Insert(d3dShader, info);

		if (info.World < 0)
		{
			std::lock_guard lock(ShaderNamesMutex);
			NoWorldShaderNames[d3dShader] = std::move(names);
		}
	}

	void* __fastcall CreateVertexShaderHook(void* shader, void*, const uint8_t* desc)
	{
		void* result = CreateVertexShader(shader, desc);
		ReflectShader(static_cast<void**>(shader)[2], *reinterpret_cast<const void* const*>(desc + 8), *reinterpret_cast<const uint32_t*>(desc + 12));

		return result;
	}

	void* __fastcall CreateVertexShader2Hook(void* shader, void*, const void* code, uint32_t size, int a4, int a5)
	{
		void* result = CreateVertexShader2(shader, code, size, a4, a5);
		ReflectShader(static_cast<void**>(shader)[2], code, size);

		return result;
	}

	bool IsStatic(int flags, const void* data)
	{
		return data && !(flags & 8);
	}

	void RegisterBuffer(void* buffer, uint16_t type, const void* data, uint32_t size)
	{
		uint32_t id = Bridge::AddGeometry(type, data, size);

		if (!id)
		{
			return;
		}

		uint32_t replaced = 0;

		// A buffer at the same address that was never released, can't happen unless a destructor is bypassed
		if (BufferIds.Insert(buffer, id, &replaced))
		{
			Bridge::ReleaseGeometry(replaced);
		}
	}

	void* __fastcall CreateVertexBufferHook(void* buffer, void*, void* device, uint32_t size, int flags, const void* data)
	{
		void* result = CreateVertexBuffer(buffer, device, size, flags, data);

		if (IsStatic(flags & 0xFF, data))
		{
			RegisterBuffer(buffer, rt::GeoVertexBuffer, data, size);
		}

		return result;
	}

	void* __fastcall CreateIndexBufferHook(void* buffer, void*, void* device, uint32_t size, int flags, int format, const void* data)
	{
		void* result = CreateIndexBuffer(buffer, device, size, flags, format, data);

		if (IsStatic(flags & 0xFF, data))
		{
			RegisterBuffer(buffer, rt::GeoIndexBuffer, data, size);
		}

		return result;
	}

	void __fastcall BufferReleaseHook(void* buffer, void*)
	{
		uint32_t id = 0;

		if (BufferIds.Remove(buffer, id))
		{
			Bridge::ReleaseGeometry(id);
		}

		uint8_t attached = 0;
		CameraAttached.Remove(buffer, attached);

		SimulatedShadow* shadow = nullptr;

		if (Simulated.Remove(buffer, shadow))
		{
			std::lock_guard lock(RetiredShadowsMutex);
			RetiredShadows.push_back(shadow);
		}

		uint8_t requested = 0;
		IndexRequests.Remove(buffer, requested);
		uint16_t tag = 0;
		SimulatedBuffers.Remove(buffer, tag);
	}

	void* __fastcall SimulationLockHook(uint8_t* mesh)
	{
		void* driverMemory = SimulationLockOriginal(mesh);
		LockedShadow = nullptr;

		if (!driverMemory || !Enabled)
		{
			return driverMemory;
		}

		uintptr_t geometry = *reinterpret_cast<const uintptr_t*>(mesh + 8) & ~(uintptr_t)1;
		uint8_t flags = *reinterpret_cast<const uint8_t*>(geometry + GeometryFlags);

		if (flags & GeometryFlagCpuCopy)
		{
			return driverMemory;
		}

		const uint8_t* buffer = *reinterpret_cast<const uint8_t* const*>(geometry + GeometryVertexBuffers + ((flags >> 5) & 3) * 4);
		SimulatedShadow* shadow = nullptr;

		if (!buffer || !Simulated.Find(buffer, shadow))
		{
			auto* d3dBuffer = buffer ? *reinterpret_cast<ID3D11Buffer* const*>(buffer + 12) : nullptr;
			D3D11_BUFFER_DESC desc = {};

			if (!d3dBuffer)
			{
				return driverMemory;
			}

			d3dBuffer->GetDesc(&desc);
			uint8_t* data = static_cast<uint8_t*>(calloc(desc.ByteWidth, 1));

			if (!data)
			{
				return driverMemory;
			}

			shadow = new SimulatedShadow{ data, desc.ByteWidth, (flags & GeometryFlagDynamicIndices) != 0 };
			Simulated.Insert(buffer, shadow);
		}

		LockedShadow = shadow;
		LockedDriverMemory = driverMemory;

		return shadow->Data;
	}

	int __fastcall SimulationUnlockHook(void* mesh)
	{
		if (LockedShadow)
		{
			memcpy(LockedDriverMemory, LockedShadow->Data, LockedShadow->Size);
			LockedShadow = nullptr;
		}

		return SimulationUnlockOriginal(mesh);
	}

	void RequestIndexCapture(const uint8_t* buffer)
	{
		uint8_t requested = 0;

		if (!IndexRequests.Find(buffer, requested))
		{
			IndexRequests.Insert(buffer, 1);
			std::lock_guard lock(IndexQueueMutex);
			IndexQueue.push_back(buffer);
		}
	}

	// Only whole buffer rewrites (WRITE_DISCARD) are redirected: the copy at Unmap writes the whole buffer
	int __fastcall MapHook(void* context, void*, ID3D11Resource* resource, int subresource, void** data, uint32_t* rowPitch, uint32_t* depthPitch,
		int mapType, int flags)
	{
		int result = MapOriginal(context, resource, subresource, data, rowPitch, depthPitch, mapType, flags);

		if (!resource || !data || !*data || mapType != D3D11_MAP_WRITE_DISCARD)
		{
			return result;
		}

		D3D11_RESOURCE_DIMENSION dimension = D3D11_RESOURCE_DIMENSION_UNKNOWN;
		resource->GetType(&dimension);

		if (dimension != D3D11_RESOURCE_DIMENSION_BUFFER)
		{
			return result;
		}

		D3D11_BUFFER_DESC desc = {};
		static_cast<ID3D11Buffer*>(resource)->GetDesc(&desc);

		if (!(desc.BindFlags & D3D11_BIND_CONSTANT_BUFFER) || (desc.ByteWidth != BonesSize && desc.ByteWidth != SkinConstantsSize))
		{
			return result;
		}

		ConstantShadow* shadow = nullptr;

		if (!ConstantShadows.Find(resource, shadow))
		{
			shadow = new ConstantShadow();
			ConstantShadows.Insert(resource, shadow);
		}

		// A buffer at a reused address can have another size
		shadow->Size = desc.ByteWidth;
		shadow->Pending = *data;
		*data = shadow->Data;

		return result;
	}

	int __fastcall UnmapHook(void* context, void*, ID3D11Resource* resource, int subresource)
	{
		ConstantShadow* shadow = nullptr;

		if (resource && ConstantShadows.Find(resource, shadow) && shadow->Pending)
		{
			memcpy(shadow->Pending, shadow->Data, shadow->Size);
			shadow->Pending = nullptr;
		}

		return UnmapOriginal(context, resource, subresource);
	}

	// The copy of a bone or skinning constant buffer bound in a VS slot, null if there's none of that size
	const ConstantShadow* FindBoundConstants(const uint8_t* state, uint32_t slot, uint32_t size)
	{
		const void* buffer = *reinterpret_cast<const void* const*>(state + StateVSConstantBuffers + slot * 4);
		ConstantShadow* shadow = nullptr;

		return buffer && ConstantShadows.Find(buffer, shadow) && shadow->Size == size && !shadow->Pending ? shadow : nullptr;
	}

	void* __fastcall CreateInputLayoutHook(void* layout, void*, void* device, const uint8_t* elements)
	{
		LayoutInfo info = {};
		bool blendSupported = true;
		memset(info.IndexOffset, rt::NoBlendElement, sizeof(info.IndexOffset));
		memset(info.WeightOffset, rt::NoBlendElement, sizeof(info.WeightOffset));
		info.TexcoordOffset = -1;
		info.WindNormalOffset = info.WindAOffset = info.WindBOffset = rt::NoBlendElement;
		int normalOffset = -1;
		int tangentOffset = -1;
		int texcoord3Offset = -1;
		const uint8_t* element = *reinterpret_cast<const uint8_t* const*>(elements);
		uint16_t count = *reinterpret_cast<const uint16_t*>(elements + 6);
		std::string description;

		for (uint16_t i = 0; element && i < count; i++, element += 28)
		{
			const char* semantic = *reinterpret_cast<const char* const*>(element);
			uint32_t index = *reinterpret_cast<const uint32_t*>(element + 4);
			uint32_t format = *reinterpret_cast<const uint32_t*>(element + 8);
			uint32_t slot = *reinterpret_cast<const uint32_t*>(element + 12);
			uint32_t offset = *reinterpret_cast<const uint32_t*>(element + 16);

			if (!semantic)
			{
				continue;
			}

			char text[96];
			snprintf(text, sizeof(text), "%s%s%u fmt %u slot %u +%u", description.empty() ? "" : ", ", semantic, index, format, slot, offset);
			description += text;

			if (_stricmp(semantic, "POSITION") == 0 && index == 0 && slot == 0 && offset == 0)
			{
				info.PositionFormat = (uint16_t)format;
			}
			else if (_stricmp(semantic, "TEXCOORD") == 0 && index == 0 && slot == 0 && format == DXGI_FORMAT_R16G16_SNORM)
			{
				info.TexcoordOffset = (int16_t)offset;
			}
			else if (_stricmp(semantic, "TEXCOORD") == 0 && index == 3 && slot == 0 && format == DXGI_FORMAT_R8G8B8A8_UNORM)
			{
				texcoord3Offset = (int)offset;
			}
			else if (_stricmp(semantic, "NORMAL") == 0 && index == 0 && slot == 0 && format == DXGI_FORMAT_R8G8B8A8_UINT)
			{
				normalOffset = (int)offset;
			}
			else if (_stricmp(semantic, "TANGENT") == 0 && index == 0 && slot == 0 && format == DXGI_FORMAT_R8G8B8A8_UINT)
			{
				tangentOffset = (int)offset;
			}
			else if (_stricmp(semantic, "BLENDINDICES") == 0 || _stricmp(semantic, "BLENDWEIGHT") == 0)
			{
				info.Skinned = true;
				bool indices = _stricmp(semantic, "BLENDINDICES") == 0;

				if (index < 2 && slot == 0 && offset < rt::NoBlendElement && format == (indices ? DXGI_FORMAT_R8G8B8A8_UINT : DXGI_FORMAT_R8G8B8A8_UNORM))
				{
					(indices ? info.IndexOffset : info.WeightOffset)[index] = (uint8_t)offset;
				}
				else
				{
					blendSupported = false;
				}
			}
		}

		info.SkinSupported = info.Skinned && blendSupported && info.PositionFormat == DXGI_FORMAT_R16G16B16A16_SNORM &&
			info.IndexOffset[0] != rt::NoBlendElement && info.WeightOffset[0] != rt::NoBlendElement &&
			(info.IndexOffset[1] == rt::NoBlendElement) == (info.WeightOffset[1] == rt::NoBlendElement);

		// Where the wind vertex shaders read their inputs: skinned TEXCOORD3.z and .y, static NORMAL.w and TANGENT.w. A
		// static layout without a tangent packs its normal and has a constant second weight.
		if (normalOffset >= 0 && normalOffset + 4 < rt::NoBlendElement)
		{
			if (info.Skinned)
			{
				if (texcoord3Offset >= 0 && texcoord3Offset + 4 < rt::NoBlendElement)
				{
					info.WindNormalOffset = (uint8_t)normalOffset;
					info.WindAOffset = (uint8_t)(texcoord3Offset + 2);
					info.WindBOffset = (uint8_t)(texcoord3Offset + 1);
				}
			}
			else
			{
				info.WindNormalOffset = (uint8_t)normalOffset;
				info.WindAOffset = (uint8_t)(normalOffset + 3);

				if (tangentOffset >= 0 && tangentOffset + 4 < rt::NoBlendElement)
				{
					info.WindBOffset = (uint8_t)(tangentOffset + 3);
				}
				else
				{
					info.WindFlags = rt::DrawItemWindPackedNormal;
				}
			}
		}

		void* result = CreateInputLayout(layout, device, elements);
		void* d3dLayout = result ? static_cast<void**>(result)[2] : nullptr;

		if (result)
		{
			Layouts.Insert(result, info);
		}

		if (d3dLayout)
		{
			Layouts.Insert(d3dLayout, info);
		}

		if (result)
		{
			std::lock_guard lock(ShaderNamesMutex);
			LayoutDescriptions[result] = description;

			if (d3dLayout)
			{
				LayoutDescriptions[d3dLayout] = std::move(description);
			}
		}

		return result;
	}

	// The most drawn skinned shader and layout pairs of the collected frame
	void LogSkinnedDraws()
	{
		std::vector<std::pair<std::pair<const void*, const void*>, SkinnedEntry>> entries;

		{
			std::lock_guard lock(SkinnedLogMutex);
			entries.assign(SkinnedDraws.begin(), SkinnedDraws.end());
			SkinnedDraws.clear();
		}

		std::sort(entries.begin(), entries.end(), [](const auto& a, const auto& b) { return a.second.Draws > b.second.Draws; });
		uint32_t draws = 0;

		for (const auto& entry : entries)
		{
			draws += entry.second.Draws;
		}

		cp::Log("Ray tracing: %u skinned draws in %zu shader and layout pairs", draws, entries.size());
		std::lock_guard lock(ShaderNamesMutex);
		std::string path = (cp::GetDirectory() / L"RayTracing_SkinnedShaders.txt").string();
		FILE* file = fopen(path.c_str(), "w");
		HMODULE compiler = GetModuleHandleW(L"d3dcompiler_47.dll");
		using D3DDisassembleFunc = HRESULT(WINAPI*)(const void* data, SIZE_T size, UINT flags, const char* comments, ID3DBlob** disassembly);
		auto disassemble = compiler ? reinterpret_cast<D3DDisassembleFunc>(GetProcAddress(compiler, "D3DDisassemble")) : nullptr;
		std::unordered_set<const void*> written;

		for (size_t i = 0; i < entries.size() && i < 8; i++)
		{
			const auto& [key, entry] = entries[i];
			auto shader = ShaderDescriptions.find(key.first);
			auto layout = LayoutDescriptions.find(key.second);
			cp::Log("  %u draws, %u triangles, stride %u, shader %p, layout %p", entry.Draws, entry.Triangles, entry.Stride, key.first, key.second);
			cp::Log("    layout: %s", layout != LayoutDescriptions.end() ? layout->second.c_str() : "?");
			cp::Log("    shader: %s", shader != ShaderDescriptions.end() ? shader->second.c_str() : "?");

			// The 3 most drawn shaders
			auto code = VertexShaderCode.find(key.first);
			ID3DBlob* blob = nullptr;

			if (file && disassemble && written.size() < 3 && code != VertexShaderCode.end() && written.insert(key.first).second &&
				SUCCEEDED(disassemble(code->second.data(), code->second.size(), 0, nullptr, &blob)) && blob)
			{
				fprintf(file, "==== Vertex shader %p, %u draws\n", key.first, entry.Draws);
				fwrite(blob->GetBufferPointer(), 1, blob->GetBufferSize(), file);
				fprintf(file, "\n\n");
				blob->Release();
			}
		}

		// Every layout the worker can't pose
		for (const auto& [key, entry] : entries)
		{
			LayoutInfo info;

			if (Layouts.Find(key.second, info) && !info.SkinSupported)
			{
				auto layout = LayoutDescriptions.find(key.second);
				cp::Log("  Unsupported: %u draws, %u triangles, stride %u, position format %u, layout: %s", entry.Draws, entry.Triangles, entry.Stride,
					info.PositionFormat, layout != LayoutDescriptions.end() ? layout->second.c_str() : "?");
			}
		}

		if (file)
		{
			fclose(file);
			cp::Log("Ray tracing: skinning shaders written to %s", path.c_str());
		}
	}

	std::string DisassembleShader(const std::vector<uint8_t>& code)
	{
		using D3DDisassembleFunc = HRESULT(WINAPI*)(const void* data, SIZE_T size, UINT flags, const char* comments, ID3DBlob** disassembly);
		HMODULE compiler = GetModuleHandleW(L"d3dcompiler_47.dll");
		auto disassemble = compiler ? reinterpret_cast<D3DDisassembleFunc>(GetProcAddress(compiler, "D3DDisassemble")) : nullptr;
		ID3DBlob* blob = nullptr;
		std::string text;

		if (disassemble && !code.empty() && SUCCEEDED(disassemble(code.data(), code.size(), 0, nullptr, &blob)) && blob)
		{
			text.assign(static_cast<const char*>(blob->GetBufferPointer()), blob->GetBufferSize());
			blob->Release();
		}

		return text;
	}

	// The textures a pixel shader reads, as bound for this draw
	std::string DescribePixelTextures(const uint8_t* state)
	{
		uint32_t slots = ShadowMask::GetPixelShaderTextures(state);
		std::string description;
		char text[128];

		for (uint32_t slot = 0; slot < 16; slot++)
		{
			auto* srv = *reinterpret_cast<ID3D11ShaderResourceView* const*>(state + StatePixelTextures + slot * 4);

			if (!(slots & (1u << slot)) || !srv)
			{
				continue;
			}

			D3D11_SHADER_RESOURCE_VIEW_DESC view = {};
			srv->GetDesc(&view);
			ID3D11Resource* resource = nullptr;
			srv->GetResource(&resource);
			D3D11_RESOURCE_DIMENSION dimension = D3D11_RESOURCE_DIMENSION_UNKNOWN;
			resource->GetType(&dimension);

			if (dimension == D3D11_RESOURCE_DIMENSION_TEXTURE2D)
			{
				D3D11_TEXTURE2D_DESC desc = {};
				static_cast<ID3D11Texture2D*>(resource)->GetDesc(&desc);
				snprintf(text, sizeof(text), "%st%u %ux%u %u mips %u slices format %u view %u usage %u", description.empty() ? "" : ", ", slot, desc.Width,
					desc.Height, desc.MipLevels, desc.ArraySize, desc.Format, view.Format, desc.Usage);
			}
			else
			{
				snprintf(text, sizeof(text), "%st%u dimension %d view %u", description.empty() ? "" : ", ", slot, (int)dimension, view.Format);
			}

			description += text;
			resource->Release();
		}

		return description;
	}

	void CollectAlphaDraw(const uint8_t* state, const void* vertexShader, const void* layout, const rt::DrawItem& item, bool skinned)
	{
		const void* pixelShader = *reinterpret_cast<const void* const*>(state + StatePixelShader);
		std::lock_guard lock(AlphaLogMutex);
		AlphaEntry& entry = AlphaDraws[{ pixelShader, vertexShader, layout }];
		entry.Draws++;
		entry.Triangles += item.IndexCount / 3;
		entry.Orthographic += (item.Flags & rt::DrawItemOrthographic) != 0;
		entry.Skinned += skinned;
		entry.AlphaTestState += (item.Flags & rt::DrawItemAlphaTest) != 0;
		entry.ColorWrite += (item.Flags & rt::DrawItemColorWrite) != 0;
		entry.Stride = item.VertexStride;

		if (entry.Draws == 1)
		{
			const uint8_t* globals = state + StatePSGlobals;
			entry.PixelGlobals.assign(globals, globals + PSGlobalsSize);

			if (pixelShader)
			{
				entry.Textures = DescribePixelTextures(state);
			}
		}

		if (entry.Samples.size() < 4)
		{
			entry.Samples.push_back({ item.VertexBuffer, item.IndexBuffer, item.StartIndex, item.IndexCount / 3 });
		}
	}

	// The values of the $Globals constants a pixel shader uses (material parameters like the alpha threshold live in
	// there, or in another constant buffer the disassembly shows)
	std::string DescribePixelConstants(const std::vector<uint8_t>& code, const std::vector<uint8_t>& globals)
	{
		D3DReflectFunc reflect = GetReflect();
		ID3D11ShaderReflection* reflection = nullptr;
		std::string description;

		if (!reflect || code.empty() || FAILED(reflect(code.data(), code.size(), IID_ShaderReflection, reinterpret_cast<void**>(&reflection))) || !reflection)
		{
			return description;
		}

		D3D11_SHADER_INPUT_BIND_DESC bind = {};

		if (SUCCEEDED(reflection->GetResourceBindingDescByName("$Globals", &bind)) && bind.BindPoint == 0)
		{
			ID3D11ShaderReflectionConstantBuffer* buffer = reflection->GetConstantBufferByName("$Globals");
			D3D11_SHADER_BUFFER_DESC bufferDesc = {};
			buffer->GetDesc(&bufferDesc);

			for (UINT i = 0; i < bufferDesc.Variables; i++)
			{
				D3D11_SHADER_VARIABLE_DESC variable = {};
				buffer->GetVariableByIndex(i)->GetDesc(&variable);

				if (!(variable.uFlags & D3D_SVF_USED) || variable.StartOffset + variable.Size > globals.size())
				{
					continue;
				}

				char text[96];
				snprintf(text, sizeof(text), "    %s @%u:", variable.Name, variable.StartOffset);
				description += text;

				for (UINT j = 0; j < variable.Size / 4 && j < 16; j++)
				{
					float value;
					memcpy(&value, globals.data() + variable.StartOffset + j * 4, sizeof(value));
					snprintf(text, sizeof(text), " %g", value);
					description += text;
				}

				description += "\n";
			}
		}

		reflection->Release();

		return description;
	}

	void TagSimulatedBuffers(const uint8_t* instance, uint16_t kind)
	{
		SimulationUpdates++;
		const uint8_t* shared = *reinterpret_cast<const uint8_t* const*>(instance + 84);

		if (shared && shared[276])
		{
			SimulationWrites++;
		}

		const uint8_t* mesh = *reinterpret_cast<const uint8_t* const*>(instance + 8);
		uintptr_t geometry = mesh ? *reinterpret_cast<const uintptr_t*>(mesh + 8) & ~(uintptr_t)1 : 0;

		if (!geometry)
		{
			return;
		}

		uint8_t flags = *reinterpret_cast<const uint8_t*>(geometry + 120);
		uint32_t count = (flags >> 3) & 3;

		for (uint32_t i = 0; i < count; i++)
		{
			const void* buffer = *reinterpret_cast<const void* const*>(geometry + 124 + i * 4);

			if (buffer)
			{
				SimulatedBuffers.Insert(buffer, (uint16_t)((kind << 8) | flags));
			}
		}
	}

	void __fastcall ClothUpdateHook(uint8_t* instance, void*, int a2)
	{
		ClothUpdateOriginal(instance, a2);

		if (AlphaLogState > 0)
		{
			TagSimulatedBuffers(instance, 1);
		}
	}

	void __fastcall SoftBodyUpdateHook(uint8_t* instance, void*, int a2)
	{
		SoftBodyUpdateOriginal(instance, a2);

		if (AlphaLogState > 0)
		{
			TagSimulatedBuffers(instance, 2);
		}
	}

	std::string DescribeStreams(const uint8_t* state)
	{
		std::string description;
		char text[160];

		for (uint32_t slot = 0; slot < 4; slot++)
		{
			const uint8_t* buffer = *reinterpret_cast<const uint8_t* const*>(state + StateVertexBuffers + slot * 4);

			if (!buffer)
			{
				continue;
			}

			uint32_t id = 0;
			uint16_t simulated = 0;
			bool captured = BufferIds.Find(buffer, id);
			bool tagged = SimulatedBuffers.Find(buffer, simulated);
			auto* d3dBuffer = *reinterpret_cast<ID3D11Buffer* const*>(buffer + 12);
			D3D11_BUFFER_DESC desc = {};

			if (d3dBuffer)
			{
				d3dBuffer->GetDesc(&desc);
			}

			snprintf(text, sizeof(text), "%sstream %u: %s%s, stride %u, offset %u, %u bytes, usage %d, cpu access %X, simulation %04X", description.empty() ? "" : "; ", slot,
				captured ? "captured" : "not captured", tagged ? " simulated" : "", *reinterpret_cast<const uint32_t*>(state + StateVertexStrides + slot * 4),
				*reinterpret_cast<const uint32_t*>(state + StateVertexOffsets + slot * 4), desc.ByteWidth, (int)desc.Usage, desc.CPUAccessFlags, simulated);
			description += text;
		}

		return description;
	}

	void CollectBufferDraw(const uint8_t* state, const uint32_t* args)
	{
		const void* vertexBuffer = *reinterpret_cast<const void* const*>(state + StateVertexBuffers);

		if (!vertexBuffer)
		{
			return;
		}

		uint32_t id = 0;
		uint16_t simulated = 0;
		bool tagged = SimulatedBuffers.Find(vertexBuffer, simulated);

		if (BufferIds.Find(vertexBuffer, id) && !tagged)
		{
			return;
		}

		const void* pixelShader = *reinterpret_cast<const void* const*>(state + StatePixelShader);
		const void* vertexShader = *reinterpret_cast<const void* const*>(state + StateVertexShader);
		const void* layout = *reinterpret_cast<const void* const*>(state + StateInputLayout);
		const void* indexBuffer = *reinterpret_cast<const void* const*>(state + StateIndexBuffer);
		ShaderInfo shaderInfo;
		bool known = vertexShader && Shaders.Find(vertexShader, shaderInfo);
		float world[12] = {};

		if (known && shaderInfo.World >= 0)
		{
			memcpy(world, state + StateVSGlobals + shaderInfo.World, sizeof(world));
		}

		std::lock_guard lock(BufferDrawsMutex);
		BufferDrawEntry& entry = BufferDraws[{ (uint32_t)(simulated >> 8), pixelShader, vertexShader, layout }];
		entry.Draws++;
		entry.Triangles += args[5];
		entry.PrimitiveTypes |= 1u << (args[0] & 15);
		entry.Blended += ReadRenderState(state, RenderStateBlendEnable0) != 0;
		entry.ColorWrite += ReadRenderState(state, RenderStateColorWriteMask0) != 0;
		entry.DepthWrite += ReadRenderState(state, RenderStateDepthWrite) != 0;
		entry.AlphaTest += ReadRenderState(state, RenderStateAlphaTest) != 0;

		if (entry.Draws == 1)
		{
			uint32_t indexId = 0;
			entry.IndexCaptured = indexBuffer && BufferIds.Find(indexBuffer, indexId);
			entry.Streams = DescribeStreams(state);
			entry.Textures = pixelShader ? DescribePixelTextures(state) : std::string("(no pixel shader)");
			char text[200];
			snprintf(text, sizeof(text), "%s [%.3f %.3f %.3f %.2f] [%.3f %.3f %.3f %.2f] [%.3f %.3f %.3f %.2f]", known && shaderInfo.World >= 0 ? "g_World" : "no g_World", world[0], world[1],
				world[2], world[3], world[4], world[5], world[6], world[7], world[8], world[9], world[10], world[11]);
			entry.World = text;
		}
	}

	void WriteBufferDrawLog()
	{
		std::map<std::tuple<uint32_t, const void*, const void*, const void*>, BufferDrawEntry> draws;

		{
			std::lock_guard lock(BufferDrawsMutex);
			draws.swap(BufferDraws);
		}

		using Row = std::pair<std::tuple<uint32_t, const void*, const void*, const void*>, const BufferDrawEntry*>;
		std::vector<Row> rows;

		for (const auto& [key, entry] : draws)
		{
			rows.push_back({ key, &entry });
		}

		// The simulation's first, then by draws
		std::sort(rows.begin(), rows.end(), [](const Row& a, const Row& b)
		{
			bool taggedA = std::get<0>(a.first) != 0;
			bool taggedB = std::get<0>(b.first) != 0;

			return taggedA != taggedB ? taggedA : a.second->Draws > b.second->Draws;
		});

		std::string path = (cp::GetDirectory() / L"RayTracing_DynamicDraws.txt").string();
		FILE* file = fopen(path.c_str(), "w");

		if (!file)
		{
			return;
		}

		fprintf(file, "%d frames: %u simulation updates, %u of them writing the vertex buffer, %zu combinations of draws\n\n", (int)AlphaLogFrames, SimulationUpdates.exchange(0),
			SimulationWrites.exchange(0), rows.size());

		std::lock_guard lock(ShaderNamesMutex);
		constexpr size_t MaxOtherRows = 60;
		constexpr size_t MaxOtherShaders = 6;
		size_t others = 0;
		std::vector<const void*> vertexShaders;
		std::vector<const void*> pixelShaders;

		for (const Row& row : rows)
		{
			const auto& [kind, pixelShader, vertexShader, layoutPointer] = row.first;
			const BufferDrawEntry& entry = *row.second;
			bool simulated = kind != 0;

			if (!simulated && others++ >= MaxOtherRows)
			{
				continue;
			}

			auto layout = LayoutDescriptions.find(layoutPointer);
			fprintf(file, "%s PS %p VS %p layout %p: %u draws, %u triangles, primitive type mask %X (%u blended, %u color write, %u depth write, %u alpha test), index buffer %s\n",
				kind == 1 ? "CLOTH" : kind == 2 ? "SOFTBODY" : "other", pixelShader, vertexShader, layoutPointer, entry.Draws, entry.Triangles, entry.PrimitiveTypes, entry.Blended,
				entry.ColorWrite, entry.DepthWrite, entry.AlphaTest, entry.IndexCaptured ? "captured" : "not captured");
			fprintf(file, "  layout: %s\n  %s\n  textures: %s\n  world: %s\n\n", layout != LayoutDescriptions.end() ? layout->second.c_str() : "?", entry.Streams.c_str(), entry.Textures.c_str(),
				entry.World.c_str());

			if (simulated || others <= MaxOtherShaders)
			{
				if (std::find(vertexShaders.begin(), vertexShaders.end(), vertexShader) == vertexShaders.end())
				{
					vertexShaders.push_back(vertexShader);
				}

				if (simulated && pixelShader && std::find(pixelShaders.begin(), pixelShaders.end(), pixelShader) == pixelShaders.end())
				{
					pixelShaders.push_back(pixelShader);
				}
			}
		}

		for (const void* shader : vertexShaders)
		{
			auto code = VertexShaderCode.find(shader);

			if (code != VertexShaderCode.end())
			{
				fprintf(file, "==== Vertex shader %p\n%s\n\n", shader, DisassembleShader(code->second).c_str());
			}
		}

		for (const void* shader : pixelShaders)
		{
			std::vector<uint8_t> code;

			if (ShadowMask::GetPixelShaderCode(shader, code))
			{
				fprintf(file, "==== Pixel shader %p\n%s\n\n", shader, DisassembleShader(code).c_str());
			}
		}

		fclose(file);
		cp::Log("Ray tracing: dynamic and simulated draws written to %s", path.c_str());
	}

	void WriteAlphaLog()
	{
		std::map<std::tuple<const void*, const void*, const void*>, AlphaEntry> draws;

		{
			std::lock_guard lock(AlphaLogMutex);
			draws.swap(AlphaDraws);
		}

		struct Row
		{
			const void* PixelShader;
			const void* VertexShader;
			const void* Layout;
			const AlphaEntry* Entry;
		};

		std::unordered_map<const void*, std::vector<uint8_t>> pixelCode;
		std::unordered_map<const void*, std::string> pixelText;
		std::vector<Row> rows;
		uint32_t otherDraws = 0;
		uint32_t otherAlphaTest = 0;
		uint32_t noShaderDraws = 0;
		uint32_t unknownDraws = 0;

		for (const auto& [key, entry] : draws)
		{
			const void* pixelShader = std::get<0>(key);

			if (!pixelShader)
			{
				noShaderDraws += entry.Draws;
				continue;
			}

			auto [text, fresh] = pixelText.try_emplace(pixelShader);

			if (fresh && ShadowMask::GetPixelShaderCode(pixelShader, pixelCode[pixelShader]))
			{
				text->second = DisassembleShader(pixelCode[pixelShader]);
			}

			if (text->second.empty())
			{
				unknownDraws += entry.Draws;
			}
			else if (text->second.find("discard_") != std::string::npos)
			{
				rows.push_back({ pixelShader, std::get<1>(key), std::get<2>(key), &entry });
			}
			else
			{
				otherDraws += entry.Draws;
				otherAlphaTest += entry.AlphaTestState;
			}
		}

		std::sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) { return a.Entry->Draws > b.Entry->Draws; });

		std::string path = (cp::GetDirectory() / L"RayTracing_AlphaShaders.txt").string();
		FILE* file = fopen(path.c_str(), "w");

		if (!file)
		{
			cp::LogWarning("Ray tracing: can't write %s", path.c_str());

			return;
		}

		uint32_t discardDraws = 0;

		for (const Row& row : rows)
		{
			discardDraws += row.Entry->Draws;
		}

		fprintf(file, "%d frames of non blended draws of captured geometry: %u with discard in %zu shader and layout combinations\n", (int)AlphaLogFrames, discardDraws,
			rows.size());
		fprintf(file, "Without discard: %u (%u of them with the engine's alpha test state on), without a pixel shader: %u, bytecode not captured: %u\n\n", otherDraws,
			otherAlphaTest, noShaderDraws, unknownDraws);

		std::lock_guard lock(ShaderNamesMutex);

		for (const Row& row : rows)
		{
			const AlphaEntry& entry = *row.Entry;
			auto layout = LayoutDescriptions.find(row.Layout);
			fprintf(file, "PS %p VS %p layout %p: %u draws, %u triangles, stride %u (%u orthographic, %u skinned, %u alpha test state, %u color write)\n", row.PixelShader,
				row.VertexShader, row.Layout, entry.Draws, entry.Triangles, entry.Stride, entry.Orthographic, entry.Skinned, entry.AlphaTestState, entry.ColorWrite);
			fprintf(file, "  layout: %s\n", layout != LayoutDescriptions.end() ? layout->second.c_str() : "?");
			fprintf(file, "  textures: %s\n", entry.Textures.c_str());

			for (const AlphaSample& sample : entry.Samples)
			{
				fprintf(file, "  mesh: vb %u ib %u start %u, %u triangles\n", sample.VertexBuffer, sample.IndexBuffer, sample.StartIndex, sample.Triangles);
			}

			fprintf(file, "  constants of the first draw:\n%s\n", DescribePixelConstants(pixelCode[row.PixelShader], entry.PixelGlobals).c_str());
		}

		// Every shader once, most drawn first, the file is only read by searching it
		constexpr size_t MaxPixelShaders = 96;
		constexpr size_t MaxVertexShaders = 48;
		std::unordered_set<const void*> writtenPixel;
		std::unordered_set<const void*> writtenVertex;

		for (const Row& row : rows)
		{
			if (writtenPixel.size() < MaxPixelShaders && writtenPixel.insert(row.PixelShader).second)
			{
				fprintf(file, "==== Pixel shader %p\n%s\n\n", row.PixelShader, pixelText[row.PixelShader].c_str());
			}
		}

		for (const Row& row : rows)
		{
			auto code = VertexShaderCode.find(row.VertexShader);

			if (code != VertexShaderCode.end() && writtenVertex.size() < MaxVertexShaders && writtenVertex.insert(row.VertexShader).second)
			{
				fprintf(file, "==== Vertex shader %p\n%s\n\n", row.VertexShader, DisassembleShader(code->second).c_str());
			}
		}

		fclose(file);
		cp::Log("Ray tracing: %u draws with discard in %zu combinations, written to %s", discardDraws, rows.size(), path.c_str());
	}

	ThreadFrame& GetThreadFrame()
	{
		if (!LocalFrame)
		{
			LocalFrame = new ThreadFrame();
			LocalFrame->Items.reserve(4096);
			LocalFrame->ItemCameras.reserve(4096);
			LocalFrame->ItemPasses.reserve(4096);
			LocalFrame->SkinnedItems.reserve(256);

			std::lock_guard lock(ThreadsMutex);
			Threads.push_back(LocalFrame);
		}

		return *LocalFrame;
	}

	constexpr uint32_t UnknownPass = 0;
	constexpr uint32_t OrthographicPass = 1;

	// Which view a draw renders, from its projection. Clip w = row 4 of g_WorldViewProj dotted with (object position,
	// 1); brought to world space (row * World^-1) it's the view direction of a perspective pass, zero for the
	// orthographic shadow cascades. Perspective passes are keyed by that direction, quantized: the main view, the
	// water reflection (mirrored) etc. get different keys.
	uint32_t PassKey(const uint8_t* globals, const ShaderInfo& info, const float* world)
	{
		if (info.WorldViewProj < 0 || info.WorldViewProj + 64 > (int)VSGlobalsSize)
		{
			return UnknownPass;
		}

		const float* row = reinterpret_cast<const float*>(globals + info.WorldViewProj + 48);
		const float* m = world;
		// Cofactors of the 3x3 part: World^-T = cofactors / det
		float c[3][3] = {
			{ m[5] * m[10] - m[6] * m[9], m[6] * m[8] - m[4] * m[10], m[4] * m[9] - m[5] * m[8] },
			{ m[2] * m[9] - m[1] * m[10], m[0] * m[10] - m[2] * m[8], m[1] * m[8] - m[0] * m[9] },
			{ m[1] * m[6] - m[2] * m[5], m[2] * m[4] - m[0] * m[6], m[0] * m[5] - m[1] * m[4] },
		};
		float det = m[0] * c[0][0] + m[1] * c[0][1] + m[2] * c[0][2];

		if (!(std::fabs(det) > 1e-12f))
		{
			return UnknownPass;
		}

		float direction[3];

		for (int i = 0; i < 3; i++)
		{
			direction[i] = (c[i][0] * row[0] + c[i][1] * row[1] + c[i][2] * row[2]) / det;
		}

		float length = std::sqrt(direction[0] * direction[0] + direction[1] * direction[1] + direction[2] * direction[2]);

		if (!std::isfinite(length))
		{
			return UnknownPass;
		}

		if (length < 1e-6f)
		{
			return OrthographicPass;
		}

		uint32_t key = 0;

		for (int i = 0; i < 3; i++)
		{
			key |= (uint32_t)std::lround(direction[i] / length * 64.0f + 64.0f) << (i * 8);
		}

		return key + 2;
	}

	// Pixel shaders cut their holes as (seen in every alpha tested shader of the game, RayTracing_AlphaShaders.txt):
	//   sample r1.xyzw, v1.xyxx, t0.xyzw, s0
	//   mad r0.w, r1.w, <optional vertex alpha or distance fade>, -cb0[62].x      or add r0.w, r1.w, -cb0[62].x
	//   lt r0.w, r0.w, l(0.000000)
	//   discard_nz r0.w
	// where cb0[62].x is g_AlphaTestValue. Reads the texture slot off the disassembly. The optional factors aren't
	// repeated. A few materials blend several textures into the alpha (ThresholdOffset -1), those stay solid.
	std::vector<std::string> SplitOperands(const std::string& line)
	{
		std::vector<std::string> operands;
		size_t space = line.find(' ');
		size_t start = space == std::string::npos ? line.size() : space + 1;
		int depth = 0;
		std::string current;

		for (size_t i = start; i < line.size(); i++)
		{
			char c = line[i];
			depth += c == '(' || c == '[' ? 1 : c == ')' || c == ']' ? -1 : 0;

			if (c == ',' && depth == 0)
			{
				operands.push_back(current);
				current.clear();
			}
			else if (c != ' ' || depth)
			{
				current += c;
			}
		}

		if (!current.empty())
		{
			operands.push_back(current);
		}

		return operands;
	}

	// The register of an operand like r3.xyzw or -r3.w, -1 if it isn't a plain temporary. swizzle = what follows the dot.
	int OperandRegister(const std::string& operand, std::string& swizzle)
	{
		size_t r = 0;

		while (r < operand.size() && (operand[r] == '-' || operand[r] == '|'))
		{
			r++;
		}

		if (r >= operand.size() || operand[r] != 'r')
		{
			return -1;
		}

		char* end = nullptr;
		long value = strtol(operand.c_str() + r + 1, &end, 10);
		swizzle = end && *end == '.' ? std::string(end + 1) : std::string("xyzw");

		while (!swizzle.empty() && swizzle.back() == '|')
		{
			swizzle.pop_back();
		}

		return end == operand.c_str() + r + 1 ? -1 : (int)value;
	}

	// The texture slot a register's alpha comes from, looking back from a line. -1 if it isn't simply a texture's alpha
	// (possibly times another value).
	int TraceAlphaSlot(const std::vector<std::string>& lines, size_t from, int reg, int depth = 0)
	{
		for (size_t i = from; i-- > 0 && depth < 4;)
		{
			std::vector<std::string> operands = SplitOperands(lines[i]);
			std::string destination;

			if (operands.empty() || OperandRegister(operands[0], destination) != reg || destination.find('w') == std::string::npos)
			{
				continue;
			}

			if (lines[i].rfind("sample", 0) == 0)
			{
				// sample rD.xyzw, vN.xyxx, tS.xyzw, sS: the plain UV input (not a transformed one) and an alpha that's the
				// texture's own
				if (operands.size() < 4 || operands[1].rfind('v', 0) != 0 || operands[1].find(".xy") == std::string::npos || operands[2].rfind('t', 0) != 0)
				{
					return -1;
				}

				const std::string& texture = operands[2];
				size_t dot = texture.find('.');
				bool textureAlpha = dot != std::string::npos && texture.size() == dot + 5 && texture[dot + 4] == 'w';

				return textureAlpha ? atoi(texture.c_str() + 1) : -1;
			}

			if (lines[i].rfind("mul ", 0) == 0 && destination == "xyzw" && operands.size() == 3)
			{
				// mul r2.xyzw, r2.xyzw, r3.xxxw: one factor is the texture, the other a tint
				for (size_t source = 1; source <= 2; source++)
				{
					std::string swizzle;
					int sourceReg = OperandRegister(operands[source], swizzle);

					if (sourceReg >= 0 && swizzle.size() == 4 && swizzle[3] == 'w')
					{
						int slot = TraceAlphaSlot(lines, i, sourceReg, depth + 1);

						if (slot >= 0)
						{
							return slot;
						}
					}
				}
			}

			return -1;
		}

		return -1;
	}

	PixelAlpha AnalyzePixelShader(const void* shader)
	{
		PixelAlpha result = { -1, -1 };
		std::vector<uint8_t> code;
		D3DReflectFunc reflect = GetReflect();
		ID3D11ShaderReflection* reflection = nullptr;

		if (!reflect || !ShadowMask::GetPixelShaderCode(shader, code) || FAILED(reflect(code.data(), code.size(), IID_ShaderReflection, reinterpret_cast<void**>(&reflection))) ||
			!reflection)
		{
			return result;
		}

		D3D11_SHADER_INPUT_BIND_DESC bind = {};
		int threshold = -1;

		if (SUCCEEDED(reflection->GetResourceBindingDescByName("$Globals", &bind)) && bind.BindPoint == 0)
		{
			ID3D11ShaderReflectionConstantBuffer* globals = reflection->GetConstantBufferByName("$Globals");
			D3D11_SHADER_BUFFER_DESC bufferDesc = {};
			globals->GetDesc(&bufferDesc);

			for (UINT i = 0; i < bufferDesc.Variables; i++)
			{
				D3D11_SHADER_VARIABLE_DESC variable = {};
				globals->GetVariableByIndex(i)->GetDesc(&variable);

				if (strcmp(variable.Name, "g_AlphaTestValue") == 0 && (variable.uFlags & D3D_SVF_USED) && variable.StartOffset + 4 <= PSGlobalsSize && !(variable.StartOffset % 16))
				{
					threshold = (int)variable.StartOffset;
				}
			}
		}

		reflection->Release();

		if (threshold < 0)
		{
			return result;
		}

		std::string text = DisassembleShader(code);
		std::vector<std::string> lines;
		size_t position = 0;

		while (position < text.size())
		{
			size_t end = text.find('\n', position);
			end = end == std::string::npos ? text.size() : end;
			size_t first = text.find_first_not_of(" \t\r", position);

			if (first != std::string::npos && first < end && text.compare(first, 2, "//") != 0)
			{
				size_t last = text.find_last_not_of(" \t\r", end - 1);
				lines.push_back(text.substr(first, last - first + 1));
			}

			position = end + 1;
		}

		char needle[32];
		snprintf(needle, sizeof(needle), "-cb0[%d].x", threshold / 16);

		for (size_t i = 0; i < lines.size(); i++)
		{
			// add rD, rA.w, -threshold or mad rD, rA.w, factor, -threshold
			if (lines[i].find(needle) == std::string::npos || (lines[i].rfind("add", 0) != 0 && lines[i].rfind("mad", 0) != 0))
			{
				continue;
			}

			std::vector<std::string> operands = SplitOperands(lines[i]);
			std::string swizzle;
			int reg = operands.size() >= 3 ? OperandRegister(operands[1], swizzle) : -1;
			int slot = reg >= 0 && swizzle == "w" ? TraceAlphaSlot(lines, i, reg) : -1;

			if (slot >= 0 && slot < 16)
			{
				result.ThresholdOffset = (int16_t)threshold;
				result.Slot = (int16_t)slot;
			}

			break;
		}

		return result;
	}

	// Fills the item's alpha test fields if the draw's material cuts holes
	void ReadAlphaTest(const uint8_t* state, const LayoutInfo& layout, const ShaderInfo& vertexShader, rt::DrawItem& item)
	{
		item.AlphaTexture = 0;
		item.AlphaThreshold = 0.0f;
		item.AlphaUvScale[0] = item.AlphaUvScale[1] = 1.0f;
		item.TexcoordOffset = 0;

		const void* pixelShader = *reinterpret_cast<const void* const*>(state + StatePixelShader);

		// Without a pixel shader the draw is depth only, solid
		if (!pixelShader || layout.TexcoordOffset < 0)
		{
			return;
		}

		PixelAlpha alpha;

		if (!PixelAlphas.Find(pixelShader, alpha))
		{
			alpha = AnalyzePixelShader(pixelShader);
			PixelAlphas.Insert(pixelShader, alpha);
		}

		if (alpha.ThresholdOffset < 0)
		{
			return;
		}

		// The same shader serves opaque materials with a threshold of 0
		float threshold;
		memcpy(&threshold, state + StatePSGlobals + alpha.ThresholdOffset, sizeof(threshold));
		auto* view = *reinterpret_cast<ID3D11ShaderResourceView* const*>(state + StatePixelTextures + alpha.Slot * 4);

		if (!(threshold > 0.0f) || !view)
		{
			return;
		}

		item.AlphaTexture = AlphaTextures::GetId(view);
		item.AlphaThreshold = threshold;
		item.TexcoordOffset = (uint32_t)layout.TexcoordOffset;

		if (vertexShader.UvScale >= 0)
		{
			memcpy(item.AlphaUvScale, state + StateVSGlobals + vertexShader.UvScale, sizeof(item.AlphaUvScale));
		}
	}

	void ReadWind(const uint8_t* globals, const LayoutInfo& layout, const ShaderInfo& shader, rt::DrawItem& item)
	{
		item.WindFactor = item.WindNoise = 0.0f;
		memset(item.WindGlobal, 0, sizeof(item.WindGlobal));
		item.WindNormalOffset = layout.WindNormalOffset;
		item.WindAOffset = layout.WindAOffset;
		item.WindBOffset = layout.WindBOffset;
		item.WindFlags = layout.WindFlags;

		if (shader.WindFactor < 0 || shader.GlobalWind < 0)
		{
			return;
		}

		memcpy(&item.WindFactor, globals + shader.WindFactor, sizeof(float));

		if (shader.WindNoise >= 0)
		{
			memcpy(&item.WindNoise, globals + shader.WindNoise, sizeof(float));
		}

		if (shader.CurrentTime >= 0)
		{
			memcpy(&WindConstants[0], globals + shader.CurrentTime, sizeof(float));
		}

		memcpy(item.WindGlobal, globals + shader.GlobalWind, sizeof(item.WindGlobal));

		if (shader.WeatherInfo >= 0)
		{
			memcpy(&WindConstants[1], globals + shader.WeatherInfo + 12, sizeof(float));
		}
	}

	void RecordDraw(const uint8_t* state, const uint32_t* args)
	{
		DrawCount++;

		if (AlphaLogState > 0)
		{
			CollectBufferDraw(state, args);
		}

		uint32_t primType = args[0];
		int32_t baseVertex = static_cast<int32_t>(args[1]);
		uint32_t startIndex = args[4];
		uint32_t primCount = args[5];

		if (primType != TopologyTriangleList || !primCount)
		{
			return;
		}

		void* vertexBuffer = *reinterpret_cast<void* const*>(state + StateVertexBuffers);
		void* indexBuffer = *reinterpret_cast<void* const*>(state + StateIndexBuffer);
		void* layout = *reinterpret_cast<void* const*>(state + StateInputLayout);
		void* shader = *reinterpret_cast<void* const*>(state + StateVertexShader);

		if (!vertexBuffer || !indexBuffer || !layout || !shader)
		{
			return;
		}

		LayoutInfo layoutInfo;

		if (!Layouts.Find(layout, layoutInfo) || !layoutInfo.PositionFormat)
		{
			SkippedFormat++;

			return;
		}

		if (layoutInfo.Skinned && SkinnedLogState == 2)
		{
			std::lock_guard lock(SkinnedLogMutex);
			SkinnedEntry& entry = SkinnedDraws[{ shader, layout }];
			entry.Draws++;
			entry.Triangles += primCount;
			entry.Stride = *reinterpret_cast<const uint32_t*>(state + StateVertexStrides);
		}

		if (layoutInfo.Skinned && !layoutInfo.SkinSupported)
		{
			SkippedSkinned++;

			return;
		}

		uint32_t vertexId = 0;
		uint32_t indexId = 0;

		SimulatedShadow* simulated = nullptr;

		if (!BufferIds.Find(vertexBuffer, vertexId) && (!Simulated.Find(vertexBuffer, simulated) || simulated->DynamicIndices || layoutInfo.PositionFormat != DXGI_FORMAT_R32G32B32_FLOAT))
		{
			SkippedUncaptured++;

			return;
		}

		if (!BufferIds.Find(indexBuffer, indexId))
		{
			if (simulated)
			{
				RequestIndexCapture(static_cast<const uint8_t*>(indexBuffer));
				SimulatedWaiting++;
			}
			else
			{
				SkippedUncaptured++;
			}

			return;
		}

		ShaderInfo shaderInfo;
		bool shaderKnown = Shaders.Find(shader, shaderInfo);

		if (!shaderKnown || shaderInfo.World < 0)
		{
			SkippedNoWorld++;
			ThreadFrame& frame = GetThreadFrame();
			AcquireSRWLockExclusive(&frame.Lock);
			uint32_t i = 0;

			while (i < frame.NoWorldCount && frame.NoWorldShaders[i] != shader)
			{
				i++;
			}

			if (i < frame.NoWorldCount)
			{
				frame.NoWorldDraws[i]++;
			}
			else if (i < MaxNoWorldShaders)
			{
				frame.NoWorldShaders[i] = shader;
				frame.NoWorldDraws[i] = 1;
				frame.NoWorldCount++;
			}

			ReleaseSRWLockExclusive(&frame.Lock);

			return;
		}

		const uint8_t* globals = state + StateVSGlobals;

		if (shaderInfo.EarthCurvature >= 0 && shaderInfo.EarthCurvatureUp >= 0)
		{
			memcpy(EarthCurvature, globals + shaderInfo.EarthCurvature, 16);
			memcpy(EarthCurvature + 4, globals + shaderInfo.EarthCurvatureUp, 16);
			EarthCurvatureValid = true;
		}

		rt::DrawItem item;
		item.Flags = 0;
		item.VertexBuffer = vertexId;
		item.IndexBuffer = indexId;
		item.VertexOffset = *reinterpret_cast<const uint32_t*>(state + StateVertexOffsets);
		item.VertexStride = *reinterpret_cast<const uint32_t*>(state + StateVertexStrides);
		item.StartIndex = startIndex;
		item.IndexCount = primCount * 3;
		item.BaseVertex = baseVertex;
		item.IndexFormat = (uint16_t)*reinterpret_cast<const uint32_t*>(state + StateIndexFormat);
		item.PositionFormat = layoutInfo.PositionFormat;
		memcpy(item.World, globals + shaderInfo.World, sizeof(item.World));
		uint32_t pass = PassKey(globals, shaderInfo, item.World);
		item.Flags = (pass == OrthographicPass ? rt::DrawItemOrthographic : 0u) |
			(ReadRenderState(state, RenderStateAlphaTest) ? rt::DrawItemAlphaTest : 0u) |
			(ReadRenderState(state, RenderStateColorWriteMask0) ? rt::DrawItemColorWrite : 0u) |
			(ReadRenderState(state, RenderStateDepthWrite) ? rt::DrawItemDepthWrite : 0u);

		// Blended draws are transparent (light glow cards, smoke) and cast no shadow in the game either
		if (ReadRenderState(state, RenderStateBlendEnable0))
		{
			SkippedBlended++;

			return;
		}

		if (AlphaLogState > 0)
		{
			CollectAlphaDraw(state, shader, layout, item, layoutInfo.Skinned);
		}

		ReadAlphaTest(state, layoutInfo, shaderInfo, item);
		ReadWind(globals, layoutInfo, shaderInfo, item);

		if (simulated)
		{
			if (item.VertexStride == SimulationStride && item.VertexOffset == 0)
			{
				ThreadFrame& frame = GetThreadFrame();
				AcquireSRWLockExclusive(&frame.Lock);
				frame.SimulatedItems.push_back({ item, simulated });
				ReleaseSRWLockExclusive(&frame.Lock);
			}

			return;
		}

		if (layoutInfo.Skinned)
		{
			const ConstantShadow* bones = FindBoundConstants(state, BonesSlot, BonesSize);
			const ConstantShadow* constants = FindBoundConstants(state, SkinConstantsSlot, SkinConstantsSize);

			if (!bones || !constants)
			{
				SkippedNoBones++;

				return;
			}

			ThreadFrame& frame = GetThreadFrame();
			AcquireSRWLockExclusive(&frame.Lock);

			if (frame.SkinnedItems.size() < rt::MaxSkinnedItems)
			{
				rt::SkinnedItem& skinned = frame.SkinnedItems.emplace_back();
				skinned.Base = item;
				frame.SkinnedPasses.push_back(pass);
				memcpy(&skinned.PositionScale, constants->Data, sizeof(float));
				memcpy(skinned.IndexOffset, layoutInfo.IndexOffset, sizeof(skinned.IndexOffset));
				memcpy(skinned.WeightOffset, layoutInfo.WeightOffset, sizeof(skinned.WeightOffset));
				skinned.Reserved[0] = skinned.Reserved[1] = 0;
				memcpy(skinned.Bones, bones->Data, BonesSize);
			}

			ReleaseSRWLockExclusive(&frame.Lock);

			return;
		}

		bool hasCamera = shaderInfo.EyeXAxis >= 0 && shaderInfo.EyeYAxis >= 0 && shaderInfo.EyeZAxis >= 0 && shaderInfo.EyeWorldPosition >= 0;
		Capture::Camera camera = {};

		if (hasCamera)
		{
			memcpy(camera.Right, globals + shaderInfo.EyeXAxis, sizeof(camera.Right));
			memcpy(camera.Up, globals + shaderInfo.EyeYAxis, sizeof(camera.Up));
			memcpy(camera.Forward, globals + shaderInfo.EyeZAxis, sizeof(camera.Forward));
			memcpy(camera.Eye, globals + shaderInfo.EyeWorldPosition, sizeof(camera.Eye));
		}

		// Meshes placed at their pass' eye follow the camera (the sky dome, also mirrored by the reflection pass). As
		// geometry they enclose the camera and shadow everything, so their vertex buffer is skipped in every pass from
		// then on, including the ones without camera fields
		uint8_t attached = 0;

		if (CameraAttached.Find(vertexBuffer, attached))
		{
			SkippedCameraAttached++;

			return;
		}

		if (hasCamera)
		{
			float dx = item.World[3] - camera.Eye[0];
			float dy = item.World[7] - camera.Eye[1];
			float dz = item.World[11] - camera.Eye[2];

			if (dx * dx + dy * dy + dz * dz < 0.1f * 0.1f)
			{
				CameraAttached.Insert(vertexBuffer, 1);
				SkippedCameraAttached++;

				return;
			}
		}

		ThreadFrame& frame = GetThreadFrame();
		AcquireSRWLockExclusive(&frame.Lock);

		uint32_t cameraIndex = 0xFF;

		if (hasCamera)
		{
			uint32_t i = 0;

			while (i < frame.CameraCount && memcmp(&frame.Cameras[i].Camera, &camera, sizeof(camera)) != 0)
			{
				i++;
			}

			if (i < frame.CameraCount)
			{
				frame.Cameras[i].Draws++;
				cameraIndex = i;
			}
			else if (i < MaxFrameCameras)
			{
				frame.Cameras[i] = { camera, 1 };
				frame.CameraCount++;
				cameraIndex = i;
			}
		}

		if (frame.Items.size() < MaxThreadItems)
		{
			frame.Items.push_back(item);
			frame.ItemCameras.push_back((uint8_t)cameraIndex);
			frame.ItemPasses.push_back(pass);
		}

		ReleaseSRWLockExclusive(&frame.Lock);
	}

	// args = DrawIndexed's stack arguments: primType, baseVertex, ?, ?, startIndex, primCount
	void __stdcall OnDrawIndexed(const uint8_t* state, const uint32_t* args)
	{
		ShadowMask::OnDrawIndexed(state);

		if (!Enabled)
		{
			return;
		}

		LARGE_INTEGER start;
		LARGE_INTEGER end;
		QueryPerformanceCounter(&start);
		RecordDraw(state, args);
		QueryPerformanceCounter(&end);
		HookTicks += end.QuadPart - start.QuadPart;
	}

	__declspec(naked) void DrawIndexedStub()
	{
		__asm
		{
			pushad
			pushfd
			// pushad + pushfd = 36 bytes, then the return address
			lea eax, [esp + 40]
			push eax
			push ecx
			call OnDrawIndexed
			popfd
			popad

			push ebp
			mov ebp, esp
			push esi
			mov esi, [ebp + 8]
			jmp DrawIndexedJumpBack
		}
	}

	void MergeAlphaTest(rt::DrawItem& target, const rt::DrawItem& source)
	{
		if (source.AlphaTexture)
		{
			target.AlphaTexture = source.AlphaTexture;
			target.AlphaThreshold = source.AlphaThreshold;
			target.TexcoordOffset = source.TexcoordOffset;
			memcpy(target.AlphaUvScale, source.AlphaUvScale, sizeof(target.AlphaUvScale));
		}
	}

	// A pass with a shader without wind (depth only) can draw it first. The main view's values win: which pass comes first
	// changes per frame, the choice mustn't.
	void MergeWind(rt::DrawItem& target, const rt::DrawItem& source)
	{
		bool sourceHasWind = source.WindFactor || source.WindNoise;

		if ((!target.WindFactor && !target.WindNoise) || ((source.Flags & rt::DrawItemMainView) && sourceHasWind))
		{
			target.WindFactor = source.WindFactor;
			target.WindNoise = source.WindNoise;
			memcpy(target.WindGlobal, source.WindGlobal, sizeof(target.WindGlobal));
		}
	}

	// A skinned draw's copy in one pass, the main view is only known after all of them were merged
	struct SkinnedPass
	{
		size_t Index;
		uint32_t Pass;
		float WindFactor;
		float WindNoise;
		float WindGlobal[4];
	};

	// Without the flags and alpha test fields
	uint64_t HashItem(const rt::DrawItem& item)
	{
		const uint8_t* bytes = reinterpret_cast<const uint8_t*>(&item);
		uint64_t hash = 1469598103934665603ull;

		for (size_t i = 0; i < offsetof(rt::DrawItem, Flags); i++)
		{
			hash = (hash ^ bytes[i]) * 1099511628211ull;
		}

		return hash;
	}
}

namespace Capture
{
	bool ReadCamera(const uint8_t* state, Camera& camera)
	{
		const void* shader = *reinterpret_cast<const void* const*>(state + StateVertexShader);
		ShaderInfo info;

		if (!shader || !Shaders.Find(shader, info) || info.EyeXAxis < 0 || info.EyeYAxis < 0 || info.EyeZAxis < 0 || info.EyeWorldPosition < 0)
		{
			return false;
		}

		const uint8_t* globals = state + StateVSGlobals;
		memcpy(camera.Right, globals + info.EyeXAxis, sizeof(camera.Right));
		memcpy(camera.Up, globals + info.EyeYAxis, sizeof(camera.Up));
		memcpy(camera.Forward, globals + info.EyeZAxis, sizeof(camera.Forward));
		memcpy(camera.Eye, globals + info.EyeWorldPosition, sizeof(camera.Eye));

		return camera.Forward[0] != 0.0f || camera.Forward[1] != 0.0f || camera.Forward[2] != 0.0f;
	}

	void GetWind(float constants[2])
	{
		memcpy(constants, WindConstants, sizeof(WindConstants));
	}

	bool GetEarthCurvature(float params[4], float up[4])
	{
		memcpy(params, EarthCurvature, 16);
		memcpy(up, EarthCurvature + 4, 16);

		return EarthCurvatureValid;
	}

	void RequestSkinnedLog()
	{
		InterlockedCompareExchange(&SkinnedLogState, 1, 0);
	}

	void OnPresent()
	{
		std::vector<const uint8_t*> fresh;

		{
			std::lock_guard lock(IndexQueueMutex);

			if (IndexQueue.empty() && IndexCopies.empty())
			{
				return;
			}

			fresh.swap(IndexQueue);
		}

		ID3D11DeviceContext* context = nullptr;

		for (const uint8_t* buffer : fresh)
		{
			uint8_t requested = 0;
			auto* d3dBuffer = *reinterpret_cast<ID3D11Buffer* const*>(buffer + 12);

			// Released meanwhile
			if (!IndexRequests.Find(buffer, requested) || !d3dBuffer)
			{
				continue;
			}

			D3D11_BUFFER_DESC desc = {};
			d3dBuffer->GetDesc(&desc);
			D3D11_BUFFER_DESC stagingDesc = {};
			stagingDesc.ByteWidth = desc.ByteWidth;
			stagingDesc.Usage = D3D11_USAGE_STAGING;
			stagingDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
			ID3D11Device* device = nullptr;
			d3dBuffer->GetDevice(&device);
			ID3D11Buffer* staging = nullptr;

			if (SUCCEEDED(device->CreateBuffer(&stagingDesc, nullptr, &staging)))
			{
				if (!context)
				{
					device->GetImmediateContext(&context);
				}

				context->CopyResource(staging, d3dBuffer);
				IndexCopies.push_back({ buffer, staging, desc.ByteWidth });
			}

			device->Release();
		}

		if (IndexCopies.empty())
		{
			if (context)
			{
				context->Release();
			}

			return;
		}

		if (!context)
		{
			ID3D11Device* device = nullptr;
			IndexCopies.front().Staging->GetDevice(&device);
			device->GetImmediateContext(&context);
			device->Release();
		}

		std::erase_if(IndexCopies, [&](IndexCopy& copy)
		{
			uint8_t requested = 0;
			bool done = !IndexRequests.Find(copy.Buffer, requested);

			if (!done)
			{
				D3D11_MAPPED_SUBRESOURCE mapped;
				HRESULT result = context->Map(copy.Staging, 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &mapped);

				if (result == DXGI_ERROR_WAS_STILL_DRAWING)
				{
					return false;
				}

				if (SUCCEEDED(result))
				{
					uint32_t id = Bridge::AddGeometry(rt::GeoIndexBuffer, mapped.pData, copy.Size);
					context->Unmap(copy.Staging, 0);

					// The backlog is full, again next frame
					if (!id)
					{
						return false;
					}

					BufferIds.Insert(copy.Buffer, id);
				}
			}

			copy.Staging->Release();

			return true;
		});

		context->Release();
	}

	void RequestAlphaLog()
	{
		InterlockedCompareExchange(&AlphaLogState, AlphaLogFrames + 1, 0);
	}

	void SetEnabled(bool enabled)
	{
		Enabled = enabled;
	}

	bool Install()
	{
		// The originals are thiscall, the hooks fastcall with an unused edx (same stack layout and cleanup)
		CreateVertexBuffer = reinterpret_cast<CreateVertexBufferFunc>(cp::Patch::Call(CreateVertexBufferCallAddr, &CreateVertexBufferHook));

		for (uintptr_t address : CreateIndexBufferCallAddrs)
		{
			auto original = reinterpret_cast<CreateIndexBufferFunc>(cp::Patch::Call(address, &CreateIndexBufferHook));
			CreateIndexBuffer = original ? original : CreateIndexBuffer;
		}

		CreateInputLayout = reinterpret_cast<CreateInputLayoutFunc>(cp::Patch::Call(CreateInputLayoutCallAddr, &CreateInputLayoutHook));
		CreateVertexShader2 = reinterpret_cast<CreateVertexShader2Func>(cp::Patch::Call(CreateVertexShader2CallAddr, &CreateVertexShader2Hook));

		// jmp rel32 to sub_96CFE0 -> jmp to the hook
		uint8_t expectedJump[5] = { 0xE9 };
		int32_t expectedRel = (int32_t)(CreateVertexShaderAddr - (CreateVertexShaderJumpAddr + 5));
		memcpy(expectedJump + 1, &expectedRel, 4);
		uint8_t jump[5] = { 0xE9 };
		int32_t rel = (int32_t)(reinterpret_cast<uintptr_t>(&CreateVertexShaderHook) - (CreateVertexShaderJumpAddr + 5));
		memcpy(jump + 1, &rel, 4);
		bool shaderOk = CreateVertexShader2 && cp::Api->PatchBytes(cp::Self, CreateVertexShaderJumpAddr, expectedJump, jump, sizeof(jump));

		uintptr_t expected = BufferReleaseOriginal;
		uintptr_t release = reinterpret_cast<uintptr_t>(&BufferReleaseHook);
		bool releaseOk = cp::Api->PatchBytes(cp::Self, BufferReleaseSlotAddr, &expected, &release, sizeof(release));

		bool drawOk = cp::Patch::Jump(DrawIndexedAddr, DrawIndexedSize, &DrawIndexedStub, { 0x55, 0x8B, 0xEC, 0x56, 0x8B, 0x75, 0x08 });

		// Bone palettes, optional: without them skinned draws are skipped. The Unmaps first, a redirected Map without its
		// Unmap copy would leave the game's buffers empty.
		bool unmapOk = true;

		for (uintptr_t address : UnmapCallAddrs)
		{
			auto original = reinterpret_cast<UnmapFunc>(cp::Patch::Call(address, &UnmapHook));
			UnmapOriginal = original ? original : UnmapOriginal;
			unmapOk &= original != nullptr;
		}

		MapOriginal = unmapOk ? reinterpret_cast<MapFunc>(cp::Patch::Call(MapCallAddr, &MapHook)) : nullptr;

		if (!MapOriginal)
		{
			cp::LogError("Ray tracing: constant buffer hooks failed (Unmap %d), skinned meshes won't be ray traced", unmapOk);
		}

		// Only for the Save view report
		ClothUpdateOriginal = reinterpret_cast<UpdateSubMeshFunc>(cp::Patch::Call(ClothUpdateCallAddr, &ClothUpdateHook));
		SoftBodyUpdateOriginal = reinterpret_cast<UpdateSubMeshFunc>(cp::Patch::Call(SoftBodyUpdateCallAddr, &SoftBodyUpdateHook));

		// Simulated geometry, optional. The unlocks first: a redirected lock without its unlock's copy would leave the
		// game's buffers empty.
		bool simulationOk = true;

		for (uintptr_t address : SimulationUnlockCallAddrs)
		{
			auto original = reinterpret_cast<SimulationUnlockFunc>(cp::Patch::Call(address, &SimulationUnlockHook));
			SimulationUnlockOriginal = original ? original : SimulationUnlockOriginal;
			simulationOk &= original != nullptr;
		}

		for (uintptr_t address : SimulationLockCallAddrs)
		{
			auto original = simulationOk ? reinterpret_cast<SimulationLockFunc>(cp::Patch::Call(address, &SimulationLockHook)) : nullptr;
			SimulationLockOriginal = original ? original : SimulationLockOriginal;
			simulationOk &= original != nullptr;
		}

		if (!simulationOk)
		{
			cp::LogError("Ray tracing: simulation buffer hooks failed, cloth won't be ray traced");
		}

		if (!GetReflect())
		{
			cp::LogError("Ray tracing: D3DReflect is unavailable (d3dcompiler_47.dll), no draw can be placed");
		}

		if (!CreateVertexBuffer || !CreateIndexBuffer || !CreateInputLayout || !shaderOk || !releaseOk || !drawOk)
		{
			cp::LogError("Ray tracing: hooks failed (vertex buffers %d, index buffers %d, layouts %d, shaders %d, release %d, draws %d)",
				CreateVertexBuffer != nullptr, CreateIndexBuffer != nullptr, CreateInputLayout != nullptr, shaderOk, releaseOk, drawOk);

			return false;
		}

		return true;
	}

	bool TakeFrame(std::vector<rt::DrawItem>& items, std::vector<rt::SkinnedItem>& skinned, std::vector<rt::DynamicItem>& dynamicItems, std::vector<float>& dynamicPositions,
		Camera& camera, Stats& stats, const float* referenceEye, std::vector<CameraInfo>& cameras, std::vector<std::string>* noWorldShaders)
	{
		// Retired before this frame's lists were taken: anything still pointing at them is in those lists
		std::vector<SimulatedShadow*> retired;

		{
			std::lock_guard lock(RetiredShadowsMutex);
			retired.swap(RetiredShadows);
		}

		static std::unordered_set<const SimulatedShadow*> simulatedSeen;
		simulatedSeen.clear();
		dynamicItems.clear();
		dynamicPositions.clear();

		static std::vector<rt::DrawItem> captured;
		static std::vector<uint8_t> capturedCameras;
		static std::vector<uint32_t> capturedPasses;
		// Item hash -> index in items
		static std::unordered_map<uint64_t, size_t> seen;
		// Skinned item hash -> index in skinned
		static std::unordered_map<uint64_t, size_t> skinnedSeen;
		// Every skinned draw that went into skinned
		static std::vector<SkinnedPass> skinnedPasses;

		skinned.clear();
		skinnedSeen.clear();
		skinnedPasses.clear();
		captured.clear();
		capturedCameras.clear();
		capturedPasses.clear();
		cameras.clear();

		std::vector<std::pair<const void*, uint32_t>> noWorld;

		{
			std::lock_guard threadsLock(ThreadsMutex);

			for (ThreadFrame* frame : Threads)
			{
				AcquireSRWLockExclusive(&frame->Lock);

				// Merge the thread's cameras into the frame's, remapping its item camera indices
				uint8_t remap[MaxFrameCameras];

				for (uint32_t i = 0; i < frame->CameraCount; i++)
				{
					const CameraEntry& entry = frame->Cameras[i];
					size_t j = 0;

					while (j < cameras.size() && memcmp(&cameras[j].Camera, &entry.Camera, sizeof(entry.Camera)) != 0)
					{
						j++;
					}

					if (j == cameras.size() && cameras.size() < 255)
					{
						cameras.push_back({ entry.Camera, 0, { FLT_MAX, FLT_MAX, FLT_MAX }, { -FLT_MAX, -FLT_MAX, -FLT_MAX } });
					}

					remap[i] = j < cameras.size() ? (uint8_t)j : 0xFF;

					if (j < cameras.size())
					{
						cameras[j].Draws += entry.Draws;
					}
				}

				captured.insert(captured.end(), frame->Items.begin(), frame->Items.end());

				for (uint8_t index : frame->ItemCameras)
				{
					capturedCameras.push_back(index < frame->CameraCount ? remap[index] : 0xFF);
				}

				capturedPasses.insert(capturedPasses.end(), frame->ItemPasses.begin(), frame->ItemPasses.end());

				for (uint32_t i = 0; i < frame->NoWorldCount; i++)
				{
					auto it = std::find_if(noWorld.begin(), noWorld.end(), [&](const auto& entry) { return entry.first == frame->NoWorldShaders[i]; });

					if (it != noWorld.end())
					{
						it->second += frame->NoWorldDraws[i];
					}
					else
					{
						noWorld.push_back({ frame->NoWorldShaders[i], frame->NoWorldDraws[i] });
					}
				}

				// The same skinned draw in several passes: same mesh, transform and pose (hashed on the first bones)
				for (size_t itemIndex = 0; itemIndex < frame->SkinnedItems.size(); itemIndex++)
				{
					const rt::SkinnedItem& item = frame->SkinnedItems[itemIndex];
					const uint8_t* bytes = reinterpret_cast<const uint8_t*>(&item);
					uint64_t hash = 1469598103934665603ull;

					for (size_t i = 0; i < offsetof(rt::SkinnedItem, Bones) + 2 * sizeof(item.Bones[0]); i++)
					{
						// The flags and alpha test fields differ between the passes
						if (i < offsetof(rt::DrawItem, Flags) || i >= sizeof(rt::DrawItem))
						{
							hash = (hash ^ bytes[i]) * 1099511628211ull;
						}
					}

					auto [entry, fresh] = skinnedSeen.try_emplace(hash, skinned.size());

					if (fresh && skinned.size() < rt::MaxSkinnedItems)
					{
						skinned.push_back(item);
					}
					else if (!fresh && entry->second < skinned.size())
					{
						rt::DrawItem& existing = skinned[entry->second].Base;

						if (!existing.AlphaTexture)
						{
							MergeAlphaTest(existing, item.Base);
						}

						MergeWind(existing, item.Base);
						existing.Flags |= item.Base.Flags;
					}

					if (entry->second < skinned.size())
					{
						SkinnedPass& skinnedPass = skinnedPasses.emplace_back();
						skinnedPass.Index = entry->second;
						skinnedPass.Pass = frame->SkinnedPasses[itemIndex];
						skinnedPass.WindFactor = item.Base.WindFactor;
						skinnedPass.WindNoise = item.Base.WindNoise;
						memcpy(skinnedPass.WindGlobal, item.Base.WindGlobal, sizeof(skinnedPass.WindGlobal));
					}
				}

				// One instance per buffer whichever passes drew it. Only the position of each vertex goes to the worker.
				for (const auto& [item, shadow] : frame->SimulatedItems)
				{
					uint32_t count = shadow->Size / SimulationStride;

					if (!simulatedSeen.insert(shadow).second || !count || dynamicItems.size() >= rt::MaxDynamicItems ||
						(dynamicPositions.size() + (size_t)count * 3) * sizeof(float) > rt::DynamicDataSize)
					{
						continue;
					}

					rt::DynamicItem& dynamic = dynamicItems.emplace_back();
					dynamic.Base = item;
					dynamic.PositionOffset = (uint32_t)(dynamicPositions.size() * sizeof(float));
					dynamic.VertexCount = count;
					size_t start = dynamicPositions.size();
					dynamicPositions.resize(start + (size_t)count * 3);

					for (uint32_t i = 0; i < count; i++)
					{
						memcpy(&dynamicPositions[start + (size_t)i * 3], shadow->Data + (size_t)i * SimulationStride, 12);
					}
				}

				frame->SimulatedItems.clear();
				frame->SkinnedItems.clear();
				frame->SkinnedPasses.clear();
				frame->Items.clear();
				frame->ItemCameras.clear();
				frame->ItemPasses.clear();
				frame->CameraCount = 0;
				frame->NoWorldCount = 0;
				ReleaseSRWLockExclusive(&frame->Lock);
			}
		}

		if (noWorldShaders)
		{
			noWorldShaders->clear();
			std::sort(noWorld.begin(), noWorld.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
			std::lock_guard lock(ShaderNamesMutex);

			for (const auto& [shader, draws] : noWorld)
			{
				auto it = NoWorldShaderNames.find(shader);
				noWorldShaders->push_back(std::to_string(draws) + " draws, " + (it != NoWorldShaderNames.end() ? it->second : std::string("(not reflected)")));
			}
		}

		// Translation (column 3 of the row-major 3x4) range per camera
		for (size_t i = 0; i < captured.size(); i++)
		{
			if (capturedCameras[i] >= cameras.size())
			{
				continue;
			}

			CameraInfo& info = cameras[capturedCameras[i]];

			for (int axis = 0; axis < 3; axis++)
			{
				float value = captured[i].World[axis * 4 + 3];
				info.Min[axis] = std::min(info.Min[axis], value);
				info.Max[axis] = std::max(info.Max[axis], value);
			}
		}

		const CameraInfo* best = nullptr;
		float bestDistance = FLT_MAX;

		for (const CameraInfo& info : cameras)
		{
			if (referenceEye)
			{
				float dx = info.Camera.Eye[0] - referenceEye[0];
				float dy = info.Camera.Eye[1] - referenceEye[1];
				float dz = info.Camera.Eye[2] - referenceEye[2];
				float distance = dx * dx + dy * dy + dz * dz;

				// Ties (several passes from the same eye) go to the one with the most draws
				if (!best || distance < bestDistance - 0.01f || (distance < bestDistance + 0.01f && info.Draws > best->Draws))
				{
					best = &info;
					bestDistance = distance;
				}
			}
			else if (!best || info.Draws > best->Draws)
			{
				best = &info;
			}
		}

		// The main view is the perspective pass with the most draws. Its draws are flagged, the worker leaves out
		// other passes' draws that are another LOD of an object it drew. Only the worker knows the meshes' bounds: an
		// object made of several meshes shares one transform (the ship), so the transform alone can't tell another LOD
		// from another part (that left out the masts and the cabin glass whenever the main view didn't draw them).
		static std::unordered_map<uint32_t, uint32_t> passDraws;
		passDraws.clear();

		for (uint32_t pass : capturedPasses)
		{
			passDraws[pass]++;
		}

		uint32_t mainPass = UnknownPass;
		uint32_t mainDraws = 0;

		for (const auto& [pass, draws] : passDraws)
		{
			if (pass != UnknownPass && pass != OrthographicPass && draws > mainDraws)
			{
				mainPass = pass;
				mainDraws = draws;
			}
		}

		for (const SkinnedPass& skinnedPass : skinnedPasses)
		{
			if (mainPass != UnknownPass && skinnedPass.Pass == mainPass)
			{
				rt::DrawItem& base = skinned[skinnedPass.Index].Base;
				base.Flags |= rt::DrawItemMainView;

				// As MergeWind
				if (skinnedPass.WindFactor || skinnedPass.WindNoise)
				{
					base.WindFactor = skinnedPass.WindFactor;
					base.WindNoise = skinnedPass.WindNoise;
					memcpy(base.WindGlobal, skinnedPass.WindGlobal, sizeof(base.WindGlobal));
				}
			}
		}

		items.clear();
		seen.clear();
		uint32_t otherViews = 0;

		for (size_t i = 0; i < captured.size(); i++)
		{
			// Only the main view and the orthographic shadow cascades: the game's shadows come from the cascades, the
			// main view has the detailed geometry. Other perspective views (the water reflection) draw their own,
			// lower detail versions of things, like the stern lanterns' glow as opaque quads (square shadows).
			uint32_t pass = capturedPasses[i];

			if (mainPass != UnknownPass && pass != mainPass && pass != OrthographicPass && pass != UnknownPass)
			{
				otherViews++;
				continue;
			}

			rt::DrawItem item = captured[i];
			item.Flags |= mainPass != UnknownPass && capturedPasses[i] == mainPass ? rt::DrawItemMainView : 0;
			auto [entry, fresh] = seen.try_emplace(HashItem(item), items.size());

			if (fresh)
			{
				items.push_back(item);
			}
			else
			{
				rt::DrawItem& existing = items[entry->second];

				// A pass that cuts holes wins over one drawing the mesh solid, the main view's texture over a cascade's
				// smaller copy. Which thread's draw comes first changes per frame, the choice mustn't.
				if (!existing.AlphaTexture || ((item.Flags & rt::DrawItemMainView) && item.AlphaTexture))
				{
					MergeAlphaTest(existing, item);
				}

				MergeWind(existing, item);
				existing.Flags |= item.Flags;
			}
		}

		LONG skinnedLog = SkinnedLogState;

		if (skinnedLog == 2)
		{
			LogSkinnedDraws();
			SkinnedLogState = 0;
		}
		else if (skinnedLog == 1)
		{
			SkinnedLogState = 2;
		}

		LONG alphaLog = AlphaLogState;

		if (alphaLog == 1)
		{
			WriteAlphaLog();
			WriteBufferDrawLog();
		}

		if (alphaLog > 0)
		{
			AlphaLogState = alphaLog - 1;
		}

		LARGE_INTEGER frequency;
		QueryPerformanceFrequency(&frequency);
		stats.HookMs = (float)(HookTicks.exchange(0) * 1000.0 / frequency.QuadPart);
		stats.Draws = DrawCount.exchange(0);
		stats.Captured = (uint32_t)captured.size();
		stats.SkippedSkinned = SkippedSkinned.exchange(0);
		stats.SkippedUncaptured = SkippedUncaptured.exchange(0);
		stats.SkippedFormat = SkippedFormat.exchange(0);
		stats.SkippedNoWorld = SkippedNoWorld.exchange(0);
		stats.SkippedCameraAttached = SkippedCameraAttached.exchange(0);
		stats.SkippedNoBones = SkippedNoBones.exchange(0);
		stats.SkippedBlended = SkippedBlended.exchange(0);
		stats.SkippedOtherViews = otherViews;
		stats.MainPassDraws = mainDraws;
		stats.Passes = (uint32_t)passDraws.size();
		stats.Skinned = (uint32_t)skinned.size();
		stats.Simulated = (uint32_t)dynamicItems.size();
		stats.SimulatedWaiting = SimulatedWaiting.exchange(0);

		for (SimulatedShadow* shadow : retired)
		{
			free(shadow->Data);
			delete shadow;
		}
		stats.ShadersReflected = ShadersReflected;
		stats.ShadersWithWorld = ShadersWithWorld;
		stats.ShadersWithCamera = ShadersWithCamera;

		if (best)
		{
			camera = best->Camera;
		}

		return best != nullptr;
	}
}
