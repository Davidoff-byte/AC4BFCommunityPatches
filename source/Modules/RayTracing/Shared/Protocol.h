#pragma once

// Shared between the RayTracing module (x86, in the game) and RayTracingWorker.exe (x64, DXR). NVIDIA's driver doesn't
// expose DXR to 32-bit processes, so the ray tracing runs in the worker and the module streams everything it needs
// over shared memory. Plain fixed size types only, the layout has to be identical in both bitnesses.
//
// Two channels, named after the game's process id so two game instances never share them:
// - Geometry ring: static vertex and index buffer contents, captured when the game creates the buffers, and release
//   records when it destroys them. Single producer (the module's staging thread), single consumer (the worker).
// - Frame block: per frame draw list and camera, written by the module at Present when the worker has consumed the
//   previous one (Consumed == Frame), plus the worker's status and stats written back for the module's panel.

#include <Windows.h>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace rt
{
	constexpr uint32_t ProtocolVersion = 13;

	// "Local\CP_RT_<name>_<game pid>"
	inline void MakeName(wchar_t* output, size_t size, const wchar_t* name, uint32_t gamePid)
	{
		_snwprintf_s(output, size, _TRUNCATE, L"Local\\CP_RT_%s_%u", name, gamePid);
	}

	// ---- Geometry ring

	constexpr uint32_t GeoMagic = 0x4F454752; // 'RGEO'
	constexpr uint32_t GeoDataOffset = 64;
	constexpr uint32_t GeoCapacity = 64u << 20;
	constexpr uint32_t GeoMappingSize = GeoDataOffset + GeoCapacity;

	enum GeoOp : uint16_t
	{
		GeoData = 1,
		GeoRelease = 2,
		// Padding to the end of the ring, the next record starts at offset 0
		GeoSkip = 3,
	};

	enum GeoType : uint16_t
	{
		GeoVertexBuffer = 0,
		GeoIndexBuffer = 1,
		// The alpha of an alpha tested material: TextureHeader, then the mips, largest first, rows without padding
		GeoTexture = 2,
	};

	struct TextureHeader
	{
		uint32_t Width;
		uint32_t Height;
		uint32_t Mips;
		// DXGI_FORMAT the texture is read with
		uint32_t Format;
	};

	// Bytes of a row of blocks or pixels of a mip, 0 for a format alpha tested textures aren't expected to use
	inline uint32_t TextureRowBytes(uint32_t format, uint32_t width)
	{
		switch (format)
		{
		case 71: // BC1_UNORM
		case 72: // BC1_UNORM_SRGB
			return (width + 3) / 4 * 8;
		case 74: // BC2_UNORM
		case 75: // BC2_UNORM_SRGB
		case 77: // BC3_UNORM
		case 78: // BC3_UNORM_SRGB
			return (width + 3) / 4 * 16;
		case 28: // R8G8B8A8_UNORM
		case 29: // R8G8B8A8_UNORM_SRGB
		case 87: // B8G8R8A8_UNORM
		case 91: // B8G8R8A8_UNORM_SRGB
			return width * 4;
		default:
			return 0;
		}
	}

	inline uint32_t TextureRows(uint32_t format, uint32_t height)
	{
		return format >= 71 && format <= 78 ? (height + 3) / 4 : height;
	}

#pragma pack(push, 4)
	// 16 bytes, GeoData is followed by Size payload bytes
	struct GeoRecord
	{
		uint32_t Magic;
		uint16_t Op;
		uint16_t Type;
		uint32_t Id;
		uint32_t Size;
	};

	struct GeoHeader
	{
		// Monotonic byte counts, the physical offset is the count modulo GeoCapacity
		volatile int64_t WritePos;
		volatile int64_t ReadPos;
		uint32_t Capacity;
		uint32_t Padding;
	};
#pragma pack(pop)

	inline uint32_t Align16(uint32_t value)
	{
		return (value + 15u) & ~15u;
	}

	struct GeoRing
	{
		GeoHeader* Header = nullptr;
		uint8_t* Data = nullptr;

		void Attach(void* base)
		{
			Header = static_cast<GeoHeader*>(base);
			Data = static_cast<uint8_t*>(base) + GeoDataOffset;
		}

		// Producer. False if the record can't fit right now, the caller waits and retries.
		bool TryWrite(uint16_t op, uint16_t type, uint32_t id, const void* payload, uint32_t size)
		{
			const uint32_t total = Align16(sizeof(GeoRecord) + (op == GeoData ? size : 0));
			int64_t write = InterlockedCompareExchange64(&Header->WritePos, 0, 0);
			uint32_t offset = (uint32_t)(write % GeoCapacity);

			// A record never wraps, the rest of the ring is skipped instead. The skip is part of the space check.
			const uint32_t pad = offset + total > GeoCapacity ? GeoCapacity - offset : 0;

			if (pad + total > GeoCapacity)
			{
				return false;
			}

			int64_t read = InterlockedCompareExchange64(&Header->ReadPos, 0, 0);

			if ((uint64_t)(write - read) + pad + total > GeoCapacity)
			{
				return false;
			}

			if (pad)
			{
				GeoRecord skip = { GeoMagic, GeoSkip, 0, 0, 0 };
				memcpy(Data + offset, &skip, sizeof(skip));
				write += pad;
				offset = 0;
			}

			GeoRecord record = { GeoMagic, op, type, id, op == GeoData ? size : 0 };
			memcpy(Data + offset, &record, sizeof(record));

			if (op == GeoData && size)
			{
				memcpy(Data + offset + sizeof(record), payload, size);
			}

			MemoryBarrier();
			InterlockedExchange64(&Header->WritePos, write + total);

			return true;
		}

		// Consumer. False when empty, payload stays valid until Pop.
		bool Peek(GeoRecord& record, const uint8_t*& payload)
		{
			int64_t read = InterlockedCompareExchange64(&Header->ReadPos, 0, 0);
			int64_t write = InterlockedCompareExchange64(&Header->WritePos, 0, 0);

			if (read >= write)
			{
				return false;
			}

			uint32_t offset = (uint32_t)(read % GeoCapacity);
			memcpy(&record, Data + offset, sizeof(record));

			if (record.Magic != GeoMagic)
			{
				return false;
			}

			payload = record.Op == GeoData ? Data + offset + sizeof(GeoRecord) : nullptr;

			return true;
		}

		void Pop(const GeoRecord& record)
		{
			int64_t read = InterlockedCompareExchange64(&Header->ReadPos, 0, 0);
			uint32_t offset = (uint32_t)(read % GeoCapacity);
			int64_t advance = record.Op == GeoSkip ? GeoCapacity - offset : Align16(sizeof(GeoRecord) + record.Size);

			MemoryBarrier();
			InterlockedExchange64(&Header->ReadPos, read + advance);
		}
	};

	// ---- Frame block

	constexpr uint32_t FrameMagic = 0x4D415246; // 'FRAM'

	// One TLAS instance candidate: a draw of captured static geometry with its world transform
	struct DrawItem
	{
		// Geometry ids from the ring, never reused
		uint32_t VertexBuffer;
		uint32_t IndexBuffer;
		// Byte offset and stride of vertex stream 0, POSITION is always at offset 0 of it
		uint32_t VertexOffset;
		uint32_t VertexStride;
		uint32_t StartIndex;
		uint32_t IndexCount;
		int32_t BaseVertex;
		// DXGI_FORMAT: R16_UINT (57) or R32_UINT (42)
		uint16_t IndexFormat;
		// DXGI_FORMAT of POSITION0: R16G16B16A16_SNORM (13) / SINT (14), both read as int16 xyz * w / 32767, or
		// R32G32B32_FLOAT (6)
		uint16_t PositionFormat;
		// g_World rows 0-2, row-major 3x4 = D3D12_RAYTRACING_INSTANCE_DESC::Transform
		float World[12];
		// DrawItemFlags, not part of a draw's identity
		uint32_t Flags;
		// Alpha tested material, also not part of a draw's identity (a cascade can draw the mesh with a smaller copy of
		// the texture). Texture id from the ring, 0 = opaque. A ray hit is a hole where the alpha < AlphaThreshold.
		uint32_t AlphaTexture;
		float AlphaThreshold;
		// Layer0UVScale. UV = TEXCOORD0 (R16G16_SNORM at TexcoordOffset of the vertex) * 16 * AlphaUvScale
		float AlphaUvScale[2];
		uint32_t TexcoordOffset;
		// The vertex shader's wind (see Worker/Wind.hlsli), not part of a draw's identity either. Both zero = no sway.
		float WindFactor;
		float WindNoise;
		// g_GlobalWindVS. Despite the name it's set per object.
		float WindGlobal[4];
		// Of the vertex layout, NoBlendElement if it has no normal to sway along. The weights are single bytes / 255, without
		// WindBOffset that weight is the constant 127 / 255.
		uint8_t WindNormalOffset;
		uint8_t WindAOffset;
		uint8_t WindBOffset;
		// DrawItemWindFlags
		uint8_t WindFlags;
	};

	enum DrawItemWindFlags : uint8_t
	{
		// The normal is packed: byte 0 = angle around z, byte 1 = z
		DrawItemWindPackedNormal = 1u << 0,
	};

	enum DrawItemFlags : uint32_t
	{
		// Drawn by the main view (else only by another pass: the shadow cascades, the reflection). The worker leaves out
		// other passes' draws that are another LOD of an object the main view drew.
		DrawItemMainView = 1u << 0,
		// The draw's pass and render state, for the Save view instance list
		DrawItemOrthographic = 1u << 1,
		DrawItemAlphaTest = 1u << 2,
		DrawItemColorWrite = 1u << 3,
		DrawItemDepthWrite = 1u << 4,
	};

	constexpr uint32_t MaxBones = 42;
	constexpr uint8_t NoBlendElement = 0xFF;

	// A skinned draw (characters, and vegetation, whose bones sway in the wind). As the game's skinning vertex shaders:
	// object position = sum over the vertex' bones of weight * Bones[index] * (xyz * PositionScale, 1), world =
	// Base.World * object. Base.PositionFormat is R16G16B16A16_SNORM, xyz read as int16 / 32767 (w is a wind weight).
	struct SkinnedItem
	{
		DrawItem Base;
		// g_SkinConsts.m_SkinConstants.x
		float PositionScale;
		// Byte offsets in the vertex of BLENDINDICES0/1 (R8G8B8A8_UINT) and BLENDWEIGHT0/1 (R8G8B8A8_UNORM),
		// NoBlendElement if the layout has no second set (4 bones per vertex)
		uint8_t IndexOffset[2];
		uint8_t WeightOffset[2];
		uint32_t Reserved[2];
		// g_BoneMatrixArray: 3 rows of each bone's 3x4 matrix, dotted with (position, 1)
		float Bones[MaxBones][12];
	};

	// A draw of simulated geometry (cloth, soft bodies): the simulation rewrites its vertices every frame, they come with
	// the frame, VertexCount float3 at PositionOffset bytes into the frame's dynamic data, in the vertex buffer's order.
	// Base.IndexBuffer is captured, Base.VertexBuffer isn't used.
	struct DynamicItem
	{
		DrawItem Base;
		uint32_t PositionOffset;
		uint32_t VertexCount;
	};

	enum WorkerStatus : uint32_t
	{
		StatusStarting = 0,
		StatusRunning = 1,
		// No hardware DXR on the adapter, or device creation failed
		StatusUnsupported = 2,
		// The worker's D3D12 device was removed, see the worker log for the DRED output
		StatusDeviceRemoved = 3,
		StatusExited = 4,
	};

	enum ViewMode : uint32_t
	{
		// Primary rays shaded by hit distance
		ViewDistance = 0,
		// Primary rays coloured by instance index, shows how the scene is split into meshes
		ViewInstances = 1,
		// Primary rays coloured by triangle, shows whether the triangles themselves are built right
		ViewTriangles = 2,
	};

	enum WorkerDebugFlags : uint32_t
	{
		// Other passes' LODs of main view draws stay in the scene
		WorkerDebugKeepOtherLods = 1u << 0,
		// Alpha tested meshes are traced solid
		WorkerDebugSolidAlpha = 1u << 1,
	};

	// Settings the module sends every frame
	struct WorkerSettings
	{
		uint32_t MaxNewBlasPerFrame;
		uint32_t MaxNewTrianglesPerFrame;
		// Meshes with a vertex further than this from their origin (local units) are skipped: sky and ocean
		// backdrops that would enclose the camera, and garbage decodes
		float MaxMeshExtent;
		// BLAS not used for this many frames are freed
		uint32_t EvictAfterFrames;
		uint32_t ViewMode;
		uint32_t FlipX;
		uint32_t FlipY;
		uint32_t DebugFlags;
		// Wind sway is traced up to this far from the camera, 0 = none at all
		float WindDistance;
		uint32_t Reserved[7];
	};

	// Written by the worker
	struct WorkerStats
	{
		volatile uint32_t Status;
		// DXGI_ERROR_* of the removed device
		volatile uint32_t RemovedReason;
		volatile uint64_t Frames;
		volatile uint32_t GeometryCount;
		volatile uint32_t GeometryMB;
		volatile uint32_t BlasCount;
		volatile uint32_t BlasMB;
		volatile uint32_t Instances;
		volatile uint32_t Banned;
		volatile uint32_t BannedOutOfRange;
		volatile uint32_t BannedExtent;
		volatile uint32_t PendingMeshes;
		volatile float GpuMs;
		// Incremented after a view dump was written (see FrameHeader::DumpRequest)
		volatile uint32_t DumpDone;
		// Skinned draws in the last TLAS and the skinned meshes prepared for them
		volatile uint32_t SkinnedInstances;
		volatile uint32_t SkinnedMeshes;
		volatile float SkinningMs;
		// Other passes' draws left out as another LOD of a main view draw with the same transform
		volatile uint32_t LodDuplicates;
		// Meshes left out as invisible walls (large flat planes with few triangles)
		volatile uint32_t BannedFlat;
		// Of Instances: kept from an earlier frame for meshes the game didn't draw this frame
		volatile uint32_t PersistedInstances;
		// Instances tested against an alpha texture, the textures (and their MB) and meshes with UVs in the worker
		volatile uint32_t AlphaInstances;
		volatile uint32_t AlphaTextures;
		volatile uint32_t AlphaTextureMB;
		volatile uint32_t AlphaMeshes;
		// Simulated draws in the last TLAS
		volatile uint32_t DynamicInstances;
		// Static meshes swaying in the wind in the last TLAS
		volatile uint32_t WindInstances;
		uint32_t Reserved[3];
	};

	// ---- Ray traced sun shadows
	//
	// Per rendered frame F the module converts the game's depth and normals into DepthNormal[F % ShadowSlots]
	// (R16G16B16A16_UINT, two channel 32 bit formats can't be shared: xy = view depth along Forward as float bits, low
	// and high half, 0 for the sky, zw = octahedral normal as 16 bit unorms) on the game's
	// GPU timeline, fills Slots[F % ShadowSlots], signals the shared fence with F and publishes Slot.Frame = F (right
	// after the prepass in same frame mode, else at Present) and sets the ShadowReady event. The worker's trace thread
	// takes the newest published slot, waits for the fence on its queue, traces a few rays per pixel toward the sun into
	// Visibility[F % ShadowSlots] (R8_UNORM, lit fraction), signals WorkerFence with F, publishes Submitted = F and,
	// once its GPU finished, Done = F. Same frame mode: the module waits briefly for Submitted = F, then makes the
	// game's GPU wait for WorkerFence = F and composites frame F's own result. Otherwise (or if the worker didn't
	// submit in time) the game composites the newest Done result, reprojected.
	//
	// Slot ownership (Dekker style, both sides use full barriers): the module clears Slot.Frame before rewriting a slot
	// and skips the rewrite if the worker claimed the slot's old frame (Processing). The worker claims a frame in
	// Processing, then checks that the slot still holds it.

	constexpr uint32_t ShadowSlots = 3;

	enum ShadowFlags : uint32_t
	{
		// Pixels whose normal faces away from the sun are shadowed without tracing
		ShadowBackfaces = 1u << 0,
		// Bits 8-15: rays per pixel
		ShadowRaysShift = 8,
	};

	struct ShadowCamera
	{
		// Same convention as the draw list camera: ray through NDC (x, y) = Forward + x * Right + y * Up, unit Forward
		float Right[4];
		float Up[4];
		float Forward[4];
		float Eye[4];
	};

	struct ShadowSlot
	{
		volatile uint64_t Frame;
		ShadowCamera Camera;
		// Unit vector toward the sun
		float SunDirection[4];
		// The vertex shaders lower distant geometry: position += saturate(distance to the eye * .y - .z)^2 * Up. The
		// depth buffer holds bent positions, the worker unbends them before tracing against the unbent meshes.
		// Zero = no bend this frame.
		float EarthCurvature[4];
		float EarthCurvatureUp[4];
	};

	struct ShadowState
	{
		// Changes whenever the module recreates the shared textures, they're named after it
		volatile uint32_t Generation;
		uint32_t Width;
		uint32_t Height;
		uint32_t Flags;
		// Bias along the normal, metres plus a fraction of the view depth
		float NormalBias;
		float DepthBias;
		// View depth error of one step of the game's 24 bit depth, divided by depth squared: 1 / (|g_ReverseProjectionParams.w| * 2^24)
		float DepthStep;
		// tan of the sun disc's angular radius, the rays of a pixel are spread over it (soft shadows)
		float SunRadius;
		ShadowSlot Slots[ShadowSlots];
		// Written by the worker
		volatile uint64_t Processing;
		volatile uint64_t Done;
		volatile uint32_t DoneGeneration;
		volatile float TraceMs;
		ShadowCamera DoneCamera;
		// Written by the worker as soon as it submitted the trace of a frame (its queue signals WorkerFence with it
		// when done). The module only makes the game's GPU wait for a frame the worker already submitted, so a stalled
		// worker can't hang the game.
		volatile uint64_t Submitted;
	};

	// "Local\CP_RT_ShadowDepth<slot>_<generation>_<game pid>" etc.
	inline void MakeShadowName(wchar_t* output, size_t size, const wchar_t* name, uint32_t slot, uint32_t generation, uint32_t gamePid)
	{
		_snwprintf_s(output, size, _TRUNCATE, L"Local\\CP_RT_%s%u_%u_%u", name, slot, generation, gamePid);
	}

	constexpr const wchar_t* ShadowDepthName = L"ShadowDepth";
	constexpr const wchar_t* ShadowVisibilityName = L"ShadowVisibility";
	constexpr const wchar_t* ShadowFenceName = L"ShadowFence";
	// Created by the module, signalled by the worker's queue with the frame after its visibility dispatch. The game's
	// GPU waits on it before reading a finished visibility texture: without a wait across the two APIs the D3D11
	// driver isn't bound to see the D3D12 writes, and read stale tiles now and then (flickering patches).
	constexpr const wchar_t* WorkerFenceName = L"WorkerFence";
	// Auto reset, set by the module whenever it publishes a slot: wakes the worker's trace thread
	constexpr const wchar_t* ShadowEventName = L"ShadowReady";

	struct FrameHeader
	{
		uint32_t Magic;
		uint32_t Version;
		// Written by the module, last
		volatile uint64_t Frame;
		// Written by the worker once it copied Frame's data, the module only writes a new frame after that
		volatile uint64_t Consumed;
		volatile uint32_t Shutdown;
		// The worker saves a view of the TLAS whenever this changes
		volatile uint32_t DumpRequest;
		uint32_t ItemCount;
		uint32_t CameraValid;
		// Camera frustum vectors from the VS globals: Right/Up are scaled by tan(fov / 2), Forward is unit length
		float CameraRight[4];
		float CameraUp[4];
		float CameraForward[4];
		float Eye[4];
		WorkerSettings Settings;
		WorkerStats Stats;
		ShadowState Shadows;
		uint32_t SkinnedCount;
		uint32_t DynamicCount;
		// The shadow frame whose scene this is (same frame mode, sent at its lighting pass), 0 if sent at Present
		uint64_t ShadowFrame;
		uint32_t DynamicBytes;
		// The vertex shaders' g_CurrentTime.x and g_WeatherInfo.w
		float WindTime;
		float WindWeather;
		uint8_t Reserved[36];
	};

	constexpr uint32_t DrawListOffset = 1024;
	constexpr uint32_t DrawListSize = 6u << 20;
	constexpr uint32_t SkinnedListOffset = DrawListOffset + DrawListSize;
	constexpr uint32_t DynamicListOffset = 16u << 20;
	constexpr uint32_t DynamicListSize = 1u << 20;
	constexpr uint32_t DynamicDataOffset = DynamicListOffset + DynamicListSize;
	constexpr uint32_t DynamicDataSize = 15u << 20;
	constexpr uint32_t FrameMappingSize = DynamicDataOffset + DynamicDataSize;
	constexpr uint32_t MaxDrawItems = DrawListSize / sizeof(DrawItem);
	constexpr uint32_t MaxSkinnedItems = (DynamicListOffset - SkinnedListOffset) / sizeof(SkinnedItem);
	constexpr uint32_t MaxDynamicItems = DynamicListSize / sizeof(DynamicItem);

	static_assert(sizeof(DrawItem) == 132, "DrawItem layout differs between x86 and x64");
	static_assert(sizeof(SkinnedItem) == 2164, "SkinnedItem layout differs between x86 and x64");
	static_assert(sizeof(DynamicItem) == 140, "DynamicItem layout differs between x86 and x64");
	static_assert(sizeof(ShadowState) == 488, "ShadowState layout differs between x86 and x64");
	static_assert(sizeof(FrameHeader) <= DrawListOffset, "FrameHeader overlaps the draw list");

	// Event names
	constexpr const wchar_t* FrameEventName = L"FrameReady";
	constexpr const wchar_t* FrameMappingName = L"Frame";
	constexpr const wchar_t* GeoMappingName = L"Geometry";
}
