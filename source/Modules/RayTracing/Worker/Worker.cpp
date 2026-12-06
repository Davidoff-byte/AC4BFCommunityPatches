// RayTracingWorker.exe, the x64 half of the RayTracing module (see ../Shared/Protocol.h).
//
// Geometry thread: drains the ring into CPU copies of the game's static vertex and index buffers.
// Frame loop: builds a BLAS per mesh (once, cached until unused or released), a TLAS per frame from the frame's
// draws, and on request traces a validation view of the TLAS from the game's camera.
//
// Every mesh is prepared on the CPU before the GPU sees it: the draw's index range is read and every index checked
// against the vertex buffer, the referenced vertices are decoded to float3 and compacted, degenerate triangles are
// dropped and the extent checked. The acceleration structure builds only read these self-contained arrays, so a bad
// capture can't make them read out of bounds (the prototype's TDRs). DRED is always on, its breadcrumbs and page
// fault are logged when the device is removed.
//
// The work is one command list per frame on a compute queue, waited for before the next frame is taken. The module
// only writes a new frame once this one is consumed, so a slow worker drops frames instead of queueing them.

#include "../Shared/Protocol.h"

#include <Windows.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <shellapi.h>
#include <timeapi.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <cfloat>
#include <cmath>
#include <cstdarg>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "ShadowShader.h"
#include "SkinShader.h"
#include "WindShader.h"
#include "TraceShader.h"

#pragma comment(lib, "winmm.lib")

using Microsoft::WRL::ComPtr;

namespace
{
	constexpr uint64_t AsAlignment = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BYTE_ALIGNMENT;
	constexpr uint64_t BlasChunkSize = 64ull << 20;
	constexpr uint32_t MaxInstances = 200000;
	constexpr uint32_t ViewWidth = 1280;
	// Distance, instances, triangles, traced into one texture stacked vertically
	constexpr uint32_t ViewModes = 3;
	constexpr uint32_t TraceConstantCount = 24;
	constexpr uint32_t ShadowConstantCount = 36;
	constexpr uint32_t ProbeCount = 25;

	FILE* LogFile = nullptr;
	std::mutex LogMutex;

	void Log(const char* format, ...)
	{
		if (!LogFile)
		{
			return;
		}

		std::lock_guard lock(LogMutex);
		SYSTEMTIME time;
		GetLocalTime(&time);
		fprintf(LogFile, "[%02d:%02d:%02d.%03d] ", time.wHour, time.wMinute, time.wSecond, time.wMilliseconds);
		va_list args;
		va_start(args, format);
		vfprintf(LogFile, format, args);
		va_end(args);
		fputc('\n', LogFile);
		fflush(LogFile);
	}

	uint64_t Align(uint64_t value, uint64_t alignment)
	{
		return (value + alignment - 1) & ~(alignment - 1);
	}

	ComPtr<ID3D12Resource> CreateBuffer(ID3D12Device* device, uint64_t size, D3D12_HEAP_TYPE heap, D3D12_RESOURCE_STATES state,
		D3D12_RESOURCE_FLAGS flags, const wchar_t* name)
	{
		D3D12_HEAP_PROPERTIES heapProperties = {};
		heapProperties.Type = heap;

		D3D12_RESOURCE_DESC desc = {};
		desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
		desc.Width = size ? size : 1;
		desc.Height = 1;
		desc.DepthOrArraySize = 1;
		desc.MipLevels = 1;
		desc.SampleDesc.Count = 1;
		desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
		desc.Flags = flags;

		// Buffers are always created in COMMON, which promotes to UNORDERED_ACCESS on first use (the debug layer
		// warns about any other initial state, except the acceleration structure state)
		if (state == D3D12_RESOURCE_STATE_UNORDERED_ACCESS)
		{
			state = D3D12_RESOURCE_STATE_COMMON;
		}

		ComPtr<ID3D12Resource> resource;

		if (FAILED(device->CreateCommittedResource(&heapProperties, D3D12_HEAP_FLAG_NONE, &desc, state, nullptr, IID_PPV_ARGS(&resource))))
		{
			Log("Creating a %llu byte buffer (%ls) failed", (unsigned long long)size, name);

			return nullptr;
		}

		resource->SetName(name);

		return resource;
	}

	// ---- Geometry store

	struct Geometry
	{
		std::vector<uint8_t> Data;
		uint16_t Type;
	};

	struct
	{
		std::mutex Mutex;
		std::unordered_map<uint32_t, std::shared_ptr<const Geometry>> Buffers;
		std::vector<uint32_t> Released;
		// Textures waiting to be uploaded
		std::vector<uint32_t> NewTextures;
		uint64_t Bytes = 0;
	} Store;

	std::shared_ptr<const Geometry> FindGeometry(uint32_t id)
	{
		std::lock_guard lock(Store.Mutex);
		auto it = Store.Buffers.find(id);

		return it != Store.Buffers.end() ? it->second : nullptr;
	}

	void GeometryThread(rt::GeoRing ring, std::atomic<bool>* stop)
	{
		while (!stop->load())
		{
			rt::GeoRecord record;
			const uint8_t* payload = nullptr;
			bool any = false;

			while (ring.Peek(record, payload))
			{
				any = true;

				if (record.Op == rt::GeoData && payload)
				{
					auto geometry = std::make_shared<Geometry>();
					geometry->Data.assign(payload, payload + record.Size);
					geometry->Type = record.Type;

					std::lock_guard lock(Store.Mutex);
					Store.Bytes += record.Size;
					Store.Buffers[record.Id] = std::move(geometry);

					if (record.Type == rt::GeoTexture)
					{
						Store.NewTextures.push_back(record.Id);
					}
				}
				else if (record.Op == rt::GeoRelease)
				{
					std::lock_guard lock(Store.Mutex);
					auto it = Store.Buffers.find(record.Id);

					if (it != Store.Buffers.end())
					{
						Store.Bytes -= it->second->Data.size();
						Store.Buffers.erase(it);
					}

					Store.Released.push_back(record.Id);
				}

				ring.Pop(record);
			}

			if (!any)
			{
				Sleep(1);
			}
		}
	}

	// ---- Mesh preparation

	enum class PrepareResult
	{
		Ok,
		// Geometry not streamed yet, retried next frame
		NotReady,
		BadFormat,
		OutOfRange,
		Extent,
		Empty,
		// A large zero thickness plane with a handful of triangles: the invisible desync barrier walls and the like
		Flat,
	};

	struct PreparedMesh
	{
		std::vector<float> Vertices;
		std::vector<uint32_t> Indices;
		// With withUvs, two per vertex: the game's UV without the material's scale
		std::vector<float> Uvs;
	};

	// Skin.hlsl's SkinVertex
	struct SkinVertex
	{
		// Bind pose, int16 / 32767, without the draw's PositionScale
		float Position[3];
		uint32_t Indices[2];
		uint32_t Weights[2];
		// Zero without wind inputs in the layout
		float Normal[3];
		float WindA;
		float WindB;
	};

	static_assert(sizeof(SkinVertex) == 48, "SkinVertex differs from Skin.hlsl");

	// Wind.hlsl's WindVertex
	struct WindVertex
	{
		float Position[3];
		float Normal[3];
		float A;
		float B;
	};

	static_assert(sizeof(WindVertex) == 32, "WindVertex differs from Wind.hlsl");

	bool DecodePosition(const uint8_t* vertex, uint16_t format, float* output)
	{
		if (format == DXGI_FORMAT_R32G32B32_FLOAT)
		{
			memcpy(output, vertex, 12);
		}
		else
		{
			// Every int16 position shader does imul v0.xyz, v0.w; itof; * 1/32767, whatever the SNORM/SINT tag says
			int16_t raw[4];
			memcpy(raw, vertex, 8);
			float scale = raw[3] / 32767.0f;
			output[0] = raw[0] * scale;
			output[1] = raw[1] * scale;
			output[2] = raw[2] * scale;
		}

		return std::isfinite(output[0]) && std::isfinite(output[1]) && std::isfinite(output[2]);
	}

	// skin: also fills skinVertices, one per mesh vertex, with the bind pose and the blend indices and weights
	// withUvs: also the UVs (TexcoordOffset). The result is the same, vertex for vertex and triangle for triangle, so they
	// can be prepared long after the BLAS.
	PrepareResult PrepareMesh(const rt::DrawItem& item, float maxExtent, PreparedMesh& mesh, const rt::SkinnedItem* skin = nullptr,
		std::vector<SkinVertex>* skinVertices = nullptr, bool withUvs = false, std::vector<WindVertex>* windVertices = nullptr)
	{
		uint32_t indexSize = item.IndexFormat == DXGI_FORMAT_R16_UINT ? 2 : item.IndexFormat == DXGI_FORMAT_R32_UINT ? 4 : 0;
		uint32_t positionSize = item.PositionFormat == DXGI_FORMAT_R32G32B32_FLOAT ? 12 :
			item.PositionFormat == DXGI_FORMAT_R16G16B16A16_SNORM || item.PositionFormat == DXGI_FORMAT_R16G16B16A16_SINT ? 8 : 0;

		// Bytes read from each vertex
		uint32_t vertexBytes = positionSize;

		if (skin)
		{
			for (int set = 0; set < 2; set++)
			{
				for (uint8_t offset : { skin->IndexOffset[set], skin->WeightOffset[set] })
				{
					vertexBytes = offset != rt::NoBlendElement ? std::max(vertexBytes, offset + 4u) : vertexBytes;
				}
			}

			if (item.PositionFormat != DXGI_FORMAT_R16G16B16A16_SNORM || skin->IndexOffset[0] == rt::NoBlendElement ||
				skin->WeightOffset[0] == rt::NoBlendElement || !skinVertices)
			{
				return PrepareResult::BadFormat;
			}

			skinVertices->clear();
		}

		bool readWind = (skin || windVertices) && item.WindNormalOffset != rt::NoBlendElement;

		if (windVertices)
		{
			if (!readWind)
			{
				return PrepareResult::BadFormat;
			}

			windVertices->clear();
		}

		if (readWind)
		{
			vertexBytes = std::max<uint32_t>(vertexBytes, item.WindNormalOffset + 4u);
			vertexBytes = std::max<uint32_t>(vertexBytes, item.WindAOffset + 1u);
			vertexBytes = item.WindBOffset != rt::NoBlendElement ? std::max<uint32_t>(vertexBytes, item.WindBOffset + 1u) : vertexBytes;
		}

		if (!indexSize || !positionSize || item.VertexStride < vertexBytes || item.IndexCount < 3 || (withUvs && item.TexcoordOffset + 4 > item.VertexStride))
		{
			return PrepareResult::BadFormat;
		}

		std::shared_ptr<const Geometry> vertexBuffer = FindGeometry(item.VertexBuffer);
		std::shared_ptr<const Geometry> indexBuffer = FindGeometry(item.IndexBuffer);

		if (!vertexBuffer || !indexBuffer)
		{
			return PrepareResult::NotReady;
		}

		const std::vector<uint8_t>& vertexData = vertexBuffer->Data;
		const std::vector<uint8_t>& indexData = indexBuffer->Data;

		uint64_t indexStart = (uint64_t)item.StartIndex * indexSize;
		uint64_t indexEnd = indexStart + (uint64_t)item.IndexCount * indexSize;

		if (indexEnd > indexData.size() || (uint64_t)item.VertexOffset + vertexBytes > vertexData.size())
		{
			return PrepareResult::OutOfRange;
		}

		// Vertices whose read bytes lie fully inside the buffer
		uint64_t vertexCount = (vertexData.size() - item.VertexOffset - vertexBytes) / item.VertexStride + 1;
		uint32_t triangleCount = item.IndexCount / 3;

		auto readIndex = [&](uint32_t i) -> int64_t
		{
			const uint8_t* source = indexData.data() + indexStart + (uint64_t)i * indexSize;
			uint32_t value = indexSize == 2 ? *reinterpret_cast<const uint16_t*>(source) : *reinterpret_cast<const uint32_t*>(source);

			return (int64_t)value + item.BaseVertex;
		};

		int64_t minVertex = INT64_MAX;
		int64_t maxVertex = INT64_MIN;

		for (uint32_t i = 0; i < triangleCount * 3; i++)
		{
			int64_t vertex = readIndex(i);

			if (vertex < 0 || (uint64_t)vertex >= vertexCount)
			{
				return PrepareResult::OutOfRange;
			}

			minVertex = std::min(minVertex, vertex);
			maxVertex = std::max(maxVertex, vertex);
		}

		// As the wind vertex shaders decode them
		auto readWindInputs = [&](const uint8_t* source, float* normal, float& a, float& b)
		{
			const uint8_t* packed = source + item.WindNormalOffset;

			if (item.WindFlags & rt::DrawItemWindPackedNormal)
			{
				float z = (packed[1] - 127.0f) / 127.0f;
				float angle = (packed[0] - 127.0f) * 0.024737f;
				float radius = std::sqrt(std::max(1.0f - z * z, 0.0f));
				normal[0] = radius * std::cos(angle);
				normal[1] = radius * std::sin(angle);
				normal[2] = z;
			}
			else
			{
				for (int i = 0; i < 3; i++)
				{
					normal[i] = (packed[i] - 127.0f) / 127.0f;
				}
			}

			a = source[item.WindAOffset] / 255.0f;
			b = (item.WindBOffset != rt::NoBlendElement ? source[item.WindBOffset] : 127) / 255.0f;
		};

		std::vector<uint32_t> remap((size_t)(maxVertex - minVertex + 1), UINT32_MAX);
		mesh.Vertices.clear();
		mesh.Indices.clear();
		mesh.Uvs.clear();
		mesh.Indices.reserve(triangleCount * 3);

		auto addVertex = [&](int64_t vertex, uint32_t& output) -> bool
		{
			uint32_t& slot = remap[(size_t)(vertex - minVertex)];

			if (slot == UINT32_MAX)
			{
				const uint8_t* source = vertexData.data() + item.VertexOffset + (uint64_t)vertex * item.VertexStride;
				float position[3];

				if (skin)
				{
					// The skinning shaders scale xyz by g_SkinConsts, w is a wind weight
					int16_t raw[3];
					memcpy(raw, source, sizeof(raw));
					SkinVertex& skinVertex = skinVertices->emplace_back();

					for (int i = 0; i < 3; i++)
					{
						position[i] = skinVertex.Position[i] = raw[i] / 32767.0f;
					}

					for (int set = 0; set < 2; set++)
					{
						skinVertex.Indices[set] = skinVertex.Weights[set] = 0;

						if (skin->IndexOffset[set] != rt::NoBlendElement && skin->WeightOffset[set] != rt::NoBlendElement)
						{
							memcpy(&skinVertex.Indices[set], source + skin->IndexOffset[set], 4);
							memcpy(&skinVertex.Weights[set], source + skin->WeightOffset[set], 4);
						}
					}

					skinVertex.Normal[0] = skinVertex.Normal[1] = skinVertex.Normal[2] = 0.0f;
					skinVertex.WindA = skinVertex.WindB = 0.0f;

					if (readWind)
					{
						readWindInputs(source, skinVertex.Normal, skinVertex.WindA, skinVertex.WindB);
					}
				}
				else if (!DecodePosition(source, item.PositionFormat, position))
				{
					return false;
				}

				if (windVertices)
				{
					WindVertex& windVertex = windVertices->emplace_back();
					memcpy(windVertex.Position, position, sizeof(position));
					readWindInputs(source, windVertex.Normal, windVertex.A, windVertex.B);
				}

				if (withUvs)
				{
					// R16G16_SNORM, every vertex shader of that format multiplies it by 16
					int16_t raw[2];
					memcpy(raw, source + item.TexcoordOffset, sizeof(raw));
					mesh.Uvs.push_back(std::max(raw[0] / 32767.0f, -1.0f) * 16.0f);
					mesh.Uvs.push_back(std::max(raw[1] / 32767.0f, -1.0f) * 16.0f);
				}

				slot = (uint32_t)(mesh.Vertices.size() / 3);
				mesh.Vertices.insert(mesh.Vertices.end(), position, position + 3);
			}

			output = slot;

			return true;
		};

		for (uint32_t t = 0; t < triangleCount; t++)
		{
			int64_t a = readIndex(t * 3);
			int64_t b = readIndex(t * 3 + 1);
			int64_t c = readIndex(t * 3 + 2);

			if (a == b || b == c || a == c)
			{
				continue;
			}

			uint32_t triangle[3];

			if (!addVertex(a, triangle[0]) || !addVertex(b, triangle[1]) || !addVertex(c, triangle[2]))
			{
				continue;
			}

			const float* p0 = &mesh.Vertices[triangle[0] * 3];
			const float* p1 = &mesh.Vertices[triangle[1] * 3];
			const float* p2 = &mesh.Vertices[triangle[2] * 3];
			float e1[3] = { p1[0] - p0[0], p1[1] - p0[1], p1[2] - p0[2] };
			float e2[3] = { p2[0] - p0[0], p2[1] - p0[1], p2[2] - p0[2] };
			float cross[3] = { e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0] };

			if (cross[0] * cross[0] + cross[1] * cross[1] + cross[2] * cross[2] < 1e-14f)
			{
				continue;
			}

			mesh.Indices.insert(mesh.Indices.end(), triangle, triangle + 3);
		}

		if (mesh.Indices.empty())
		{
			return PrepareResult::Empty;
		}

		// Bind poses are unit scaled, the bones place them
		for (size_t i = 0; !skin && i < mesh.Vertices.size(); i++)
		{
			if (std::fabs(mesh.Vertices[i]) > maxExtent)
			{
				return PrepareResult::Extent;
			}
		}

		// Invisible helper meshes are drawn but never seen, as geometry they cast huge shadows:
		// - walls (the desync barrier: 200 x 50 m, 48 triangles, zero thickness). A real flat surface that size (a floor
		//   quad) only shadows what's below it.
		// - proxies (the ship's ocean mask: a 38 x 11 x 3 m hull of 52 triangles over the whole deck). Real geometry that
		//   large (longest side 15 m, the next 8 m) has far more than 64 triangles.
		uint32_t keptTriangles = (uint32_t)(mesh.Indices.size() / 3);

		// A mesh with a cut out material is meant to be seen, whatever its size
		if (!skin && !item.AlphaTexture && keptTriangles <= 128)
		{
			float minimum[3] = { FLT_MAX, FLT_MAX, FLT_MAX };
			float maximum[3] = { -FLT_MAX, -FLT_MAX, -FLT_MAX };

			for (size_t i = 0; i < mesh.Vertices.size(); i++)
			{
				minimum[i % 3] = std::min(minimum[i % 3], mesh.Vertices[i]);
				maximum[i % 3] = std::max(maximum[i % 3], mesh.Vertices[i]);
			}

			int thin = 0;
			int large = 0;
			float extents[3];

			for (int axis = 0; axis < 3; axis++)
			{
				extents[axis] = maximum[axis] - minimum[axis];
				thin += extents[axis] < 0.02f;
				large += extents[axis] >= 20.0f;
			}

			std::sort(extents, extents + 3);
			bool proxy = keptTriangles <= 64 && extents[2] >= 15.0f && extents[1] >= 8.0f;

			if ((thin == 1 && large == 2) || proxy)
			{
				// The first few, to spot a real mesh caught by this
				static int logged = 0;

				if (logged++ < 20)
				{
					Log("Invisible helper left out: vb %u ib %u (start %u), %u triangles, %.2f x %.2f x %.2f m", item.VertexBuffer, item.IndexBuffer,
						item.StartIndex, keptTriangles, maximum[0] - minimum[0], maximum[1] - minimum[1], maximum[2] - minimum[2]);
				}

				return PrepareResult::Flat;
			}
		}

		return PrepareResult::Ok;
	}

	uint64_t MeshKey(const rt::DrawItem& item)
	{
		uint32_t fields[] = { item.VertexBuffer, item.IndexBuffer, item.VertexOffset, item.VertexStride, item.StartIndex, item.IndexCount,
			(uint32_t)item.BaseVertex, item.IndexFormat | ((uint32_t)item.PositionFormat << 16) };
		uint64_t hash = 1469598103934665603ull;

		for (uint32_t field : fields)
		{
			for (int i = 0; i < 4; i++)
			{
				hash = (hash ^ ((field >> (i * 8)) & 0xFF)) * 1099511628211ull;
			}
		}

		return hash;
	}

	// ---- BLAS memory: 64 MB chunks, bump allocated, a chunk is freed once nothing in it is alive

	struct BlasChunk
	{
		ComPtr<ID3D12Resource> Buffer;
		uint64_t Size;
		uint64_t Used;
		uint32_t Live;
	};

	struct BlasAllocation
	{
		BlasChunk* Chunk;
		uint64_t Size;
	};

	struct Mesh
	{
		BlasAllocation Allocation;
		D3D12_GPU_VIRTUAL_ADDRESS Address;
		uint64_t LastUsed;
		uint32_t VertexBuffer;
		uint32_t IndexBuffer;
		// Local space, for the probe log
		float Min[3];
		float Max[3];
		uint32_t Vertices;
		uint32_t Triangles;
	};

	// ---- Skinned meshes: the bind pose is prepared once per mesh, every frame each of its draws is posed on the GPU into
	// the draw's own position buffer and its BLAS refitted (built the first time). The k-th draw of a mesh in a frame
	// reuses the mesh's k-th instance: a refit is correct whatever pose it gets, only less tight.

	struct SkinInstance
	{
		ComPtr<ID3D12Resource> Positions;
		BlasAllocation Allocation;
		D3D12_GPU_VIRTUAL_ADDRESS Address;
		bool Built;
		// Wind only: the placed object holding this slot, and the last frame it did
		uint64_t Owner;
		uint64_t LastUsed;
	};

	struct SkinMesh
	{
		// SkinVertex array, then the uint32 indices at IndexOffset
		ComPtr<ID3D12Resource> Buffer;
		uint64_t IndexOffset;
		uint32_t VertexCount;
		uint32_t IndexCount;
		D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO Prebuild;
		uint64_t LastUsed;
		std::vector<SkinInstance> Instances;
		// Wind only: slot in Instances of each placed object (see RecordWind)
		std::unordered_map<uint64_t, uint32_t> Slots;
	};

	uint64_t SkinKey(const rt::SkinnedItem& item)
	{
		uint64_t hash = MeshKey(item.Base) ^ 0x9E3779B97F4A7C15ull;
		uint8_t offsets[] = { item.IndexOffset[0], item.IndexOffset[1], item.WeightOffset[0], item.WeightOffset[1] };

		for (uint8_t offset : offsets)
		{
			hash = (hash ^ offset) * 1099511628211ull;
		}

		return hash;
	}

	// ---- Alpha tested instances. Shadow.hlsl reads the triangle's UVs and the texture through descriptor arrays, an
	// instance's InstanceID picks an entry of the bindings table (mesh, texture, threshold).

	constexpr uint32_t MaxAlphaTextures = 16384;
	constexpr uint32_t MaxAlphaMeshes = 16384;
	constexpr uint32_t MaxAlphaBindings = 65536;
	constexpr uint32_t ShadowHeapSlotDescriptors = rt::ShadowSlots * 2;
	// New ones per frame, the rest wait for the next frame
	constexpr uint32_t MaxNewAlphaTextures = 16;
	constexpr uint32_t MaxNewAlphaMeshes = 32;
	constexpr uint64_t MaxNewAlphaTriangles = 200000;

	// Shadow.hlsl's AlphaBinding
	struct AlphaBinding
	{
		uint32_t Mesh;
		uint32_t Texture;
		float Threshold;
		// log2 of the texels per metre of the top mip
		float LodBase;
		float UvScale[2];
		float Padding[2];
	};

	static_assert(sizeof(AlphaBinding) == 32, "AlphaBinding differs from Shadow.hlsl");

	struct AlphaTexture
	{
		ComPtr<ID3D12Resource> Resource;
		uint32_t Slot;
		uint32_t Width;
		uint32_t Height;
		uint64_t Bytes;
	};

	struct AlphaMesh
	{
		// Null if preparing it failed, not retried
		ComPtr<ID3D12Resource> Buffer;
		uint32_t Slot;
		// sqrt(UV area / local area), for the LOD
		float UvDensity;
	};

	struct AlphaBindingEntry
	{
		uint32_t Index;
		uint64_t MeshKey;
		uint32_t Texture;
	};

	// Freed once the TLAS and any trace still using them are gone
	struct AlphaRetired
	{
		uint64_t Frame;
		ComPtr<ID3D12Resource> Resource;
		// UINT32_MAX = none
		uint32_t TextureSlot;
		uint32_t MeshSlot;
		uint32_t Binding;
	};

	enum BanReason : uint8_t
	{
		BanFormat,
		BanOutOfRange,
		BanExtent,
		BanEmpty,
		BanFlat,
	};

	struct Ban
	{
		BanReason Reason;
		uint32_t VertexBuffer;
		uint32_t IndexBuffer;
	};

	struct Worker
	{
		ComPtr<ID3D12Device5> Device;
		ComPtr<ID3D12CommandQueue> Queue;
		ComPtr<ID3D12CommandAllocator> Allocator;
		ComPtr<ID3D12GraphicsCommandList4> List;
		ComPtr<ID3D12Fence> Fence;
		HANDLE FenceEvent = nullptr;
		uint64_t FenceValue = 0;
		ComPtr<ID3D12InfoQueue> InfoQueue;

		std::vector<std::unique_ptr<BlasChunk>> Chunks;
		BlasChunk* CurrentChunk = nullptr;
		uint64_t BlasBytes = 0;

		std::unordered_map<uint64_t, Mesh> Meshes;
		std::unordered_map<uint64_t, SkinMesh> SkinMeshes;
		std::unordered_map<uint64_t, Ban> Banned;
		std::unordered_map<uint32_t, std::vector<uint64_t>> KeysByGeometry;
		uint32_t BannedCount[5] = {};

		ComPtr<ID3D12Resource> Upload;
		ComPtr<ID3D12Resource> Scratch;
		ComPtr<ID3D12Resource> InstanceBuffer;
		ComPtr<ID3D12Resource> Tlas;
		// The previous frame's TLAS: each frame builds into the other buffer, the trace thread may still be reading
		// the published one
		ComPtr<ID3D12Resource> TlasSpare;
		ComPtr<ID3D12Resource> TlasScratch;
		uint32_t InstanceCount = 0;

		ComPtr<ID3D12RootSignature> TraceSignature;
		ComPtr<ID3D12PipelineState> TracePipeline;
		ComPtr<ID3D12DescriptorHeap> TraceHeap;
		ComPtr<ID3D12Resource> ViewTexture;
		ComPtr<ID3D12Resource> ViewReadback;
		uint32_t ViewHeight = 0;
		uint32_t ViewRowPitch = 0;

		ComPtr<ID3D12Resource> Probes;
		ComPtr<ID3D12Resource> ProbeReadback;

		ComPtr<ID3D12RootSignature> SkinSignature;
		ComPtr<ID3D12PipelineState> SkinPipeline;
		ComPtr<ID3D12PipelineState> WindPipeline;
		ComPtr<ID3D12Resource> WindUpload;
		ComPtr<ID3D12Resource> WindScratch;
		// New skinned meshes' data and the frame's bone palettes
		ComPtr<ID3D12Resource> SkinUpload;
		ComPtr<ID3D12Resource> SkinScratch;
		uint32_t SkinnedInstances = 0;
		uint32_t DynamicInstances = 0;
		ComPtr<ID3D12Resource> DynamicUpload;
		ComPtr<ID3D12Resource> DynamicScratch;

		// Ray traced sun shadows, the textures are the game's (shared), see ShadowState
		uint32_t GamePid = 0;
		ComPtr<ID3D12Fence> ShadowFence;
		// Signalled with the frame after its visibility dispatch, see rt::WorkerFenceName
		ComPtr<ID3D12Fence> WorkerFence;

		// Trace thread (see ShadowThread): its own list, a fence signalled with the frame when its trace finished,
		// GPU timestamps around the dispatch
		ComPtr<ID3D12CommandAllocator> ShadowAllocator;
		ComPtr<ID3D12GraphicsCommandList4> ShadowList;
		ComPtr<ID3D12Fence> ShadowDone;
		HANDLE ShadowDoneEvent = nullptr;
		HANDLE ShadowIdleEvent = nullptr;
		std::atomic<uint64_t> ShadowSubmittedValue = 0;
		ComPtr<ID3D12QueryHeap> ShadowTimestamps;
		ComPtr<ID3D12Resource> ShadowTimestampReadback;
		// Save view: which instances block the sun rays of 25 pixels (Shadow.hlsl ShadowProbes)
		ComPtr<ID3D12Resource> ShadowProbes;
		ComPtr<ID3D12Resource> ShadowProbeReadback;
		// The TLAS the trace thread traces against, set once its build finished
		std::mutex TlasMutex;
		ComPtr<ID3D12Resource> PublishedTlas;
		// Its shadow frame (FrameInput::ShadowFrame), set when it's published, the event with it
		std::atomic<uint64_t> PublishedTlasFrame = 0;
		HANDLE TlasEvent = nullptr;
		// Held by the trace thread while it records and submits, by the frame while it frees geometry (a trace in
		// flight must not lose its BLAS)
		std::mutex SceneMutex;
		// Keeps Wait, ExecuteCommandLists and Signal of one submission together
		std::mutex QueueMutex;
		// Save view: the next trace also does the diagnostics
		std::atomic<bool> DumpShadow = false;
		ComPtr<ID3D12RootSignature> ShadowSignature;
		ComPtr<ID3D12PipelineState> ShadowPipeline;
		ComPtr<ID3D12DescriptorHeap> ShadowHeap;
		uint32_t ShadowGeneration = 0;
		uint32_t ShadowWidth = 0;
		uint32_t ShadowHeight = 0;
		ComPtr<ID3D12Resource> ShadowDepth[rt::ShadowSlots];
		ComPtr<ID3D12Resource> ShadowVisibility[rt::ShadowSlots];
		uint64_t LastShadowFrame = 0;

		std::unordered_map<uint32_t, AlphaTexture> AlphaTextures;
		std::unordered_map<uint64_t, AlphaMesh> AlphaMeshes;
		std::unordered_map<uint64_t, AlphaBindingEntry> AlphaBindingEntries;
		std::vector<uint32_t> FreeAlphaTextureSlots;
		std::vector<uint32_t> FreeAlphaMeshSlots;
		std::vector<uint32_t> FreeAlphaBindings;
		std::vector<AlphaRetired> AlphaGraveyard;
		// Upload heap, read by the traces, entries are only written while unused
		ComPtr<ID3D12Resource> AlphaBindings;
		AlphaBinding* AlphaBindingsMapped = nullptr;
		ComPtr<ID3D12Resource> AlphaUpload;
		uint64_t AlphaTextureBytes = 0;
		uint32_t AlphaInstances = 0;
		// W.Frame of the published TLAS
		uint64_t PublishedBuild = 0;

		// The draw of each TLAS instance, for the probe log
		std::vector<std::pair<rt::DrawItem, uint64_t>> InstanceItems;
		// Where each instance came from: 0 this frame's draws, 1 kept from an earlier frame, 2 skinned
		std::vector<uint8_t> InstanceOrigins;
		uint32_t CameraAttached = 0;
		// Instances of meshes not drawn this frame, kept from an earlier one
		uint32_t PersistedInstances = 0;
		uint32_t WindInstances = 0;
		// RecordWind's candidates: from this frame's draws, from kept instances
		uint32_t WindFromDraws = 0;
		uint32_t WindFromKept = 0;

		uint64_t Frame = 0;
		bool Removed = false;
	} W;

	bool AllocateBlas(uint64_t size, BlasAllocation& allocation, D3D12_GPU_VIRTUAL_ADDRESS& address)
	{
		size = Align(size, AsAlignment);
		BlasChunk* chunk = W.CurrentChunk;

		if (!chunk || chunk->Used + size > chunk->Size)
		{
			auto created = std::make_unique<BlasChunk>();
			created->Size = std::max(size, BlasChunkSize);
			created->Used = 0;
			created->Live = 0;
			created->Buffer = CreateBuffer(W.Device.Get(), created->Size, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE,
				D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, L"BLAS chunk");

			if (!created->Buffer)
			{
				return false;
			}

			chunk = created.get();
			W.Chunks.push_back(std::move(created));

			// A dedicated chunk for an oversized BLAS doesn't replace the current one
			if (size <= BlasChunkSize)
			{
				W.CurrentChunk = chunk;
			}
		}

		allocation = { chunk, size };
		address = chunk->Buffer->GetGPUVirtualAddress() + chunk->Used;
		chunk->Used += size;
		chunk->Live++;
		W.BlasBytes += size;

		return true;
	}

	// Only called while the GPU is idle (after the frame's fence)
	void FreeBlas(const BlasAllocation& allocation)
	{
		BlasChunk* chunk = allocation.Chunk;
		chunk->Live--;
		W.BlasBytes -= allocation.Size;

		if (chunk->Live == 0)
		{
			if (chunk == W.CurrentChunk)
			{
				chunk->Used = 0;
			}
			else
			{
				std::erase_if(W.Chunks, [chunk](const std::unique_ptr<BlasChunk>& entry) { return entry.get() == chunk; });
			}
		}
	}

	// Drops the bindings using a mesh or a texture, their table entries are reused later
	void RetireBindings(bool (*matches)(const AlphaBindingEntry&, uint64_t), uint64_t value)
	{
		for (auto entry = W.AlphaBindingEntries.begin(); entry != W.AlphaBindingEntries.end();)
		{
			if (matches(entry->second, value))
			{
				W.AlphaGraveyard.push_back({ W.Frame, nullptr, UINT32_MAX, UINT32_MAX, entry->second.Index });
				entry = W.AlphaBindingEntries.erase(entry);
			}
			else
			{
				++entry;
			}
		}
	}

	void ForgetKey(uint64_t key)
	{
		auto alphaMesh = W.AlphaMeshes.find(key);

		if (alphaMesh != W.AlphaMeshes.end())
		{
			if (alphaMesh->second.Buffer)
			{
				W.AlphaGraveyard.push_back({ W.Frame, alphaMesh->second.Buffer, UINT32_MAX, alphaMesh->second.Slot, UINT32_MAX });
				RetireBindings([](const AlphaBindingEntry& entry, uint64_t value) { return entry.MeshKey == value; }, key);
			}

			W.AlphaMeshes.erase(alphaMesh);
		}

		auto mesh = W.Meshes.find(key);

		if (mesh != W.Meshes.end())
		{
			FreeBlas(mesh->second.Allocation);
			W.Meshes.erase(mesh);
		}

		auto skinMesh = W.SkinMeshes.find(key);

		if (skinMesh != W.SkinMeshes.end())
		{
			for (const SkinInstance& instance : skinMesh->second.Instances)
			{
				FreeBlas(instance.Allocation);
			}

			W.SkinMeshes.erase(skinMesh);
		}

		W.Banned.erase(key);
	}

	void TrackKey(uint64_t key, uint32_t vertexBuffer, uint32_t indexBuffer)
	{
		W.KeysByGeometry[vertexBuffer].push_back(key);
		W.KeysByGeometry[indexBuffer].push_back(key);
	}

	void ApplyReleases()
	{
		std::vector<uint32_t> released;

		{
			std::lock_guard lock(Store.Mutex);
			released.swap(Store.Released);
		}

		for (uint32_t id : released)
		{
			auto texture = W.AlphaTextures.find(id);

			if (texture != W.AlphaTextures.end())
			{
				W.AlphaTextureBytes -= texture->second.Bytes;
				W.AlphaGraveyard.push_back({ W.Frame, texture->second.Resource, texture->second.Slot, UINT32_MAX, UINT32_MAX });
				W.AlphaTextures.erase(texture);
				RetireBindings([](const AlphaBindingEntry& entry, uint64_t value) { return entry.Texture == value; }, id);
			}

			auto it = W.KeysByGeometry.find(id);

			if (it == W.KeysByGeometry.end())
			{
				continue;
			}

			for (uint64_t key : it->second)
			{
				ForgetKey(key);
			}

			W.KeysByGeometry.erase(it);
		}
	}

	// With no trace in flight or starting (see ProcessFrame). Everything retired before the published TLAS was built isn't
	// referenced by it, and the traces of the older ones finished.
	void FreeRetiredAlpha()
	{
		std::erase_if(W.AlphaGraveyard, [](const AlphaRetired& retired)
		{
			if (W.PublishedBuild <= retired.Frame)
			{
				return false;
			}

			if (retired.TextureSlot != UINT32_MAX)
			{
				W.FreeAlphaTextureSlots.push_back(retired.TextureSlot);
			}

			if (retired.MeshSlot != UINT32_MAX)
			{
				W.FreeAlphaMeshSlots.push_back(retired.MeshSlot);
			}

			if (retired.Binding != UINT32_MAX)
			{
				W.FreeAlphaBindings.push_back(retired.Binding);
			}

			return true;
		});
	}

	void EvictUnused(uint32_t afterFrames)
	{
		std::vector<uint64_t> evict;

		for (const auto& [key, mesh] : W.Meshes)
		{
			if (W.Frame - mesh.LastUsed > afterFrames)
			{
				evict.push_back(key);
			}
		}

		for (const auto& [key, mesh] : W.SkinMeshes)
		{
			if (W.Frame - mesh.LastUsed > afterFrames)
			{
				evict.push_back(key);
			}
		}

		for (uint64_t key : evict)
		{
			ForgetKey(key);
		}

		// KeysByGeometry keeps stale keys of evicted meshes until the geometry is released, ForgetKey ignores those
	}

	// ---- Device removal

	const char* BreadcrumbName(D3D12_AUTO_BREADCRUMB_OP op)
	{
		switch (op)
		{
		case D3D12_AUTO_BREADCRUMB_OP_DISPATCH:
			return "Dispatch";
		case D3D12_AUTO_BREADCRUMB_OP_COPYBUFFERREGION:
			return "CopyBufferRegion";
		case D3D12_AUTO_BREADCRUMB_OP_COPYTEXTUREREGION:
			return "CopyTextureRegion";
		case D3D12_AUTO_BREADCRUMB_OP_RESOURCEBARRIER:
			return "ResourceBarrier";
		case D3D12_AUTO_BREADCRUMB_OP_BUILDRAYTRACINGACCELERATIONSTRUCTURE:
			return "BuildRaytracingAccelerationStructure";
		default:
			return nullptr;
		}
	}

	void LogDeviceRemoved(HRESULT reason)
	{
		Log("DEVICE REMOVED, reason 0x%08X", (unsigned)reason);

		ComPtr<ID3D12DeviceRemovedExtendedData1> dred;

		if (FAILED(W.Device.As(&dred)))
		{
			Log("  DRED unavailable");

			return;
		}

		D3D12_DRED_AUTO_BREADCRUMBS_OUTPUT1 breadcrumbs = {};

		if (SUCCEEDED(dred->GetAutoBreadcrumbsOutput1(&breadcrumbs)))
		{
			for (const D3D12_AUTO_BREADCRUMB_NODE1* node = breadcrumbs.pHeadAutoBreadcrumbNode; node; node = node->pNext)
			{
				uint32_t done = node->pLastBreadcrumbValue ? *node->pLastBreadcrumbValue : 0;

				if (done >= node->BreadcrumbCount)
				{
					continue;
				}

				Log("  Command list %ls: %u of %u operations completed", node->pCommandListDebugNameW ? node->pCommandListDebugNameW : L"?", done,
					node->BreadcrumbCount);

				for (uint32_t i = done > 4 ? done - 4 : 0; i < node->BreadcrumbCount && i < done + 4; i++)
				{
					const char* name = BreadcrumbName(node->pCommandHistory[i]);
					Log("    %u: %s (%d)%s", i, name ? name : "op", (int)node->pCommandHistory[i], i == done ? "  <-- first not completed" : "");
				}
			}
		}

		D3D12_DRED_PAGE_FAULT_OUTPUT1 fault = {};

		if (SUCCEEDED(dred->GetPageFaultAllocationOutput1(&fault)) && fault.PageFaultVA)
		{
			Log("  Page fault at GPU VA %016llX", (unsigned long long)fault.PageFaultVA);

			for (const D3D12_DRED_ALLOCATION_NODE1* node = fault.pHeadExistingAllocationNode; node; node = node->pNext)
			{
				Log("    existing allocation: %ls (type %d)", node->ObjectNameW ? node->ObjectNameW : L"?", (int)node->AllocationType);
			}

			for (const D3D12_DRED_ALLOCATION_NODE1* node = fault.pHeadRecentFreedAllocationNode; node; node = node->pNext)
			{
				Log("    recently freed: %ls (type %d)", node->ObjectNameW ? node->ObjectNameW : L"?", (int)node->AllocationType);
			}
		}
	}

	void FlushInfoQueue()
	{
		if (!W.InfoQueue)
		{
			return;
		}

		UINT64 count = W.InfoQueue->GetNumStoredMessages();

		for (UINT64 i = 0; i < count && i < 32; i++)
		{
			SIZE_T size = 0;
			W.InfoQueue->GetMessage(i, nullptr, &size);
			std::vector<uint8_t> buffer(size);
			auto* message = reinterpret_cast<D3D12_MESSAGE*>(buffer.data());

			if (SUCCEEDED(W.InfoQueue->GetMessage(i, message, &size)))
			{
				Log("D3D12: %s", message->pDescription);
			}
		}

		W.InfoQueue->ClearStoredMessages();
	}

	// Waits for the frame's work. False if the device was removed.
	bool WaitForGpu()
	{
		{
			std::lock_guard lock(W.QueueMutex);
			W.Queue->Signal(W.Fence.Get(), ++W.FenceValue);
		}

		W.Fence->SetEventOnCompletion(W.FenceValue, W.FenceEvent);

		while (WaitForSingleObject(W.FenceEvent, 1000) == WAIT_TIMEOUT)
		{
			HRESULT reason = W.Device->GetDeviceRemovedReason();

			if (FAILED(reason))
			{
				LogDeviceRemoved(reason);
				W.Removed = true;

				return false;
			}
		}

		HRESULT reason = W.Device->GetDeviceRemovedReason();

		if (FAILED(reason))
		{
			LogDeviceRemoved(reason);
			W.Removed = true;

			return false;
		}

		return true;
	}

	// ---- Setup

	bool CreateDevice(uint32_t flags)
	{
		ComPtr<ID3D12DeviceRemovedExtendedDataSettings1> dred;

		if (SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&dred))))
		{
			dred->SetAutoBreadcrumbsEnablement(D3D12_DRED_ENABLEMENT_FORCED_ON);
			dred->SetPageFaultEnablement(D3D12_DRED_ENABLEMENT_FORCED_ON);
			dred->SetBreadcrumbContextEnablement(D3D12_DRED_ENABLEMENT_FORCED_ON);
		}
		else
		{
			Log("DRED settings unavailable");
		}

		if (flags & 1)
		{
			ComPtr<ID3D12Debug1> debug;

			if (SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))))
			{
				debug->EnableDebugLayer();
				debug->SetEnableGPUBasedValidation((flags & 2) != 0);
				Log("Debug layer on%s", (flags & 2) ? ", GPU based validation on" : "");
			}
			else
			{
				Log("Debug layer requested but not installed (Graphics Tools optional feature)");
			}
		}

		ComPtr<IDXGIFactory6> factory;

		if (FAILED(CreateDXGIFactory2(0, IID_PPV_ARGS(&factory))))
		{
			Log("CreateDXGIFactory2 failed");

			return false;
		}

		ComPtr<IDXGIAdapter1> adapter;
		SIZE_T bestMemory = 0;

		for (UINT i = 0; factory->EnumAdapterByGpuPreference(i, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(&adapter)) != DXGI_ERROR_NOT_FOUND; i++)
		{
			DXGI_ADAPTER_DESC1 desc;
			adapter->GetDesc1(&desc);

			if (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)
			{
				continue;
			}

			ComPtr<ID3D12Device5> device;

			if (FAILED(D3D12CreateDevice(adapter.Get(), D3D_FEATURE_LEVEL_12_0, IID_PPV_ARGS(&device))))
			{
				continue;
			}

			D3D12_FEATURE_DATA_D3D12_OPTIONS5 options = {};
			device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS5, &options, sizeof(options));
			Log("Adapter %ls, %llu MB, raytracing tier %d", desc.Description, (unsigned long long)(desc.DedicatedVideoMemory >> 20), (int)options.RaytracingTier);

			// Inline ray queries need tier 1.1
			if (options.RaytracingTier >= D3D12_RAYTRACING_TIER_1_1 && desc.DedicatedVideoMemory > bestMemory)
			{
				W.Device = device;
				bestMemory = desc.DedicatedVideoMemory;
			}
		}

		if (!W.Device)
		{
			Log("No adapter with raytracing tier 1.1");

			return false;
		}

		if (flags & 1)
		{
			W.Device.As(&W.InfoQueue);
		}

		D3D12_COMMAND_QUEUE_DESC queueDesc = {};
		queueDesc.Type = D3D12_COMMAND_LIST_TYPE_COMPUTE;

		if (FAILED(W.Device->CreateCommandQueue(&queueDesc, IID_PPV_ARGS(&W.Queue))) ||
			FAILED(W.Device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_COMPUTE, IID_PPV_ARGS(&W.Allocator))) ||
			FAILED(W.Device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_COMPUTE, W.Allocator.Get(), nullptr, IID_PPV_ARGS(&W.List))) ||
			FAILED(W.Device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&W.Fence))))
		{
			Log("Creating the queue failed");

			return false;
		}

		W.List->SetName(L"RT frame");
		W.List->Close();
		W.FenceEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);

		D3D12_QUERY_HEAP_DESC queryDesc = {};
		queryDesc.Type = D3D12_QUERY_HEAP_TYPE_TIMESTAMP;
		queryDesc.Count = 2;

		if (FAILED(W.Device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_COMPUTE, IID_PPV_ARGS(&W.ShadowAllocator))) ||
			FAILED(W.Device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_COMPUTE, W.ShadowAllocator.Get(), nullptr, IID_PPV_ARGS(&W.ShadowList))) ||
			FAILED(W.Device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&W.ShadowDone))) ||
			FAILED(W.Device->CreateQueryHeap(&queryDesc, IID_PPV_ARGS(&W.ShadowTimestamps))))
		{
			Log("Creating the trace thread's list failed");

			return false;
		}

		W.ShadowList->SetName(L"RT shadow");
		W.ShadowList->Close();
		W.ShadowDoneEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
		W.ShadowIdleEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
		W.TlasEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
		W.ShadowTimestampReadback = CreateBuffer(W.Device.Get(), 16, D3D12_HEAP_TYPE_READBACK, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_FLAG_NONE,
			L"Shadow timestamps");

		return W.ShadowTimestampReadback != nullptr;
	}

	bool CreateTracePipeline()
	{
		D3D12_DESCRIPTOR_RANGE range = {};
		range.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
		range.NumDescriptors = 1;

		D3D12_ROOT_PARAMETER parameters[4] = {};
		parameters[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
		parameters[0].Constants.Num32BitValues = TraceConstantCount;
		parameters[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
		parameters[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
		parameters[2].DescriptorTable.NumDescriptorRanges = 1;
		parameters[2].DescriptorTable.pDescriptorRanges = &range;
		parameters[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV;
		parameters[3].Descriptor.ShaderRegister = 1;

		D3D12_ROOT_SIGNATURE_DESC signatureDesc = {};
		signatureDesc.NumParameters = 4;
		signatureDesc.pParameters = parameters;

		ComPtr<ID3DBlob> signature;
		ComPtr<ID3DBlob> error;

		if (FAILED(D3D12SerializeRootSignature(&signatureDesc, D3D_ROOT_SIGNATURE_VERSION_1, &signature, &error)) ||
			FAILED(W.Device->CreateRootSignature(0, signature->GetBufferPointer(), signature->GetBufferSize(), IID_PPV_ARGS(&W.TraceSignature))))
		{
			Log("Trace root signature failed");

			return false;
		}

		D3D12_COMPUTE_PIPELINE_STATE_DESC pipelineDesc = {};
		pipelineDesc.pRootSignature = W.TraceSignature.Get();
		pipelineDesc.CS = { TraceShader, sizeof(TraceShader) };

		if (FAILED(W.Device->CreateComputePipelineState(&pipelineDesc, IID_PPV_ARGS(&W.TracePipeline))))
		{
			Log("Trace pipeline failed");

			return false;
		}

		D3D12_DESCRIPTOR_HEAP_DESC heapDesc = {};
		heapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
		heapDesc.NumDescriptors = 1;
		heapDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;

		W.Probes = CreateBuffer(W.Device.Get(), ProbeCount * 16, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
			D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, L"Probes");
		W.ProbeReadback = CreateBuffer(W.Device.Get(), ProbeCount * 16, D3D12_HEAP_TYPE_READBACK, D3D12_RESOURCE_STATE_COPY_DEST,
			D3D12_RESOURCE_FLAG_NONE, L"Probe readback");

		return W.Probes && W.ProbeReadback && SUCCEEDED(W.Device->CreateDescriptorHeap(&heapDesc, IID_PPV_ARGS(&W.TraceHeap)));
	}

	void Transition(ID3D12Resource* resource, D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after);

	bool CreateShadowPipeline()
	{
		D3D12_DESCRIPTOR_RANGE ranges[2] = {};
		ranges[0].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
		ranges[0].NumDescriptors = 1;
		ranges[0].BaseShaderRegister = 1;
		ranges[1].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
		ranges[1].NumDescriptors = 1;
		ranges[1].OffsetInDescriptorsFromTableStart = 1;

		// AlphaMeshes, AlphaTextures
		D3D12_DESCRIPTOR_RANGE alphaRanges[2] = {};
		alphaRanges[0].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
		alphaRanges[0].NumDescriptors = MaxAlphaMeshes;
		alphaRanges[0].RegisterSpace = 1;
		alphaRanges[1].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
		alphaRanges[1].NumDescriptors = MaxAlphaTextures;
		alphaRanges[1].RegisterSpace = 2;

		D3D12_ROOT_PARAMETER parameters[7] = {};
		parameters[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
		parameters[0].Constants.Num32BitValues = ShadowConstantCount;
		parameters[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
		parameters[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
		parameters[2].DescriptorTable.NumDescriptorRanges = 2;
		parameters[2].DescriptorTable.pDescriptorRanges = ranges;
		// ShadowProbes
		parameters[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV;
		parameters[3].Descriptor.ShaderRegister = 1;
		// AlphaBindings
		parameters[4].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
		parameters[4].Descriptor.ShaderRegister = 2;
		parameters[5].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
		parameters[5].DescriptorTable.NumDescriptorRanges = 1;
		parameters[5].DescriptorTable.pDescriptorRanges = &alphaRanges[0];
		parameters[6].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
		parameters[6].DescriptorTable.NumDescriptorRanges = 1;
		parameters[6].DescriptorTable.pDescriptorRanges = &alphaRanges[1];

		// The materials' samplers wrap almost always, for holes the difference at a texture's border doesn't show
		D3D12_STATIC_SAMPLER_DESC sampler = {};
		sampler.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
		sampler.AddressU = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
		sampler.AddressV = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
		sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
		sampler.MaxLOD = D3D12_FLOAT32_MAX;
		sampler.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

		D3D12_ROOT_SIGNATURE_DESC signatureDesc = {};
		signatureDesc.NumParameters = 7;
		signatureDesc.pParameters = parameters;
		signatureDesc.NumStaticSamplers = 1;
		signatureDesc.pStaticSamplers = &sampler;

		ComPtr<ID3DBlob> signature;
		ComPtr<ID3DBlob> error;

		if (FAILED(D3D12SerializeRootSignature(&signatureDesc, D3D_ROOT_SIGNATURE_VERSION_1, &signature, &error)) ||
			FAILED(W.Device->CreateRootSignature(0, signature->GetBufferPointer(), signature->GetBufferSize(), IID_PPV_ARGS(&W.ShadowSignature))))
		{
			return false;
		}

		D3D12_COMPUTE_PIPELINE_STATE_DESC pipelineDesc = {};
		pipelineDesc.pRootSignature = W.ShadowSignature.Get();
		pipelineDesc.CS = { ShadowShader, sizeof(ShadowShader) };

		if (FAILED(W.Device->CreateComputePipelineState(&pipelineDesc, IID_PPV_ARGS(&W.ShadowPipeline))))
		{
			return false;
		}

		W.ShadowProbes = CreateBuffer(W.Device.Get(), ProbeCount * 16, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
			D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, L"Shadow probes");
		W.ShadowProbeReadback = CreateBuffer(W.Device.Get(), ProbeCount * 16, D3D12_HEAP_TYPE_READBACK, D3D12_RESOURCE_STATE_COPY_DEST,
			D3D12_RESOURCE_FLAG_NONE, L"Shadow probe readback");

		if (!W.ShadowProbes || !W.ShadowProbeReadback)
		{
			return false;
		}

		W.AlphaBindings = CreateBuffer(W.Device.Get(), MaxAlphaBindings * sizeof(AlphaBinding), D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ,
			D3D12_RESOURCE_FLAG_NONE, L"Alpha bindings");
		D3D12_RANGE noRead = { 0, 0 };

		if (!W.AlphaBindings || FAILED(W.AlphaBindings->Map(0, &noRead, reinterpret_cast<void**>(&W.AlphaBindingsMapped))))
		{
			return false;
		}

		// Entry 0 means no binding
		for (uint32_t i = MaxAlphaBindings - 1; i > 0; i--)
		{
			W.FreeAlphaBindings.push_back(i);
		}

		for (uint32_t i = MaxAlphaTextures; i-- > 0;)
		{
			W.FreeAlphaTextureSlots.push_back(i);
		}

		for (uint32_t i = MaxAlphaMeshes; i-- > 0;)
		{
			W.FreeAlphaMeshSlots.push_back(i);
		}

		// SRV + UAV per slot, then the alpha meshes and textures
		D3D12_DESCRIPTOR_HEAP_DESC heapDesc = {};
		heapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
		heapDesc.NumDescriptors = ShadowHeapSlotDescriptors + MaxAlphaMeshes + MaxAlphaTextures;
		heapDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;

		return SUCCEEDED(W.Device->CreateDescriptorHeap(&heapDesc, IID_PPV_ARGS(&W.ShadowHeap)));
	}

	// Wind.hlsli's Constants
	constexpr uint32_t SkinConstantCount = 24;

	// Skin.hlsl and Wind.hlsl: constants, SRV t0 vertices, SRV t1 bones (Wind.hlsl has none), UAV u0 positions
	bool CreateSkinPipeline()
	{
		D3D12_ROOT_PARAMETER parameters[4] = {};
		parameters[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
		parameters[0].Constants.Num32BitValues = SkinConstantCount;
		parameters[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
		parameters[1].Descriptor.ShaderRegister = 0;
		parameters[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
		parameters[2].Descriptor.ShaderRegister = 1;
		parameters[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV;
		parameters[3].Descriptor.ShaderRegister = 0;

		D3D12_ROOT_SIGNATURE_DESC signatureDesc = {};
		signatureDesc.NumParameters = 4;
		signatureDesc.pParameters = parameters;

		ComPtr<ID3DBlob> signature;
		ComPtr<ID3DBlob> error;

		if (FAILED(D3D12SerializeRootSignature(&signatureDesc, D3D_ROOT_SIGNATURE_VERSION_1, &signature, &error)) ||
			FAILED(W.Device->CreateRootSignature(0, signature->GetBufferPointer(), signature->GetBufferSize(), IID_PPV_ARGS(&W.SkinSignature))))
		{
			return false;
		}

		D3D12_COMPUTE_PIPELINE_STATE_DESC pipelineDesc = {};
		pipelineDesc.pRootSignature = W.SkinSignature.Get();
		pipelineDesc.CS = { SkinShader, sizeof(SkinShader) };

		if (FAILED(W.Device->CreateComputePipelineState(&pipelineDesc, IID_PPV_ARGS(&W.SkinPipeline))))
		{
			return false;
		}

		pipelineDesc.CS = { WindShader, sizeof(WindShader) };

		return SUCCEEDED(W.Device->CreateComputePipelineState(&pipelineDesc, IID_PPV_ARGS(&W.WindPipeline)));
	}

	template <typename T>
	bool OpenShared(const wchar_t* name, ComPtr<T>& object)
	{
		HANDLE handle = nullptr;

		if (FAILED(W.Device->OpenSharedHandleByName(name, GENERIC_ALL, &handle)) || !handle)
		{
			return false;
		}

		bool opened = SUCCEEDED(W.Device->OpenSharedHandle(handle, IID_PPV_ARGS(&object)));
		CloseHandle(handle);

		return opened;
	}

	// Opens the game's shadow textures of the current generation
	bool OpenShadowResources(const rt::ShadowState& shadows)
	{
		uint32_t generation = shadows.Generation;

		if (!generation || !W.ShadowPipeline)
		{
			return false;
		}

		if (generation == W.ShadowGeneration)
		{
			return W.ShadowDepth[0] != nullptr;
		}

		W.ShadowGeneration = generation;

		if (!W.ShadowFence)
		{
			wchar_t name[128];
			rt::MakeName(name, std::size(name), rt::ShadowFenceName, W.GamePid);

			if (!OpenShared(name, W.ShadowFence))
			{
				Log("Opening the shadow fence failed");

				return false;
			}

			rt::MakeName(name, std::size(name), rt::WorkerFenceName, W.GamePid);

			if (!OpenShared(name, W.WorkerFence))
			{
				Log("Opening the worker fence failed");
				W.ShadowFence.Reset();

				return false;
			}
		}

		UINT increment = W.Device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
		D3D12_CPU_DESCRIPTOR_HANDLE descriptor = W.ShadowHeap->GetCPUDescriptorHandleForHeapStart();

		for (uint32_t i = 0; i < rt::ShadowSlots; i++)
		{
			wchar_t name[128];
			rt::MakeShadowName(name, std::size(name), rt::ShadowDepthName, i, generation, W.GamePid);
			W.ShadowDepth[i].Reset();
			W.ShadowVisibility[i].Reset();

			if (!OpenShared(name, W.ShadowDepth[i]))
			{
				Log("Opening %ls failed", name);
				W.ShadowDepth[0].Reset();

				return false;
			}

			rt::MakeShadowName(name, std::size(name), rt::ShadowVisibilityName, i, generation, W.GamePid);

			if (!OpenShared(name, W.ShadowVisibility[i]))
			{
				Log("Opening %ls failed", name);
				W.ShadowDepth[0].Reset();

				return false;
			}

			D3D12_SHADER_RESOURCE_VIEW_DESC srv = {};
			srv.Format = DXGI_FORMAT_R16G16B16A16_UINT;
			srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
			srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
			srv.Texture2D.MipLevels = 1;
			W.Device->CreateShaderResourceView(W.ShadowDepth[i].Get(), &srv, descriptor);
			descriptor.ptr += increment;

			D3D12_UNORDERED_ACCESS_VIEW_DESC uav = {};
			uav.Format = DXGI_FORMAT_R8_UNORM;
			uav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
			W.Device->CreateUnorderedAccessView(W.ShadowVisibility[i].Get(), nullptr, &uav, descriptor);
			descriptor.ptr += increment;
		}

		D3D12_RESOURCE_DESC desc = W.ShadowDepth[0]->GetDesc();
		W.ShadowWidth = (uint32_t)desc.Width;
		W.ShadowHeight = desc.Height;
		W.LastShadowFrame = 0;
		Log("Shadow textures opened: %ux%u, generation %u, flags %X/%X", W.ShadowWidth, W.ShadowHeight, generation, (unsigned)desc.Flags,
			(unsigned)W.ShadowVisibility[0]->GetDesc().Flags);

		return true;
	}

	struct ShadowWork
	{
		uint64_t Frame;
		rt::ShadowCamera Camera;
		float Sun[4];
		uint32_t Slot;
		// The trace also copied its input and output to a readback set (Save view diagnostics)
		bool Readback;
	};

	// Readback of a shadow frame's input and output for the Save view diagnostics, two sets for the flicker check
	struct ShadowReadbackSet
	{
		ComPtr<ID3D12Resource> Depth;
		ComPtr<ID3D12Resource> Visibility;
		D3D12_PLACED_SUBRESOURCE_FOOTPRINT DepthFootprint;
		D3D12_PLACED_SUBRESOURCE_FOOTPRINT VisibilityFootprint;
	};

	ShadowReadbackSet ShadowReadbacks[2];
	// The Save view frame's
	ShadowReadbackSet& ShadowReadback = ShadowReadbacks[0];

	bool RecordShadowReadback(ID3D12GraphicsCommandList4* list, uint32_t slot, ShadowReadbackSet& set)
	{
		ID3D12Resource* sources[2] = { W.ShadowDepth[slot].Get(), W.ShadowVisibility[slot].Get() };
		ComPtr<ID3D12Resource>* targets[2] = { &set.Depth, &set.Visibility };
		D3D12_PLACED_SUBRESOURCE_FOOTPRINT* footprints[2] = { &set.DepthFootprint, &set.VisibilityFootprint };

		for (int i = 0; i < 2; i++)
		{
			D3D12_RESOURCE_DESC desc = sources[i]->GetDesc();
			UINT rows;
			UINT64 rowSize;
			UINT64 total;
			W.Device->GetCopyableFootprints(&desc, 0, 1, 0, footprints[i], &rows, &rowSize, &total);

			if (!*targets[i] || targets[i]->Get()->GetDesc().Width < total)
			{
				*targets[i] = CreateBuffer(W.Device.Get(), total, D3D12_HEAP_TYPE_READBACK, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_FLAG_NONE,
					L"Shadow readback");
			}

			if (!*targets[i])
			{
				return false;
			}

			D3D12_TEXTURE_COPY_LOCATION source = {};
			source.pResource = sources[i];
			source.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
			D3D12_TEXTURE_COPY_LOCATION destination = {};
			destination.pResource = targets[i]->Get();
			destination.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
			destination.PlacedFootprint = *footprints[i];
			list->CopyTextureRegion(&destination, 0, 0, 0, &source, nullptr);
		}

		return true;
	}

	void WriteBmp(const wchar_t* path, const uint8_t* rgba, uint32_t width, uint32_t height, uint32_t rowPitch);

	// ---- Flicker diagnostics: Save view also compares the saved shadow frame with the next one the worker traces,
	// input (depth, normals, camera, sun, TLAS instances) and output, to tell what changes from frame to frame.

	struct InstanceRecord
	{
		uint64_t Hash;
		rt::DrawItem Item;
		uint32_t Triangles;
	};

	struct ShadowSnapshot
	{
		uint64_t Frame = 0;
		rt::ShadowCamera Camera = {};
		float Sun[4] = {};
		std::vector<uint64_t> DepthNormal;
		std::vector<uint8_t> Visibility;
		std::vector<InstanceRecord> Instances;
	};

	// The TLAS instances of the frame being recorded, and of the published TLAS (under W.TlasMutex)
	std::vector<InstanceRecord> FrameInstances;
	std::vector<InstanceRecord> PublishedInstances;
	ShadowSnapshot FirstSnapshot;
	// After a dump: 2 = take the first of two consecutive traced frames, 1 = take the second and compare (the dump
	// frame itself is followed by a long gap while its images are written)
	int CompareStage = 0;
	std::atomic<bool> CompareNext = false;
	const struct ShadowWork* FirstWork = nullptr;
	// Then FlickerFrames more frames compared with the first: per frame flips and instance changes, and every pixel
	// that flipped at some point
	constexpr int FlickerFrames = 60;
	std::vector<uint8_t> EverFlipped;

	uint64_t HashInstance(const D3D12_RAYTRACING_INSTANCE_DESC& instance)
	{
		const uint8_t* bytes = reinterpret_cast<const uint8_t*>(&instance);
		uint64_t hash = 1469598103934665603ull;

		for (size_t i = 0; i < sizeof(instance); i++)
		{
			hash = (hash ^ bytes[i]) * 1099511628211ull;
		}

		return hash;
	}

	bool TakeSnapshot(const ShadowWork& work, ShadowSnapshot& snapshot, ShadowReadbackSet& set)
	{
		uint32_t width = W.ShadowWidth;
		uint32_t height = W.ShadowHeight;
		uint8_t* depthData = nullptr;
		uint8_t* visibilityData = nullptr;
		D3D12_RANGE all = { 0, (SIZE_T)set.Depth->GetDesc().Width };
		D3D12_RANGE allVisibility = { 0, (SIZE_T)set.Visibility->GetDesc().Width };

		if (FAILED(set.Depth->Map(0, &all, reinterpret_cast<void**>(&depthData))) ||
			FAILED(set.Visibility->Map(0, &allVisibility, reinterpret_cast<void**>(&visibilityData))))
		{
			return false;
		}

		snapshot.Frame = work.Frame;
		snapshot.Camera = work.Camera;
		memcpy(snapshot.Sun, work.Sun, sizeof(snapshot.Sun));
		snapshot.DepthNormal.resize((size_t)width * height);
		snapshot.Visibility.resize((size_t)width * height);

		for (uint32_t y = 0; y < height; y++)
		{
			memcpy(&snapshot.DepthNormal[(size_t)y * width], depthData + set.DepthFootprint.Footprint.RowPitch * y, (size_t)width * 8);
			memcpy(&snapshot.Visibility[(size_t)y * width], visibilityData + set.VisibilityFootprint.Footprint.RowPitch * y, width);
		}

		set.Depth->Unmap(0, nullptr);
		set.Visibility->Unmap(0, nullptr);

		return true;
	}

	void TrackFlips(const ShadowSnapshot& first, const ShadowSnapshot& later)
	{
		if (first.Visibility.size() != later.Visibility.size() || EverFlipped.size() != first.Visibility.size())
		{
			return;
		}

		uint32_t flips = 0;
		uint32_t flipsSameInput = 0;

		for (size_t i = 0; i < first.Visibility.size(); i++)
		{
			bool flipped = (first.Visibility[i] > 127) != (later.Visibility[i] > 127);
			bool sameInput = first.DepthNormal[i] == later.DepthNormal[i];
			flips += flipped;
			flipsSameInput += flipped && sameInput;
			EverFlipped[i] |= flipped ? (sameInput ? 2 : 1) : 0;
		}

		std::unordered_map<uint64_t, int> counts;

		for (const InstanceRecord& record : first.Instances)
		{
			counts[record.Hash]++;
		}

		for (const InstanceRecord& record : later.Instances)
		{
			counts[record.Hash]--;
		}

		uint32_t onlyFirst = 0;
		uint32_t onlyLater = 0;

		for (const auto& [hash, count] : counts)
		{
			onlyFirst += count > 0 ? count : 0;
			onlyLater += count < 0 ? -count : 0;
		}

		float sunDot = 0.0f;

		for (int i = 0; i < 3; i++)
		{
			sunDot += first.Sun[i] * later.Sun[i];
		}

		Log("  frame %llu: %u flips from frame %llu (%u with the same input), %zu instances, %u gone, %u new, sun turned %.4f deg",
			(unsigned long long)later.Frame, flips, (unsigned long long)first.Frame, flipsSameInput, later.Instances.size(), onlyFirst, onlyLater,
			std::acos(std::clamp(sunDot, -1.0f, 1.0f)) * 57.29578f);
	}

	// Red: flipped at some point with the same depth and normal (the scene changed), yellow: only with changed input
	void WriteEverFlipped(const std::wstring& stem)
	{
		uint32_t width = W.ShadowWidth;
		uint32_t height = W.ShadowHeight;

		if (EverFlipped.size() != (size_t)width * height || FirstSnapshot.Visibility.size() != EverFlipped.size())
		{
			return;
		}

		std::vector<uint8_t> image((size_t)width * height * 4);
		uint32_t red = 0;

		for (size_t i = 0; i < EverFlipped.size(); i++)
		{
			uint8_t* pixel = &image[i * 4];
			uint8_t grey = (uint8_t)(FirstSnapshot.Visibility[i] / 3 + 40);
			pixel[0] = EverFlipped[i] ? 255 : grey;
			pixel[1] = EverFlipped[i] == 1 ? 255 : grey * (EverFlipped[i] == 0);
			pixel[2] = EverFlipped[i] ? 0 : grey;
			red += (EverFlipped[i] & 2) != 0;
		}

		Log("Flicker check done: %u pixels flipped with unchanged input at some point", red);
		std::wstring path = stem + L"Shadow_Flicker.bmp";
		WriteBmp(path.c_str(), image.data(), width, height, width * 4);
	}

	void CompareSnapshots(const ShadowSnapshot& a, const ShadowSnapshot& b, const std::wstring& stem)
	{
		uint32_t width = W.ShadowWidth;
		uint32_t height = W.ShadowHeight;

		if (a.DepthNormal.size() != b.DepthNormal.size())
		{
			Log("Flicker check: the frames differ in size");

			return;
		}

		float eyeMove = 0.0f;
		float forwardDot = 0.0f;
		float sunDot = 0.0f;

		for (int i = 0; i < 3; i++)
		{
			eyeMove += (a.Camera.Eye[i] - b.Camera.Eye[i]) * (a.Camera.Eye[i] - b.Camera.Eye[i]);
			forwardDot += a.Camera.Forward[i] * b.Camera.Forward[i];
			sunDot += a.Sun[i] * b.Sun[i];
		}

		Log("Flicker check: frame %llu vs %llu, eye moved %.4f m, view turned %.4f deg, sun turned %.4f deg", (unsigned long long)a.Frame,
			(unsigned long long)b.Frame, std::sqrt(eyeMove), std::acos(std::clamp(forwardDot, -1.0f, 1.0f)) * 57.29578f,
			std::acos(std::clamp(sunDot, -1.0f, 1.0f)) * 57.29578f);

		// Pixels: input changed (depth or normal), output flipped with or without an input change
		uint32_t depthChanged = 0;
		uint32_t normalChanged = 0;
		uint32_t flipped = 0;
		uint32_t flippedSameInput = 0;
		std::vector<uint8_t> image((size_t)width * height * 4);

		for (size_t i = 0; i < a.DepthNormal.size(); i++)
		{
			bool depthDiffers = (a.DepthNormal[i] & 0xFFFFFFFFull) != (b.DepthNormal[i] & 0xFFFFFFFFull);
			bool normalDiffers = (a.DepthNormal[i] >> 32) != (b.DepthNormal[i] >> 32);
			bool flips = (a.Visibility[i] > 127) != (b.Visibility[i] > 127);
			depthChanged += depthDiffers;
			normalChanged += normalDiffers;
			flipped += flips;
			flippedSameInput += flips && !depthDiffers && !normalDiffers;

			// Red: flipped with identical input (the scene changed), yellow: flipped with changed input, else grey
			uint8_t* pixel = &image[i * 4];
			uint8_t grey = (uint8_t)(a.Visibility[i] / 3 + 40);

			if (flips && !depthDiffers && !normalDiffers)
			{
				pixel[0] = 255; pixel[1] = 0; pixel[2] = 0;
			}
			else if (flips)
			{
				pixel[0] = 255; pixel[1] = 255; pixel[2] = 0;
			}
			else
			{
				pixel[0] = pixel[1] = pixel[2] = grey;
			}
		}

		Log("  pixels: %u with another depth, %u with another normal, %u shadow flips (%u with identical depth and normal)", depthChanged, normalChanged,
			flipped, flippedSameInput);

		// Instances only in one of the frames
		std::unordered_map<uint64_t, int> counts;

		for (const InstanceRecord& record : a.Instances)
		{
			counts[record.Hash]++;
		}

		for (const InstanceRecord& record : b.Instances)
		{
			counts[record.Hash]--;
		}

		auto logOnly = [&](const std::vector<InstanceRecord>& records, int sign, const char* label)
		{
			uint32_t count = 0;
			uint32_t logged = 0;
			std::unordered_map<uint64_t, int> remaining = counts;

			for (const InstanceRecord& record : records)
			{
				int& left = remaining[record.Hash];

				if (left * sign > 0)
				{
					left -= sign;
					count++;

					if (logged++ < 12)
					{
						const rt::DrawItem& item = record.Item;
						Log("    only in %s: vb %u ib %u (start %u, count %u), %u triangles, at %.2f %.2f %.2f", label, item.VertexBuffer, item.IndexBuffer,
							item.StartIndex, item.IndexCount, record.Triangles, item.World[3], item.World[7], item.World[11]);
					}
				}
			}

			return count;
		};

		Log("  instances: %zu and %zu", a.Instances.size(), b.Instances.size());
		uint32_t onlyFirst = logOnly(a.Instances, 1, "the first");
		uint32_t onlySecond = logOnly(b.Instances, -1, "the second");
		Log("  %u instances only in the first frame, %u only in the second (a changed transform counts in both)", onlyFirst, onlySecond);

		std::wstring path = stem + L"Shadow_Diff.bmp";
		WriteBmp(path.c_str(), image.data(), width, height, width * 4);
	}

	// Logs pixel classes and the center pixel, writes the depth and visibility as images next to the view dump
	void AnalyzeShadowReadback(const ShadowWork& work, const rt::ShadowState& shadows, const std::wstring& stem)
	{
		uint32_t width = W.ShadowWidth;
		uint32_t height = W.ShadowHeight;
		uint8_t* depthData = nullptr;
		uint8_t* visibilityData = nullptr;
		D3D12_RANGE all = { 0, (SIZE_T)ShadowReadback.Depth->GetDesc().Width };
		D3D12_RANGE allVisibility = { 0, (SIZE_T)ShadowReadback.Visibility->GetDesc().Width };

		if (FAILED(ShadowReadback.Depth->Map(0, &all, reinterpret_cast<void**>(&depthData))) ||
			FAILED(ShadowReadback.Visibility->Map(0, &allVisibility, reinterpret_cast<void**>(&visibilityData))))
		{
			return;
		}

		uint32_t sky = 0, shadowed = 0, lit = 0, partial = 0;
		float minDepth = FLT_MAX, maxDepth = 0.0f;
		std::vector<uint8_t> depthImage((size_t)width * height * 4);
		std::vector<uint8_t> visibilityImage((size_t)width * height * 4);

		auto readDepth = [&](uint32_t x, uint32_t y, uint16_t* raw)
		{
			memcpy(raw, depthData + ShadowReadback.DepthFootprint.Footprint.RowPitch * y + x * 8, 8);
			uint32_t bits = raw[0] | ((uint32_t)raw[1] << 16);
			float depth;
			memcpy(&depth, &bits, 4);

			return depth;
		};

		for (uint32_t y = 0; y < height; y++)
		{
			for (uint32_t x = 0; x < width; x++)
			{
				uint16_t raw[4];
				float depth = readDepth(x, y, raw);
				uint8_t visibility = visibilityData[ShadowReadback.VisibilityFootprint.Footprint.RowPitch * y + x];
				bool isSky = !(depth > 0.0f);
				sky += isSky;
				shadowed += !isSky && visibility < 8;
				lit += !isSky && visibility > 247;
				partial += !isSky && visibility >= 8 && visibility <= 247;

				if (!isSky)
				{
					minDepth = std::min(minDepth, depth);
					maxDepth = std::max(maxDepth, depth);
				}

				uint8_t shade = isSky ? 0 : (uint8_t)std::clamp(255.0f - depth * 255.0f / 300.0f, 16.0f, 255.0f);
				uint8_t* depthPixel = &depthImage[((size_t)y * width + x) * 4];
				depthPixel[0] = depthPixel[1] = depthPixel[2] = shade;
				uint8_t* visibilityPixel = &visibilityImage[((size_t)y * width + x) * 4];
				visibilityPixel[0] = visibilityPixel[1] = visibilityPixel[2] = isSky ? 64 : visibility;
			}
		}

		Log("Shadow frame %llu: %u sky, %u shadowed, %u lit, %u partial pixels, depth %.2f..%.2f", (unsigned long long)work.Frame, sky, shadowed, lit, partial,
			minDepth == FLT_MAX ? 0.0f : minDepth, maxDepth);

		uint16_t raw[4];
		float depth = readDepth(width / 2, height / 2, raw);
		const rt::ShadowCamera& c = work.Camera;
		float world[3];

		for (int i = 0; i < 3; i++)
		{
			world[i] = c.Eye[i] + c.Forward[i] * depth;
		}

		Log("  center: depth %.3f (raw %04X %04X), normal %04X %04X, world %.2f %.2f %.2f, visibility %u", depth, raw[0], raw[1], raw[2], raw[3], world[0],
			world[1], world[2], visibilityData[ShadowReadback.VisibilityFootprint.Footprint.RowPitch * (height / 2) + width / 2]);
		Log("  camera eye %.2f %.2f %.2f forward %.3f %.3f %.3f right %.3f %.3f %.3f up %.3f %.3f %.3f", c.Eye[0], c.Eye[1], c.Eye[2], c.Forward[0],
			c.Forward[1], c.Forward[2], c.Right[0], c.Right[1], c.Right[2], c.Up[0], c.Up[1], c.Up[2]);
		Log("  sun %.3f %.3f %.3f, flags %u, normal bias %.3f, depth bias %.4f", work.Sun[0], work.Sun[1], work.Sun[2], shadows.Flags, shadows.NormalBias,
			shadows.DepthBias);

		ShadowReadback.Depth->Unmap(0, nullptr);
		ShadowReadback.Visibility->Unmap(0, nullptr);

		// The dump frame traced the scene comparison instead (Shadow.hlsl): grey = the rendered surface is in the
		// scene, blue = the scene has something in front of it, red = the scene's surface is behind it, magenta =
		// nothing there
		uint32_t classes[4] = {};

		for (size_t i = 0; i < (size_t)width * height; i++)
		{
			uint8_t* pixel = &visibilityImage[i * 4];

			if (pixel[0] == 64 && pixel[1] == 64)
			{
				continue;
			}

			uint8_t code = pixel[0];
			int index = code < 64 ? 0 : code < 160 ? 1 : code < 223 ? 2 : 3;
			classes[index]++;
			static const uint8_t colors[4][3] = { { 40, 80, 255 }, { 150, 150, 150 }, { 255, 40, 40 }, { 255, 0, 255 } };
			memcpy(pixel, colors[index], 3);
		}

		uint32_t total = classes[0] + classes[1] + classes[2] + classes[3];
		Log("  scene vs rendered surfaces: %.1f%% match, %.1f%% something in front, %.1f%% scene surface behind, %.1f%% nothing there",
			total ? 100.0 * classes[1] / total : 0.0, total ? 100.0 * classes[0] / total : 0.0, total ? 100.0 * classes[2] / total : 0.0,
			total ? 100.0 * classes[3] / total : 0.0);

		std::wstring depthPath = stem + L"Shadow_Depth.bmp";
		std::wstring mismatchPath = stem + L"Shadow_Mismatch.bmp";
		WriteBmp(depthPath.c_str(), depthImage.data(), width, height, width * 4);
		WriteBmp(mismatchPath.c_str(), visibilityImage.data(), width, height, width * 4);
	}

	// Claims the newest published shadow frame and records its trace, Frame = 0 if there's none
	// mismatch: the Save view's comparison of the scene with the rendered surfaces instead of the visibility
	// probe: also record which instances block the 25 probe pixels' rays
	ShadowWork RecordShadow(ID3D12GraphicsCommandList4* list, D3D12_GPU_VIRTUAL_ADDRESS tlas, rt::ShadowState& shadows, bool mismatch, bool probe)
	{
		ShadowWork work = {};

		if (!OpenShadowResources(shadows))
		{
			return work;
		}

		uint32_t slotIndex = 0;

		for (uint32_t i = 0; i < rt::ShadowSlots; i++)
		{
			uint64_t frame = shadows.Slots[i].Frame;

			if (frame > W.LastShadowFrame && frame > work.Frame)
			{
				work.Frame = frame;
				slotIndex = i;
			}
		}

		if (!work.Frame)
		{
			return work;
		}

		// Claim it, then check the game didn't take the slot back meanwhile
		InterlockedExchange64(reinterpret_cast<volatile LONG64*>(&shadows.Processing), (LONG64)work.Frame);
		MemoryBarrier();
		const rt::ShadowSlot& slot = shadows.Slots[slotIndex];
		rt::ShadowCamera camera = slot.Camera;
		float sun[4];
		memcpy(sun, slot.SunDirection, sizeof(sun));
		MemoryBarrier();

		if (slot.Frame != work.Frame)
		{
			InterlockedExchange64(reinterpret_cast<volatile LONG64*>(&shadows.Processing), 0);
			work.Frame = 0;

			return work;
		}

		work.Camera = camera;
		memcpy(work.Sun, sun, sizeof(work.Sun));
		work.Slot = slotIndex;
		W.LastShadowFrame = work.Frame;

		uint32_t constants[ShadowConstantCount] = {};
		memcpy(constants, &camera, sizeof(camera));
		memcpy(constants + 16, sun, sizeof(sun));
		constants[20] = W.ShadowWidth;
		constants[21] = W.ShadowHeight;
		constants[22] = shadows.Flags | (mismatch ? 0x10000u : 0u) | (probe ? 0x20000u : 0u);
		memcpy(constants + 23, &shadows.NormalBias, sizeof(float));
		memcpy(constants + 24, &shadows.DepthBias, sizeof(float));
		memcpy(constants + 25, &shadows.DepthStep, sizeof(float));
		memcpy(constants + 26, &shadows.SunRadius, sizeof(float));
		memcpy(constants + 28, slot.EarthCurvature, sizeof(slot.EarthCurvature));
		memcpy(constants + 32, slot.EarthCurvatureUp, sizeof(slot.EarthCurvatureUp));

		// The textures shared from D3D11 are simultaneous access: always in COMMON, readable and writable without
		// barriers. The fences order them against the game.
		UINT increment = W.Device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
		D3D12_GPU_DESCRIPTOR_HANDLE table = W.ShadowHeap->GetGPUDescriptorHandleForHeapStart();
		table.ptr += (UINT64)increment * slotIndex * 2;

		ID3D12DescriptorHeap* heaps[] = { W.ShadowHeap.Get() };
		list->SetDescriptorHeaps(1, heaps);
		list->SetPipelineState(W.ShadowPipeline.Get());
		list->SetComputeRootSignature(W.ShadowSignature.Get());
		list->SetComputeRoot32BitConstants(0, ShadowConstantCount, constants, 0);
		list->SetComputeRootShaderResourceView(1, tlas);
		list->SetComputeRootDescriptorTable(2, table);
		list->SetComputeRootUnorderedAccessView(3, W.ShadowProbes->GetGPUVirtualAddress());
		list->SetComputeRootShaderResourceView(4, W.AlphaBindings->GetGPUVirtualAddress());
		D3D12_GPU_DESCRIPTOR_HANDLE alphaTable = W.ShadowHeap->GetGPUDescriptorHandleForHeapStart();
		alphaTable.ptr += (UINT64)increment * ShadowHeapSlotDescriptors;
		list->SetComputeRootDescriptorTable(5, alphaTable);
		alphaTable.ptr += (UINT64)increment * MaxAlphaMeshes;
		list->SetComputeRootDescriptorTable(6, alphaTable);
		list->Dispatch((W.ShadowWidth + 7) / 8, (W.ShadowHeight + 7) / 8, 1);

		if (probe)
		{
			D3D12_RESOURCE_BARRIER barriers[2] = {};
			barriers[0].Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
			barriers[1].Transition.pResource = W.ShadowProbes.Get();
			barriers[1].Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
			barriers[1].Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
			barriers[1].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
			list->ResourceBarrier(2, barriers);
			list->CopyBufferRegion(W.ShadowProbeReadback.Get(), 0, W.ShadowProbes.Get(), 0, ProbeCount * 16);
			std::swap(barriers[1].Transition.StateBefore, barriers[1].Transition.StateAfter);
			list->ResourceBarrier(1, &barriers[1]);
		}

		return work;
	}

	bool EnsureViewTexture(uint32_t height)
	{
		if (W.ViewTexture && W.ViewHeight == height)
		{
			return true;
		}

		D3D12_HEAP_PROPERTIES heapProperties = {};
		heapProperties.Type = D3D12_HEAP_TYPE_DEFAULT;

		D3D12_RESOURCE_DESC desc = {};
		desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
		desc.Width = ViewWidth;
		desc.Height = height * ViewModes;
		desc.DepthOrArraySize = 1;
		desc.MipLevels = 1;
		desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
		desc.SampleDesc.Count = 1;
		desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;

		W.ViewTexture.Reset();

		if (FAILED(W.Device->CreateCommittedResource(&heapProperties, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, nullptr,
			IID_PPV_ARGS(&W.ViewTexture))))
		{
			return false;
		}

		W.ViewTexture->SetName(L"View");

		D3D12_UNORDERED_ACCESS_VIEW_DESC uav = {};
		uav.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
		uav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
		W.Device->CreateUnorderedAccessView(W.ViewTexture.Get(), nullptr, &uav, W.TraceHeap->GetCPUDescriptorHandleForHeapStart());

		D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint;
		UINT rows;
		UINT64 rowSize;
		UINT64 total;
		W.Device->GetCopyableFootprints(&desc, 0, 1, 0, &footprint, &rows, &rowSize, &total);
		W.ViewRowPitch = footprint.Footprint.RowPitch;
		W.ViewReadback = CreateBuffer(W.Device.Get(), total, D3D12_HEAP_TYPE_READBACK, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_FLAG_NONE, L"View readback");
		W.ViewHeight = height;

		return W.ViewReadback != nullptr;
	}

	void WriteBmp(const wchar_t* path, const uint8_t* rgba, uint32_t width, uint32_t height, uint32_t rowPitch)
	{
		FILE* file = _wfopen(path, L"wb");

		if (!file)
		{
			Log("Can't write %ls", path);

			return;
		}

		uint32_t stride = width * 3;
		uint32_t imageSize = stride * height;
		uint8_t header[54] = { 'B', 'M' };
		*reinterpret_cast<uint32_t*>(header + 2) = 54 + imageSize;
		*reinterpret_cast<uint32_t*>(header + 10) = 54;
		*reinterpret_cast<uint32_t*>(header + 14) = 40;
		*reinterpret_cast<int32_t*>(header + 18) = (int32_t)width;
		*reinterpret_cast<int32_t*>(header + 22) = (int32_t)height;
		*reinterpret_cast<uint16_t*>(header + 26) = 1;
		*reinterpret_cast<uint16_t*>(header + 28) = 24;
		*reinterpret_cast<uint32_t*>(header + 34) = imageSize;
		fwrite(header, 1, sizeof(header), file);

		std::vector<uint8_t> row(stride);

		for (int y = (int)height - 1; y >= 0; y--)
		{
			const uint8_t* source = rgba + (size_t)y * rowPitch;

			for (uint32_t x = 0; x < width; x++)
			{
				row[x * 3 + 0] = source[x * 4 + 2];
				row[x * 3 + 1] = source[x * 4 + 1];
				row[x * 3 + 2] = source[x * 4 + 0];
			}

			fwrite(row.data(), 1, stride, file);
		}

		fclose(file);
	}

	// ---- Frame

	struct FrameInput
	{
		std::vector<rt::DrawItem> Items;
		std::vector<rt::SkinnedItem> Skinned;
		std::vector<rt::DynamicItem> Dynamic;
		// float3 per vertex, see DynamicItem
		std::vector<uint8_t> DynamicData;
		rt::WorkerSettings Settings;
		// The shadow frame this scene belongs to (sent at its lighting pass), 0 if sent at Present
		uint64_t ShadowFrame;
		float WindTime;
		float WindWeather;
		float Camera[16];
		bool CameraValid;
		bool Dump;
	};

	void UavBarrier()
	{
		D3D12_RESOURCE_BARRIER barrier = {};
		barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
		W.List->ResourceBarrier(1, &barrier);
	}

	void Transition(ID3D12Resource* resource, D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after)
	{
		D3D12_RESOURCE_BARRIER barrier = {};
		barrier.Transition.pResource = resource;
		barrier.Transition.StateBefore = before;
		barrier.Transition.StateAfter = after;
		barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
		W.List->ResourceBarrier(1, &barrier);
	}

	bool EnsureBuffer(ComPtr<ID3D12Resource>& buffer, uint64_t size, D3D12_HEAP_TYPE heap, D3D12_RESOURCE_STATES state, D3D12_RESOURCE_FLAGS flags,
		const wchar_t* name)
	{
		if (buffer && buffer->GetDesc().Width >= size)
		{
			return true;
		}

		buffer = CreateBuffer(W.Device.Get(), Align(size + size / 2, 65536), heap, state, flags, name);

		return buffer != nullptr;
	}

	struct PendingBuild
	{
		uint64_t Key;
		const rt::DrawItem* Item;
		PreparedMesh Mesh;
		uint64_t VertexOffset;
		uint64_t IndexOffset;
		uint64_t ScratchOffset;
		D3D12_RAYTRACING_GEOMETRY_DESC Geometry;
		D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS Inputs;
		D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO Prebuild;
	};

	uint32_t PendingMeshes = 0;

	uint64_t PersistKey(uint64_t meshKey, uint64_t worldHash)
	{
		return (meshKey ^ worldHash) * 1099511628211ull;
	}

	struct PersistedInstance
	{
		uint64_t Frame = 0;
		// Frames this mesh was drawn with exactly this transform. A moving object's transforms are seen once each.
		uint32_t Sightings = 0;
		uint64_t MeshKey = 0;
		rt::DrawItem Item;
	};

	struct DrawnPosition
	{
		float X, Y, Z;
	};

	// Every static instance drawn lately, by mesh and transform (see the TLAS loop)
	std::unordered_map<uint64_t, PersistedInstance> Persisted;
	constexpr uint64_t PersistFrames = 20;
	// An instance seen this often at exactly one transform stands still. The game culls such an object once it's off
	// screen (vines aren't in the cascades), its shadow can still be in view, so it's kept far longer, while it's close.
	constexpr uint32_t StationarySightings = 8;
	constexpr uint64_t StationaryPersistFrames = 3600;
	constexpr float StationaryPersistDistance = 200.0f;
	// A kept instance is taken to have moved when its mesh is drawn this close to it. Seen only once it could be anything
	// moving, seen more often it's only dropped for a draw practically on top of it: the same mesh placed nearby stays.
	constexpr float MovedDistance = 5.0f;
	constexpr float StationaryMovedDistance = 0.5f;

	uint64_t HashWorld(const float* world)
	{
		const uint8_t* bytes = reinterpret_cast<const uint8_t*>(world);
		uint64_t hash = 1469598103934665603ull;

		for (size_t i = 0; i < 12 * sizeof(float); i++)
		{
			hash = (hash ^ bytes[i]) * 1099511628211ull;
		}

		return hash;
	}

	// Two meshes drawn with the same transform that are LODs of one object: intersection over union of their local
	// bounds > 0.5, volumes within 2x
	bool SimilarBounds(const Mesh& a, const Mesh& b)
	{
		auto volume = [](const float* minimum, const float* maximum)
		{
			float result = 1.0f;

			for (int axis = 0; axis < 3; axis++)
			{
				result *= std::max(maximum[axis] - minimum[axis], 0.01f);
			}

			return result;
		};

		float overlapMin[3];
		float overlapMax[3];

		for (int axis = 0; axis < 3; axis++)
		{
			overlapMin[axis] = std::max(a.Min[axis], b.Min[axis]);
			overlapMax[axis] = std::min(a.Max[axis], b.Max[axis]);

			if (overlapMax[axis] <= overlapMin[axis])
			{
				return false;
			}
		}

		float volumeA = volume(a.Min, a.Max);
		float volumeB = volume(b.Min, b.Max);
		float overlap = volume(overlapMin, overlapMax);

		return overlap / (volumeA + volumeB - overlap) > 0.5f && std::min(volumeA, volumeB) * 2.0f >= std::max(volumeA, volumeB);
	}

	// Whether a draw of mesh can be left out because other, drawn with the same transform, is another LOD of it.
	// Alpha tested draws stay: a tree's canopy in the cascades is the whole shadow caster, the main view's has about half
	// its cards. Parts of one vertex buffer stay too: they share their vertices, so they can't shadow each other in
	// patches the way two separately built LODs do.
	bool IsOtherLod(const rt::DrawItem& item, const Mesh& mesh, const Mesh& other)
	{
		return !item.AlphaTexture && mesh.VertexBuffer != other.VertexBuffer && SimilarBounds(mesh, other);
	}

	// Other passes (shadow cascades, the reflection) draw some objects with another LOD than the main view. Both in
	// the scene, the visible surface starts its rays inside the other one: patchy self shadows. A draw the main view
	// didn't make is left out when the main view drew a different mesh with similar bounds (SimilarBounds) at the same
	// transform. Different parts of one object (the ship's hull, masts and glass
	// share its transform) have dissimilar bounds and stay, so do objects only another pass drew.
	// dropped: each left out draw -> the mesh key of the main view draw it lost to
	uint32_t FindOtherPassLods(const std::vector<rt::DrawItem>& items, std::unordered_map<const rt::DrawItem*, uint64_t>& dropped)
	{
		struct MainDraw
		{
			uint64_t Key;
			const Mesh* Mesh;
		};

		static std::unordered_map<uint64_t, std::vector<MainDraw>> mainByWorld;
		mainByWorld.clear();
		dropped.clear();

		for (const rt::DrawItem& item : items)
		{
			if (item.Flags & rt::DrawItemMainView)
			{
				uint64_t key = MeshKey(item);
				auto mesh = W.Meshes.find(key);

				if (mesh != W.Meshes.end())
				{
					mainByWorld[HashWorld(item.World)].push_back({ key, &mesh->second });
				}
			}
		}

		for (const rt::DrawItem& item : items)
		{
			if (item.Flags & rt::DrawItemMainView)
			{
				continue;
			}

			auto main = mainByWorld.find(HashWorld(item.World));
			uint64_t key = MeshKey(item);
			auto mesh = W.Meshes.find(key);

			if (main == mainByWorld.end() || mesh == W.Meshes.end())
			{
				continue;
			}

			for (const MainDraw& draw : main->second)
			{
				if (draw.Key != key && IsOtherLod(item, mesh->second, *draw.Mesh))
				{
					dropped[&item] = draw.Key;
					break;
				}
			}
		}

		return (uint32_t)dropped.size();
	}

	// A posed skinned draw of this frame, instanced in the TLAS
	struct SkinDraw
	{
		const rt::SkinnedItem* Item;
		uint64_t Key;
		SkinMesh* Mesh;
		uint32_t Instance;
		uint64_t BonesOffset;
		uint64_t ScratchOffset;
	};

	constexpr uint32_t MaxSkinInstancesPerMesh = 256;
	constexpr uint64_t BonesStride = 2048;

	D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS SkinBlasInputs(const SkinMesh& mesh, D3D12_GPU_VIRTUAL_ADDRESS positions,
		D3D12_RAYTRACING_GEOMETRY_DESC& geometry)
	{
		geometry = {};
		geometry.Type = D3D12_RAYTRACING_GEOMETRY_TYPE_TRIANGLES;
		geometry.Flags = D3D12_RAYTRACING_GEOMETRY_FLAG_OPAQUE;
		geometry.Triangles.VertexFormat = DXGI_FORMAT_R32G32B32_FLOAT;
		geometry.Triangles.VertexCount = mesh.VertexCount;
		geometry.Triangles.VertexBuffer.StartAddress = positions;
		geometry.Triangles.VertexBuffer.StrideInBytes = 12;
		geometry.Triangles.IndexFormat = DXGI_FORMAT_R32_UINT;
		geometry.Triangles.IndexCount = mesh.IndexCount;
		geometry.Triangles.IndexBuffer = mesh.Buffer ? mesh.Buffer->GetGPUVirtualAddress() + mesh.IndexOffset : 0;

		D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS inputs = {};
		inputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL;
		inputs.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_ALLOW_UPDATE | D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_BUILD;
		inputs.NumDescs = 1;
		inputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
		inputs.pGeometryDescs = &geometry;

		return inputs;
	}

	// Wind.hlsli's Constants
	struct SkinConstants
	{
		uint32_t VertexCount;
		float PositionScale;
		float WindFactor;
		float WindNoise;
		float WindTime;
		float WindWeather;
		float Padding[2];
		float GlobalWind[4];
		float World[12];
	};

	static_assert(sizeof(SkinConstants) == SkinConstantCount * 4, "SkinConstants differs from Wind.hlsli");

	// Whether the draw has wind and is close enough for it
	bool WindActive(const FrameInput& input, const rt::DrawItem& item)
	{
		float limit = input.Settings.WindDistance;

		if (limit <= 0.0f || (!item.WindFactor && !item.WindNoise) || item.WindNormalOffset == rt::NoBlendElement)
		{
			return false;
		}

		if (!input.CameraValid)
		{
			return true;
		}

		const float* eye = input.Camera + 12;
		float dx = item.World[3] - eye[0];
		float dy = item.World[7] - eye[1];
		float dz = item.World[11] - eye[2];

		return dx * dx + dy * dy + dz * dz <= limit * limit;
	}

	SkinConstants MakeSkinConstants(const FrameInput& input, const rt::DrawItem& item, uint32_t vertexCount, float positionScale)
	{
		SkinConstants constants = {};
		constants.VertexCount = vertexCount;
		constants.PositionScale = positionScale;

		if (WindActive(input, item))
		{
			constants.WindFactor = item.WindFactor;
			constants.WindNoise = item.WindNoise;
		}

		constants.WindTime = input.WindTime;
		constants.WindWeather = input.WindWeather;
		memcpy(constants.GlobalWind, item.WindGlobal, sizeof(constants.GlobalWind));
		memcpy(constants.World, item.World, sizeof(constants.World));

		return constants;
	}

	// Prepares the frame's new skinned meshes (within what's left of the frame's budget), poses every skinned draw and
	// builds or refits its BLAS. Leaves the BLAS writes unfenced, the caller's UAV barrier precedes the TLAS build.
	void RecordSkinning(const FrameInput& input, uint32_t newMeshes, uint64_t newTriangles, std::vector<SkinDraw>& draws)
	{
		draws.clear();

		if (!W.SkinPipeline || input.Skinned.empty())
		{
			return;
		}

		struct NewMesh
		{
			uint64_t Key;
			const rt::SkinnedItem* Item;
			PreparedMesh Mesh;
			std::vector<SkinVertex> Vertices;
			uint64_t UploadOffset;
			uint64_t Size;
			uint64_t IndexOffset;
		};

		std::vector<NewMesh> created;
		std::unordered_set<uint64_t> createdKeys;

		for (const rt::SkinnedItem& item : input.Skinned)
		{
			uint64_t key = SkinKey(item);

			if (W.SkinMeshes.contains(key) || W.Banned.contains(key) || createdKeys.contains(key))
			{
				continue;
			}

			if (created.size() >= newMeshes || newTriangles == 0)
			{
				PendingMeshes++;
				continue;
			}

			NewMesh fresh = {};
			PrepareResult result = PrepareMesh(item.Base, FLT_MAX, fresh.Mesh, &item, &fresh.Vertices);

			if (result == PrepareResult::NotReady)
			{
				PendingMeshes++;
				continue;
			}

			if (result != PrepareResult::Ok)
			{
				BanReason reason = result == PrepareResult::OutOfRange ? BanOutOfRange : result == PrepareResult::Empty ? BanEmpty : BanFormat;
				W.Banned[key] = { reason, item.Base.VertexBuffer, item.Base.IndexBuffer };
				W.BannedCount[reason]++;
				TrackKey(key, item.Base.VertexBuffer, item.Base.IndexBuffer);
				continue;
			}

			uint64_t triangles = fresh.Mesh.Indices.size() / 3;
			newTriangles -= std::min(newTriangles, triangles);
			fresh.Key = key;
			fresh.Item = &item;
			fresh.IndexOffset = Align(fresh.Vertices.size() * sizeof(SkinVertex), 256);
			fresh.Size = fresh.IndexOffset + fresh.Mesh.Indices.size() * sizeof(uint32_t);
			createdKeys.insert(key);
			created.push_back(std::move(fresh));
		}

		uint64_t uploadSize = 0;

		for (NewMesh& fresh : created)
		{
			fresh.UploadOffset = uploadSize;
			uploadSize = Align(uploadSize + fresh.Size, 256);
		}

		uint64_t bonesStart = uploadSize;
		uploadSize += input.Skinned.size() * BonesStride;

		if (!EnsureBuffer(W.SkinUpload, uploadSize, D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ, D3D12_RESOURCE_FLAG_NONE, L"Skinning upload"))
		{
			return;
		}

		uint8_t* mapped = nullptr;
		D3D12_RANGE noRead = { 0, 0 };

		if (FAILED(W.SkinUpload->Map(0, &noRead, reinterpret_cast<void**>(&mapped))))
		{
			return;
		}

		// The new meshes' bind poses and indices, copied to their own default heap buffers
		std::vector<D3D12_RESOURCE_BARRIER> barriers;

		for (NewMesh& fresh : created)
		{
			SkinMesh mesh = {};
			mesh.Buffer = CreateBuffer(W.Device.Get(), fresh.Size, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_FLAG_NONE,
				L"Skinned mesh");

			if (!mesh.Buffer)
			{
				continue;
			}

			memcpy(mapped + fresh.UploadOffset, fresh.Vertices.data(), fresh.Vertices.size() * sizeof(SkinVertex));
			memcpy(mapped + fresh.UploadOffset + fresh.IndexOffset, fresh.Mesh.Indices.data(), fresh.Mesh.Indices.size() * sizeof(uint32_t));
			W.List->CopyBufferRegion(mesh.Buffer.Get(), 0, W.SkinUpload.Get(), fresh.UploadOffset, fresh.Size);

			D3D12_RESOURCE_BARRIER barrier = {};
			barrier.Transition.pResource = mesh.Buffer.Get();
			barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
			barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
			barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
			barriers.push_back(barrier);

			mesh.IndexOffset = fresh.IndexOffset;
			mesh.VertexCount = (uint32_t)fresh.Vertices.size();
			mesh.IndexCount = (uint32_t)fresh.Mesh.Indices.size();
			D3D12_RAYTRACING_GEOMETRY_DESC geometry;
			D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS inputs = SkinBlasInputs(mesh, 0, geometry);
			W.Device->GetRaytracingAccelerationStructurePrebuildInfo(&inputs, &mesh.Prebuild);
			W.SkinMeshes[fresh.Key] = std::move(mesh);
			TrackKey(fresh.Key, fresh.Item->Base.VertexBuffer, fresh.Item->Base.IndexBuffer);
		}

		// Every draw of a prepared mesh gets an instance and this frame's bones
		std::unordered_map<uint64_t, uint32_t> ordinals;
		uint64_t scratchSize = 0;

		for (const rt::SkinnedItem& item : input.Skinned)
		{
			uint64_t key = SkinKey(item);
			auto found = W.SkinMeshes.find(key);

			if (found == W.SkinMeshes.end())
			{
				continue;
			}

			SkinMesh& mesh = found->second;
			uint32_t ordinal = ordinals[key]++;

			// Instances are created in ordinal order, after a failed one the later ordinals have none
			if (ordinal >= MaxSkinInstancesPerMesh || ordinal > mesh.Instances.size())
			{
				continue;
			}

			if (ordinal == mesh.Instances.size())
			{
				SkinInstance instance = {};
				instance.Positions = CreateBuffer(W.Device.Get(), (uint64_t)mesh.VertexCount * 12, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_COMMON,
					D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, L"Skinned positions");

				if (!instance.Positions || !AllocateBlas(mesh.Prebuild.ResultDataMaxSizeInBytes, instance.Allocation, instance.Address))
				{
					continue;
				}

				mesh.Instances.push_back(std::move(instance));
			}

			mesh.LastUsed = W.Frame;
			SkinDraw draw = {};
			draw.Item = &item;
			draw.Key = key;
			draw.Mesh = &mesh;
			draw.Instance = ordinal;
			draw.BonesOffset = bonesStart + draws.size() * BonesStride;
			draw.ScratchOffset = scratchSize;
			scratchSize = Align(scratchSize + (mesh.Instances[ordinal].Built ? mesh.Prebuild.UpdateScratchDataSizeInBytes :
				mesh.Prebuild.ScratchDataSizeInBytes), AsAlignment);
			memcpy(mapped + draw.BonesOffset, item.Bones, sizeof(item.Bones));
			draws.push_back(draw);
		}

		W.SkinUpload->Unmap(0, nullptr);

		if (!barriers.empty())
		{
			W.List->ResourceBarrier((UINT)barriers.size(), barriers.data());
		}

		if (draws.empty() || !EnsureBuffer(W.SkinScratch, scratchSize, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
			D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, L"Skinning scratch"))
		{
			draws.clear();

			return;
		}

		// Pose. The position buffers decayed to COMMON after the last frame and are promoted to UAV by the writes.
		D3D12_GPU_VIRTUAL_ADDRESS upload = W.SkinUpload->GetGPUVirtualAddress();
		W.List->SetPipelineState(W.SkinPipeline.Get());
		W.List->SetComputeRootSignature(W.SkinSignature.Get());
		barriers.clear();

		for (const SkinDraw& draw : draws)
		{
			SkinInstance& instance = draw.Mesh->Instances[draw.Instance];
			SkinConstants constants = MakeSkinConstants(input, draw.Item->Base, draw.Mesh->VertexCount, draw.Item->PositionScale);
			W.List->SetComputeRoot32BitConstants(0, SkinConstantCount, &constants, 0);
			W.List->SetComputeRootShaderResourceView(1, draw.Mesh->Buffer->GetGPUVirtualAddress());
			W.List->SetComputeRootShaderResourceView(2, upload + draw.BonesOffset);
			W.List->SetComputeRootUnorderedAccessView(3, instance.Positions->GetGPUVirtualAddress());
			W.List->Dispatch((draw.Mesh->VertexCount + 63) / 64, 1, 1);

			D3D12_RESOURCE_BARRIER barrier = {};
			barrier.Transition.pResource = instance.Positions.Get();
			barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
			barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
			barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
			barriers.push_back(barrier);
		}

		// The same instance can't be drawn twice in a frame (one ordinal each), so every buffer appears once
		W.List->ResourceBarrier((UINT)barriers.size(), barriers.data());

		D3D12_GPU_VIRTUAL_ADDRESS scratch = W.SkinScratch->GetGPUVirtualAddress();

		for (const SkinDraw& draw : draws)
		{
			SkinInstance& instance = draw.Mesh->Instances[draw.Instance];
			D3D12_RAYTRACING_GEOMETRY_DESC geometry;
			D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC desc = {};
			desc.Inputs = SkinBlasInputs(*draw.Mesh, instance.Positions->GetGPUVirtualAddress(), geometry);

			if (instance.Built)
			{
				desc.Inputs.Flags |= D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PERFORM_UPDATE;
				desc.SourceAccelerationStructureData = instance.Address;
			}

			desc.ScratchAccelerationStructureData = scratch + draw.ScratchOffset;
			desc.DestAccelerationStructureData = instance.Address;
			W.List->BuildRaytracingAccelerationStructure(&desc, 0, nullptr);
			instance.Built = true;
		}
	}

	D3D12_CPU_DESCRIPTOR_HANDLE AlphaDescriptor(uint32_t index)
	{
		D3D12_CPU_DESCRIPTOR_HANDLE handle = W.ShadowHeap->GetCPUDescriptorHandleForHeapStart();
		handle.ptr += (SIZE_T)W.Device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV) * (ShadowHeapSlotDescriptors + index);

		return handle;
	}

	// The mesh's triangles and UVs for Shadow.hlsl: first uint = byte offset of the UVs, then 3 uint per triangle in BLAS
	// order, then 2 floats per vertex
	struct AlphaMeshUpload
	{
		uint64_t Key;
		std::vector<uint8_t> Data;
		float UvDensity;
		uint64_t Offset;
	};

	struct AlphaTextureUpload
	{
		uint32_t Id;
		std::shared_ptr<const Geometry> Data;
		rt::TextureHeader Header;
		ComPtr<ID3D12Resource> Resource;
		uint64_t Offset;
		uint64_t Size;
		std::vector<D3D12_PLACED_SUBRESOURCE_FOOTPRINT> Footprints;
	};

	bool PrepareAlphaMesh(const rt::DrawItem& item, const rt::SkinnedItem* skin, float maxExtent, uint32_t expectedTriangles, AlphaMeshUpload& upload)
	{
		PreparedMesh mesh;
		std::vector<SkinVertex> skinVertices;

		if (PrepareMesh(item, skin ? FLT_MAX : maxExtent, mesh, skin, skin ? &skinVertices : nullptr, true) != PrepareResult::Ok ||
			mesh.Indices.size() / 3 != expectedTriangles)
		{
			return false;
		}

		uint32_t uvOffset = (uint32_t)(4 + mesh.Indices.size() * sizeof(uint32_t));
		upload.Data.resize(uvOffset + mesh.Uvs.size() * sizeof(float));
		memcpy(upload.Data.data(), &uvOffset, sizeof(uvOffset));
		memcpy(upload.Data.data() + 4, mesh.Indices.data(), mesh.Indices.size() * sizeof(uint32_t));
		memcpy(upload.Data.data() + uvOffset, mesh.Uvs.data(), mesh.Uvs.size() * sizeof(float));

		// Total areas in UV and local space. A skinned mesh's bind pose is scaled by its draw's position scale.
		double uvArea = 0.0;
		double localArea = 0.0;
		float positionScale = skin ? skin->PositionScale : 1.0f;

		for (size_t i = 0; i + 2 < mesh.Indices.size(); i += 3)
		{
			const float* p0 = &mesh.Vertices[mesh.Indices[i] * 3];
			const float* p1 = &mesh.Vertices[mesh.Indices[i + 1] * 3];
			const float* p2 = &mesh.Vertices[mesh.Indices[i + 2] * 3];
			float e1[3] = { p1[0] - p0[0], p1[1] - p0[1], p1[2] - p0[2] };
			float e2[3] = { p2[0] - p0[0], p2[1] - p0[1], p2[2] - p0[2] };
			float cross[3] = { e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0] };
			localArea += 0.5 * std::sqrt((double)(cross[0] * cross[0] + cross[1] * cross[1] + cross[2] * cross[2]));
			const float* t0 = &mesh.Uvs[mesh.Indices[i] * 2];
			const float* t1 = &mesh.Uvs[mesh.Indices[i + 1] * 2];
			const float* t2 = &mesh.Uvs[mesh.Indices[i + 2] * 2];
			uvArea += 0.5 * std::fabs((double)((t1[0] - t0[0]) * (t2[1] - t0[1]) - (t2[0] - t0[0]) * (t1[1] - t0[1])));
		}

		localArea *= (double)positionScale * positionScale;
		upload.UvDensity = localArea > 0.0 && uvArea > 0.0 ? (float)std::sqrt(uvArea / localArea) : 1.0f;

		return true;
	}

	// Uploads the alpha textures that arrived and the UVs of the meshes drawn alpha tested, within a budget per frame
	void RecordAlphaUploads(const FrameInput& input)
	{
		if (!W.ShadowHeap || !W.AlphaBindingsMapped)
		{
			return;
		}

		std::vector<AlphaTextureUpload> textures;

		{
			std::lock_guard lock(Store.Mutex);
			size_t taken = 0;

			for (; taken < Store.NewTextures.size() && textures.size() < MaxNewAlphaTextures && !W.FreeAlphaTextureSlots.empty(); taken++)
			{
				uint32_t id = Store.NewTextures[taken];
				auto found = Store.Buffers.find(id);

				// Released right away
				if (found == Store.Buffers.end())
				{
					continue;
				}

				AlphaTextureUpload upload = {};
				upload.Id = id;
				upload.Data = found->second;
				textures.push_back(std::move(upload));
				Store.Bytes -= found->second->Data.size();
				Store.Buffers.erase(found);
			}

			Store.NewTextures.erase(Store.NewTextures.begin(), Store.NewTextures.begin() + taken);
		}

		uint64_t uploadSize = 0;

		for (AlphaTextureUpload& upload : textures)
		{
			const std::vector<uint8_t>& data = upload.Data->Data;

			if (data.size() < sizeof(rt::TextureHeader))
			{
				continue;
			}

			memcpy(&upload.Header, data.data(), sizeof(upload.Header));
			const rt::TextureHeader& header = upload.Header;
			uint64_t expected = sizeof(header);
			bool valid = header.Mips >= 1 && header.Mips <= 16 && header.Width && header.Height && rt::TextureRowBytes(header.Format, 4) != 0;

			for (uint32_t mip = 0; valid && mip < header.Mips; mip++)
			{
				expected += (uint64_t)rt::TextureRowBytes(header.Format, std::max(header.Width >> mip, 1u)) * rt::TextureRows(header.Format, std::max(header.Height >> mip, 1u));
			}

			if (!valid || expected != data.size())
			{
				Log("Alpha texture %u: bad data (%ux%u, %u mips, format %u, %zu bytes)", upload.Id, header.Width, header.Height, header.Mips, header.Format, data.size());
				continue;
			}

			D3D12_HEAP_PROPERTIES heap = {};
			heap.Type = D3D12_HEAP_TYPE_DEFAULT;
			D3D12_RESOURCE_DESC desc = {};
			desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
			desc.Width = header.Width;
			desc.Height = header.Height;
			desc.DepthOrArraySize = 1;
			desc.MipLevels = (UINT16)header.Mips;
			desc.Format = (DXGI_FORMAT)header.Format;
			desc.SampleDesc.Count = 1;

			if (FAILED(W.Device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&upload.Resource))))
			{
				Log("Alpha texture %u: creating %ux%u format %u failed", upload.Id, header.Width, header.Height, header.Format);
				continue;
			}

			upload.Resource->SetName(L"Alpha texture");
			upload.Footprints.resize(header.Mips);
			std::vector<UINT> rows(header.Mips);
			std::vector<UINT64> rowBytes(header.Mips);
			W.Device->GetCopyableFootprints(&desc, 0, header.Mips, 0, upload.Footprints.data(), rows.data(), rowBytes.data(), &upload.Size);
			uploadSize = Align(uploadSize, D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT);
			upload.Offset = uploadSize;
			uploadSize += upload.Size;
		}

		// The meshes
		std::vector<AlphaMeshUpload> meshes;
		uint64_t triangles = 0;

		auto addMesh = [&](const rt::DrawItem& item, const rt::SkinnedItem* skin, uint64_t key, uint32_t expectedTriangles)
		{
			if (meshes.size() >= MaxNewAlphaMeshes || triangles >= MaxNewAlphaTriangles || W.FreeAlphaMeshSlots.size() <= meshes.size())
			{
				return;
			}

			AlphaMeshUpload upload = {};
			upload.Key = key;

			if (!PrepareAlphaMesh(item, skin, input.Settings.MaxMeshExtent, expectedTriangles, upload))
			{
				// Marked as failed, not retried. Stays solid.
				W.AlphaMeshes[key] = {};
				return;
			}

			triangles += expectedTriangles;
			// Reserves the key: a mesh is uploaded once
			W.AlphaMeshes[key] = {};
			meshes.push_back(std::move(upload));
		};

		for (const rt::DrawItem& item : input.Items)
		{
			if (item.AlphaTexture)
			{
				uint64_t key = MeshKey(item);
				auto mesh = W.Meshes.find(key);

				if (mesh != W.Meshes.end() && !W.AlphaMeshes.contains(key))
				{
					addMesh(item, nullptr, key, mesh->second.Triangles);
				}
			}
		}

		for (const rt::SkinnedItem& item : input.Skinned)
		{
			if (item.Base.AlphaTexture)
			{
				uint64_t key = SkinKey(item);
				auto mesh = W.SkinMeshes.find(key);

				if (mesh != W.SkinMeshes.end() && !W.AlphaMeshes.contains(key))
				{
					addMesh(item.Base, &item, key, mesh->second.IndexCount / 3);
				}
			}
		}

		for (AlphaMeshUpload& upload : meshes)
		{
			uploadSize = Align(uploadSize, 16);
			upload.Offset = uploadSize;
			uploadSize += upload.Data.size();
		}

		if (!uploadSize || !EnsureBuffer(W.AlphaUpload, uploadSize, D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ, D3D12_RESOURCE_FLAG_NONE, L"Alpha upload"))
		{
			return;
		}

		uint8_t* mapped = nullptr;
		D3D12_RANGE noRead = { 0, 0 };

		if (FAILED(W.AlphaUpload->Map(0, &noRead, reinterpret_cast<void**>(&mapped))))
		{
			return;
		}

		std::vector<D3D12_RESOURCE_BARRIER> barriers;

		for (AlphaTextureUpload& upload : textures)
		{
			if (!upload.Resource)
			{
				continue;
			}

			const rt::TextureHeader& header = upload.Header;
			const uint8_t* source = upload.Data->Data.data() + sizeof(header);

			for (uint32_t mip = 0; mip < header.Mips; mip++)
			{
				D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint = upload.Footprints[mip];
				uint32_t rowBytes = rt::TextureRowBytes(header.Format, std::max(header.Width >> mip, 1u));
				uint32_t rows = rt::TextureRows(header.Format, std::max(header.Height >> mip, 1u));

				for (uint32_t row = 0; row < rows; row++)
				{
					memcpy(mapped + upload.Offset + footprint.Offset + (uint64_t)row * footprint.Footprint.RowPitch, source + (uint64_t)row * rowBytes, rowBytes);
				}

				source += (uint64_t)rowBytes * rows;
				footprint.Offset += upload.Offset;

				D3D12_TEXTURE_COPY_LOCATION from = {};
				from.pResource = W.AlphaUpload.Get();
				from.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
				from.PlacedFootprint = footprint;
				D3D12_TEXTURE_COPY_LOCATION to = {};
				to.pResource = upload.Resource.Get();
				to.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
				to.SubresourceIndex = mip;
				W.List->CopyTextureRegion(&to, 0, 0, 0, &from, nullptr);
			}

			D3D12_RESOURCE_BARRIER barrier = {};
			barrier.Transition.pResource = upload.Resource.Get();
			barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
			barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
			barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
			barriers.push_back(barrier);

			uint32_t slot = W.FreeAlphaTextureSlots.back();
			W.FreeAlphaTextureSlots.pop_back();
			D3D12_SHADER_RESOURCE_VIEW_DESC srv = {};
			srv.Format = (DXGI_FORMAT)header.Format;
			srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
			srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
			srv.Texture2D.MipLevels = header.Mips;
			W.Device->CreateShaderResourceView(upload.Resource.Get(), &srv, AlphaDescriptor(MaxAlphaMeshes + slot));
			uint64_t bytes = upload.Data->Data.size() - sizeof(header);
			W.AlphaTextures[upload.Id] = { upload.Resource, slot, header.Width, header.Height, bytes };
			W.AlphaTextureBytes += bytes;
		}

		for (AlphaMeshUpload& upload : meshes)
		{
			ComPtr<ID3D12Resource> buffer = CreateBuffer(W.Device.Get(), upload.Data.size(), D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_FLAG_NONE,
				L"Alpha mesh");

			if (!buffer)
			{
				continue;
			}

			memcpy(mapped + upload.Offset, upload.Data.data(), upload.Data.size());
			W.List->CopyBufferRegion(buffer.Get(), 0, W.AlphaUpload.Get(), upload.Offset, upload.Data.size());

			uint32_t slot = W.FreeAlphaMeshSlots.back();
			W.FreeAlphaMeshSlots.pop_back();
			D3D12_SHADER_RESOURCE_VIEW_DESC srv = {};
			srv.Format = DXGI_FORMAT_R32_TYPELESS;
			srv.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
			srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
			srv.Buffer.NumElements = (UINT)(upload.Data.size() / 4);
			srv.Buffer.Flags = D3D12_BUFFER_SRV_FLAG_RAW;
			W.Device->CreateShaderResourceView(buffer.Get(), &srv, AlphaDescriptor(slot));
			W.AlphaMeshes[upload.Key] = { buffer, slot, upload.UvDensity };
		}

		W.AlphaUpload->Unmap(0, nullptr);

		// The buffers decay to COMMON at the end of the list and are promoted by the traces' reads
		if (!barriers.empty())
		{
			W.List->ResourceBarrier((UINT)barriers.size(), barriers.data());
		}
	}

	// The table entry of a draw's mesh, texture and threshold, 0 until both are ready: the instance is solid until then
	uint32_t FindAlphaBinding(const rt::DrawItem& item, uint64_t key)
	{
		if (!item.AlphaTexture)
		{
			return 0;
		}

		auto mesh = W.AlphaMeshes.find(key);
		auto texture = W.AlphaTextures.find(item.AlphaTexture);

		if (mesh == W.AlphaMeshes.end() || !mesh->second.Buffer || texture == W.AlphaTextures.end())
		{
			return 0;
		}

		uint32_t threshold;
		uint32_t scale[2];
		memcpy(&threshold, &item.AlphaThreshold, sizeof(threshold));
		memcpy(scale, item.AlphaUvScale, sizeof(scale));
		uint64_t hash = key;

		for (uint32_t value : { item.AlphaTexture, threshold, scale[0], scale[1] })
		{
			hash = (hash ^ value) * 1099511628211ull;
			hash ^= hash >> 29;
		}

		auto found = W.AlphaBindingEntries.find(hash);

		if (found != W.AlphaBindingEntries.end())
		{
			return found->second.Index;
		}

		if (W.FreeAlphaBindings.empty())
		{
			return 0;
		}

		uint32_t index = W.FreeAlphaBindings.back();
		W.FreeAlphaBindings.pop_back();
		AlphaBinding& binding = W.AlphaBindingsMapped[index];
		binding.Mesh = mesh->second.Slot;
		binding.Texture = texture->second.Slot;
		binding.Threshold = item.AlphaThreshold;
		// Texels of the top mip per metre = UV density (UV per metre) * scale * texture size
		float texels = mesh->second.UvDensity * std::sqrt(std::fabs(item.AlphaUvScale[0] * item.AlphaUvScale[1]) * (float)texture->second.Width * (float)texture->second.Height);
		binding.LodBase = std::log2(std::max(texels, 1e-6f));
		binding.UvScale[0] = item.AlphaUvScale[0];
		binding.UvScale[1] = item.AlphaUvScale[1];
		W.AlphaBindingEntries[hash] = { index, key, item.AlphaTexture };

		return index;
	}

	// ---- Simulated draws (cloth, soft bodies): the indices are prepared once per mesh, as a SkinMesh without skinning data.
	// Every frame the draw's vertices are copied into the draw's own position buffer and its BLAS refitted (built the first
	// time). As with skinning the k-th draw of a mesh reuses the mesh's k-th instance.

	struct DynamicDraw
	{
		const rt::DynamicItem* Item;
		uint64_t Key;
		SkinMesh* Mesh;
		uint32_t Instance;
		uint64_t UploadOffset;
		uint64_t ScratchOffset;
	};

	uint64_t DynamicKey(const rt::DynamicItem& item)
	{
		uint32_t fields[] = { item.Base.IndexBuffer, item.Base.StartIndex, item.Base.IndexCount, (uint32_t)item.Base.BaseVertex, item.Base.IndexFormat, item.VertexCount };
		uint64_t hash = 0xC3A5C85C97CB3127ull;

		for (uint32_t field : fields)
		{
			hash = (hash ^ field) * 1099511628211ull;
			hash ^= hash >> 31;
		}

		return hash;
	}

	PrepareResult PrepareDynamicIndices(const rt::DynamicItem& item, std::vector<uint32_t>& indices)
	{
		const rt::DrawItem& base = item.Base;
		uint32_t indexSize = base.IndexFormat == DXGI_FORMAT_R16_UINT ? 2 : base.IndexFormat == DXGI_FORMAT_R32_UINT ? 4 : 0;

		if (!indexSize || base.IndexCount < 3)
		{
			return PrepareResult::BadFormat;
		}

		std::shared_ptr<const Geometry> buffer = FindGeometry(base.IndexBuffer);

		if (!buffer)
		{
			return PrepareResult::NotReady;
		}

		uint64_t start = (uint64_t)base.StartIndex * indexSize;
		uint32_t triangles = base.IndexCount / 3;

		if (start + (uint64_t)triangles * 3 * indexSize > buffer->Data.size())
		{
			return PrepareResult::OutOfRange;
		}

		const uint8_t* source = buffer->Data.data() + start;
		indices.clear();
		indices.reserve((size_t)triangles * 3);

		auto read = [&](uint32_t i) -> int64_t
		{
			return (int64_t)(indexSize == 2 ? (uint32_t)reinterpret_cast<const uint16_t*>(source)[i] : reinterpret_cast<const uint32_t*>(source)[i]) + base.BaseVertex;
		};

		for (uint32_t t = 0; t < triangles; t++)
		{
			int64_t a = read(t * 3);
			int64_t b = read(t * 3 + 1);
			int64_t c = read(t * 3 + 2);

			if (std::min({ a, b, c }) < 0 || std::max({ a, b, c }) >= (int64_t)item.VertexCount)
			{
				return PrepareResult::OutOfRange;
			}

			if (a != b && b != c && a != c)
			{
				indices.push_back((uint32_t)a);
				indices.push_back((uint32_t)b);
				indices.push_back((uint32_t)c);
			}
		}

		return indices.empty() ? PrepareResult::Empty : PrepareResult::Ok;
	}

	void RecordDynamic(const FrameInput& input, uint32_t newMeshes, std::vector<DynamicDraw>& draws)
	{
		draws.clear();

		if (input.Dynamic.empty())
		{
			return;
		}

		struct NewMesh
		{
			uint64_t Key;
			const rt::DynamicItem* Item;
			std::vector<uint32_t> Indices;
			uint64_t UploadOffset;
		};

		std::vector<NewMesh> created;
		std::unordered_set<uint64_t> createdKeys;
		uint64_t uploadSize = 0;

		for (const rt::DynamicItem& item : input.Dynamic)
		{
			uint64_t key = DynamicKey(item);

			if (W.SkinMeshes.contains(key) || W.Banned.contains(key) || createdKeys.contains(key))
			{
				continue;
			}

			if (created.size() >= newMeshes)
			{
				PendingMeshes++;
				continue;
			}

			NewMesh fresh = {};
			PrepareResult result = PrepareDynamicIndices(item, fresh.Indices);

			if (result == PrepareResult::NotReady)
			{
				PendingMeshes++;
				continue;
			}

			if (result != PrepareResult::Ok)
			{
				BanReason reason = result == PrepareResult::OutOfRange ? BanOutOfRange : result == PrepareResult::Empty ? BanEmpty : BanFormat;
				W.Banned[key] = { reason, 0, item.Base.IndexBuffer };
				W.BannedCount[reason]++;
				TrackKey(key, item.Base.IndexBuffer, item.Base.IndexBuffer);
				Log("Simulated mesh left out: ib %u start %u count %u, %u vertices, reason %d", item.Base.IndexBuffer, item.Base.StartIndex, item.Base.IndexCount, item.VertexCount, (int)reason);
				continue;
			}

			fresh.Key = key;
			fresh.Item = &item;
			fresh.UploadOffset = uploadSize;
			uploadSize = Align(uploadSize + fresh.Indices.size() * sizeof(uint32_t), 256);
			createdKeys.insert(key);
			created.push_back(std::move(fresh));
		}

		uint64_t positionsStart = uploadSize;

		for (const rt::DynamicItem& item : input.Dynamic)
		{
			uploadSize = Align(uploadSize + (uint64_t)item.VertexCount * 12, 16);
		}

		if (!EnsureBuffer(W.DynamicUpload, uploadSize, D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ, D3D12_RESOURCE_FLAG_NONE, L"Simulated upload"))
		{
			return;
		}

		uint8_t* mapped = nullptr;
		D3D12_RANGE noRead = { 0, 0 };

		if (FAILED(W.DynamicUpload->Map(0, &noRead, reinterpret_cast<void**>(&mapped))))
		{
			return;
		}

		std::vector<D3D12_RESOURCE_BARRIER> barriers;

		for (NewMesh& fresh : created)
		{
			uint64_t size = fresh.Indices.size() * sizeof(uint32_t);
			SkinMesh mesh = {};
			mesh.Buffer = CreateBuffer(W.Device.Get(), size, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_FLAG_NONE, L"Simulated mesh");

			if (!mesh.Buffer)
			{
				continue;
			}

			memcpy(mapped + fresh.UploadOffset, fresh.Indices.data(), size);
			W.List->CopyBufferRegion(mesh.Buffer.Get(), 0, W.DynamicUpload.Get(), fresh.UploadOffset, size);

			D3D12_RESOURCE_BARRIER barrier = {};
			barrier.Transition.pResource = mesh.Buffer.Get();
			barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
			barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
			barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
			barriers.push_back(barrier);

			mesh.IndexOffset = 0;
			mesh.VertexCount = fresh.Item->VertexCount;
			mesh.IndexCount = (uint32_t)fresh.Indices.size();
			D3D12_RAYTRACING_GEOMETRY_DESC geometry;
			D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS inputs = SkinBlasInputs(mesh, 0, geometry);
			W.Device->GetRaytracingAccelerationStructurePrebuildInfo(&inputs, &mesh.Prebuild);
			W.SkinMeshes[fresh.Key] = std::move(mesh);
			TrackKey(fresh.Key, fresh.Item->Base.IndexBuffer, fresh.Item->Base.IndexBuffer);
		}

		// Every draw of a prepared mesh gets an instance and this frame's vertices
		std::unordered_map<uint64_t, uint32_t> ordinals;
		uint64_t scratchSize = 0;
		uint64_t uploadOffset = positionsStart;

		for (const rt::DynamicItem& item : input.Dynamic)
		{
			uint64_t itemOffset = uploadOffset;
			uint64_t bytes = (uint64_t)item.VertexCount * 12;
			uploadOffset = Align(uploadOffset + bytes, 16);
			uint64_t key = DynamicKey(item);
			auto found = W.SkinMeshes.find(key);

			if (found == W.SkinMeshes.end() || (uint64_t)item.PositionOffset + bytes > input.DynamicData.size())
			{
				continue;
			}

			SkinMesh& mesh = found->second;
			uint32_t ordinal = ordinals[key]++;

			if (ordinal >= MaxSkinInstancesPerMesh || ordinal > mesh.Instances.size())
			{
				continue;
			}

			if (ordinal == mesh.Instances.size())
			{
				SkinInstance instance = {};
				instance.Positions = CreateBuffer(W.Device.Get(), bytes, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_FLAG_NONE, L"Simulated positions");

				if (!instance.Positions || !AllocateBlas(mesh.Prebuild.ResultDataMaxSizeInBytes, instance.Allocation, instance.Address))
				{
					continue;
				}

				mesh.Instances.push_back(std::move(instance));
			}

			mesh.LastUsed = W.Frame;
			memcpy(mapped + itemOffset, input.DynamicData.data() + item.PositionOffset, bytes);
			DynamicDraw draw = {};
			draw.Item = &item;
			draw.Key = key;
			draw.Mesh = &mesh;
			draw.Instance = ordinal;
			draw.UploadOffset = itemOffset;
			draw.ScratchOffset = scratchSize;
			scratchSize = Align(scratchSize + (mesh.Instances[ordinal].Built ? mesh.Prebuild.UpdateScratchDataSizeInBytes : mesh.Prebuild.ScratchDataSizeInBytes), AsAlignment);
			draws.push_back(draw);
		}

		W.DynamicUpload->Unmap(0, nullptr);

		if (!draws.empty() && !EnsureBuffer(W.DynamicScratch, scratchSize, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
			L"Simulated scratch"))
		{
			draws.clear();
		}

		for (const DynamicDraw& draw : draws)
		{
			SkinInstance& instance = draw.Mesh->Instances[draw.Instance];
			W.List->CopyBufferRegion(instance.Positions.Get(), 0, W.DynamicUpload.Get(), draw.UploadOffset, (uint64_t)draw.Mesh->VertexCount * 12);

			D3D12_RESOURCE_BARRIER barrier = {};
			barrier.Transition.pResource = instance.Positions.Get();
			barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
			barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
			barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
			barriers.push_back(barrier);
		}

		if (!barriers.empty())
		{
			W.List->ResourceBarrier((UINT)barriers.size(), barriers.data());
		}

		if (draws.empty())
		{
			return;
		}

		D3D12_GPU_VIRTUAL_ADDRESS scratch = W.DynamicScratch->GetGPUVirtualAddress();

		for (const DynamicDraw& draw : draws)
		{
			SkinInstance& instance = draw.Mesh->Instances[draw.Instance];
			D3D12_RAYTRACING_GEOMETRY_DESC geometry;
			D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC desc = {};
			desc.Inputs = SkinBlasInputs(*draw.Mesh, instance.Positions->GetGPUVirtualAddress(), geometry);

			if (instance.Built)
			{
				desc.Inputs.Flags |= D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PERFORM_UPDATE;
				desc.SourceAccelerationStructureData = instance.Address;
			}

			desc.ScratchAccelerationStructureData = scratch + draw.ScratchOffset;
			desc.DestAccelerationStructureData = instance.Address;
			W.List->BuildRaytracingAccelerationStructure(&desc, 0, nullptr);
			instance.Built = true;
		}
	}

	// ---- Static meshes swaying in the wind: like a simulated draw, every nearby draw gets its own positions and refitted BLAS.
	// The compute shader needs only the mesh's vertices (WindVertex) and the frame's wind. Kept instances (see Persisted) sway
	// as well, the game redraws them only every few frames and they'd twitch otherwise.

	struct WindDraw
	{
		const rt::DrawItem* Item;
		uint64_t Key;
		uint64_t InstanceKey;
		SkinMesh* Mesh;
		uint32_t Instance;
		uint64_t ScratchOffset;
	};

	constexpr uint32_t MaxWindDraws = 4096;
	// By PersistKey, the BLAS of this frame's swaying instances
	std::unordered_map<uint64_t, D3D12_GPU_VIRTUAL_ADDRESS> WindAddresses;

	uint64_t WindKey(const rt::DrawItem& item)
	{
		return MeshKey(item) ^ 0x5851F42D4C957F2Dull;
	}

	void RecordWind(const FrameInput& input, uint32_t newMeshes, uint64_t newTriangles, std::vector<WindDraw>& draws)
	{
		draws.clear();
		WindAddresses.clear();

		if (!W.WindPipeline || input.Settings.WindDistance <= 0.0f)
		{
			return;
		}

		struct Candidate
		{
			const rt::DrawItem* Item;
			uint64_t MeshKey;
			uint64_t InstanceKey;
			float Distance;
		};

		static std::vector<Candidate> candidates;
		static std::unordered_set<uint64_t> candidateKeys;
		candidates.clear();
		candidateKeys.clear();
		const float* eye = input.Camera + 12;

		W.WindFromDraws = W.WindFromKept = 0;

		auto consider = [&](const rt::DrawItem& item, uint64_t key, uint64_t instanceKey, uint32_t& counter)
		{
			if (WindActive(input, item) && W.Meshes.contains(key) && candidateKeys.insert(instanceKey).second)
			{
				counter++;
				float dx = item.World[3] - eye[0];
				float dy = item.World[7] - eye[1];
				float dz = item.World[11] - eye[2];
				candidates.push_back({ &item, key, instanceKey, dx * dx + dy * dy + dz * dz });
			}
		};

		for (const rt::DrawItem& item : input.Items)
		{
			uint64_t key = MeshKey(item);
			consider(item, key, PersistKey(key, HashWorld(item.World)), W.WindFromDraws);
		}

		for (const auto& [instanceKey, persisted] : Persisted)
		{
			consider(persisted.Item, persisted.MeshKey, instanceKey, W.WindFromKept);
		}

		if (candidates.empty())
		{
			return;
		}

		// The nearest ones if there are too many
		if (candidates.size() > MaxWindDraws)
		{
			std::nth_element(candidates.begin(), candidates.begin() + MaxWindDraws, candidates.end(), [](const Candidate& a, const Candidate& b) { return a.Distance < b.Distance; });
			candidates.resize(MaxWindDraws);
		}

		struct NewMesh
		{
			uint64_t Key;
			const rt::DrawItem* Item;
			PreparedMesh Mesh;
			std::vector<WindVertex> Vertices;
			uint64_t UploadOffset;
			uint64_t Size;
			uint64_t IndexOffset;
		};

		std::vector<NewMesh> created;
		std::unordered_set<uint64_t> createdKeys;
		uint64_t uploadSize = 0;

		for (const Candidate& candidate : candidates)
		{
			uint64_t key = WindKey(*candidate.Item);

			if (W.SkinMeshes.contains(key) || W.Banned.contains(key) || createdKeys.contains(key))
			{
				continue;
			}

			if (created.size() >= newMeshes || newTriangles == 0)
			{
				PendingMeshes++;
				continue;
			}

			NewMesh fresh = {};
			PrepareResult result = PrepareMesh(*candidate.Item, FLT_MAX, fresh.Mesh, nullptr, nullptr, false, &fresh.Vertices);

			if (result == PrepareResult::NotReady)
			{
				PendingMeshes++;
				continue;
			}

			if (result != PrepareResult::Ok)
			{
				BanReason reason = result == PrepareResult::OutOfRange ? BanOutOfRange : result == PrepareResult::Empty ? BanEmpty : BanFormat;
				W.Banned[key] = { reason, candidate.Item->VertexBuffer, candidate.Item->IndexBuffer };
				W.BannedCount[reason]++;
				TrackKey(key, candidate.Item->VertexBuffer, candidate.Item->IndexBuffer);
				continue;
			}

			newTriangles -= std::min<uint64_t>(newTriangles, fresh.Mesh.Indices.size() / 3);
			fresh.Key = key;
			fresh.Item = candidate.Item;
			fresh.IndexOffset = Align(fresh.Vertices.size() * sizeof(WindVertex), 256);
			fresh.Size = fresh.IndexOffset + fresh.Mesh.Indices.size() * sizeof(uint32_t);
			fresh.UploadOffset = uploadSize;
			uploadSize = Align(uploadSize + fresh.Size, 256);
			createdKeys.insert(key);
			created.push_back(std::move(fresh));
		}

		std::vector<D3D12_RESOURCE_BARRIER> barriers;

		if (!created.empty())
		{
			uint8_t* mapped = nullptr;
			D3D12_RANGE noRead = { 0, 0 };

			if (!EnsureBuffer(W.WindUpload, uploadSize, D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ, D3D12_RESOURCE_FLAG_NONE, L"Wind upload") ||
				FAILED(W.WindUpload->Map(0, &noRead, reinterpret_cast<void**>(&mapped))))
			{
				return;
			}

			for (NewMesh& fresh : created)
			{
				SkinMesh mesh = {};
				mesh.Buffer = CreateBuffer(W.Device.Get(), fresh.Size, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_FLAG_NONE, L"Wind mesh");

				if (!mesh.Buffer)
				{
					continue;
				}

				memcpy(mapped + fresh.UploadOffset, fresh.Vertices.data(), fresh.Vertices.size() * sizeof(WindVertex));
				memcpy(mapped + fresh.UploadOffset + fresh.IndexOffset, fresh.Mesh.Indices.data(), fresh.Mesh.Indices.size() * sizeof(uint32_t));
				W.List->CopyBufferRegion(mesh.Buffer.Get(), 0, W.WindUpload.Get(), fresh.UploadOffset, fresh.Size);

				D3D12_RESOURCE_BARRIER barrier = {};
				barrier.Transition.pResource = mesh.Buffer.Get();
				barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
				barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
				barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
				barriers.push_back(barrier);

				mesh.IndexOffset = fresh.IndexOffset;
				mesh.VertexCount = (uint32_t)fresh.Vertices.size();
				mesh.IndexCount = (uint32_t)fresh.Mesh.Indices.size();
				D3D12_RAYTRACING_GEOMETRY_DESC geometry;
				D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS inputs = SkinBlasInputs(mesh, 0, geometry);
				W.Device->GetRaytracingAccelerationStructurePrebuildInfo(&inputs, &mesh.Prebuild);
				W.SkinMeshes[fresh.Key] = std::move(mesh);
				TrackKey(fresh.Key, fresh.Item->VertexBuffer, fresh.Item->IndexBuffer);
			}

			W.WindUpload->Unmap(0, nullptr);
		}

		if (!barriers.empty())
		{
			W.List->ResourceBarrier((UINT)barriers.size(), barriers.data());
		}

		// Every placed object keeps its own slot while it's a candidate. The order of the candidates changes every frame
		// (the game redraws different objects each frame), with "the k-th draw uses slot k" the objects kept trading their
		// BLAS, and a trace still using the last frame's TLAS saw another object's.
		uint64_t scratchSize = 0;

		auto addDraw = [&](const Candidate& candidate, uint64_t key, SkinMesh& mesh, uint32_t slot)
		{
			SkinInstance& instance = mesh.Instances[slot];
			instance.Owner = candidate.InstanceKey;
			instance.LastUsed = W.Frame;
			mesh.LastUsed = W.Frame;
			WindDraw draw = {};
			draw.Item = candidate.Item;
			draw.Key = key;
			draw.InstanceKey = candidate.InstanceKey;
			draw.Mesh = &mesh;
			draw.Instance = slot;
			draw.ScratchOffset = scratchSize;
			scratchSize = Align(scratchSize + (instance.Built ? mesh.Prebuild.UpdateScratchDataSizeInBytes : mesh.Prebuild.ScratchDataSizeInBytes), AsAlignment);
			draws.push_back(draw);
		};

		std::vector<const Candidate*> withoutSlot;

		for (const Candidate& candidate : candidates)
		{
			uint64_t key = WindKey(*candidate.Item);
			auto found = W.SkinMeshes.find(key);

			if (found == W.SkinMeshes.end())
			{
				continue;
			}

			auto slot = found->second.Slots.find(candidate.InstanceKey);

			if (slot != found->second.Slots.end())
			{
				addDraw(candidate, key, found->second, slot->second);
			}
			else
			{
				withoutSlot.push_back(&candidate);
			}
		}

		for (const Candidate* candidate : withoutSlot)
		{
			uint64_t key = WindKey(*candidate->Item);
			SkinMesh& mesh = W.SkinMeshes.find(key)->second;
			uint32_t slot = UINT32_MAX;

			// A slot its object didn't use this frame
			for (uint32_t i = 0; i < (uint32_t)mesh.Instances.size(); i++)
			{
				if (mesh.Instances[i].LastUsed != W.Frame)
				{
					slot = i;
					mesh.Slots.erase(mesh.Instances[i].Owner);
					break;
				}
			}

			if (slot == UINT32_MAX)
			{
				if (mesh.Instances.size() >= MaxSkinInstancesPerMesh)
				{
					continue;
				}

				SkinInstance instance = {};
				instance.Positions = CreateBuffer(W.Device.Get(), (uint64_t)mesh.VertexCount * 12, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_COMMON,
					D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, L"Wind positions");

				if (!instance.Positions || !AllocateBlas(mesh.Prebuild.ResultDataMaxSizeInBytes, instance.Allocation, instance.Address))
				{
					continue;
				}

				slot = (uint32_t)mesh.Instances.size();
				mesh.Instances.push_back(std::move(instance));
			}

			mesh.Slots[candidate->InstanceKey] = slot;
			addDraw(*candidate, key, mesh, slot);
		}

		if (draws.empty() || !EnsureBuffer(W.WindScratch, scratchSize, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
			L"Wind scratch"))
		{
			draws.clear();

			return;
		}

		// The position buffers decayed to COMMON after the last frame and are promoted to UAV by the writes
		W.List->SetPipelineState(W.WindPipeline.Get());
		W.List->SetComputeRootSignature(W.SkinSignature.Get());
		barriers.clear();

		for (const WindDraw& draw : draws)
		{
			SkinInstance& instance = draw.Mesh->Instances[draw.Instance];
			SkinConstants constants = MakeSkinConstants(input, *draw.Item, draw.Mesh->VertexCount, 1.0f);
			D3D12_GPU_VIRTUAL_ADDRESS vertices = draw.Mesh->Buffer->GetGPUVirtualAddress();
			W.List->SetComputeRoot32BitConstants(0, SkinConstantCount, &constants, 0);
			W.List->SetComputeRootShaderResourceView(1, vertices);
			W.List->SetComputeRootShaderResourceView(2, vertices);
			W.List->SetComputeRootUnorderedAccessView(3, instance.Positions->GetGPUVirtualAddress());
			W.List->Dispatch((draw.Mesh->VertexCount + 63) / 64, 1, 1);

			D3D12_RESOURCE_BARRIER barrier = {};
			barrier.Transition.pResource = instance.Positions.Get();
			barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
			barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
			barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
			barriers.push_back(barrier);
		}

		W.List->ResourceBarrier((UINT)barriers.size(), barriers.data());
		D3D12_GPU_VIRTUAL_ADDRESS scratch = W.WindScratch->GetGPUVirtualAddress();

		for (const WindDraw& draw : draws)
		{
			SkinInstance& instance = draw.Mesh->Instances[draw.Instance];
			D3D12_RAYTRACING_GEOMETRY_DESC geometry;
			D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC desc = {};
			desc.Inputs = SkinBlasInputs(*draw.Mesh, instance.Positions->GetGPUVirtualAddress(), geometry);

			if (instance.Built)
			{
				desc.Inputs.Flags |= D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PERFORM_UPDATE;
				desc.SourceAccelerationStructureData = instance.Address;
			}

			desc.ScratchAccelerationStructureData = scratch + draw.ScratchOffset;
			desc.DestAccelerationStructureData = instance.Address;
			W.List->BuildRaytracingAccelerationStructure(&desc, 0, nullptr);
			instance.Built = true;
			WindAddresses[draw.InstanceKey] = instance.Address;
		}
	}

	// Until the trace thread's submitted trace finished (call with W.SceneMutex held, so no new one starts)
	void WaitShadowIdle()
	{
		uint64_t submitted = W.ShadowSubmittedValue;

		if (W.ShadowDone->GetCompletedValue() >= submitted)
		{
			return;
		}

		W.ShadowDone->SetEventOnCompletion(submitted, W.ShadowIdleEvent);

		while (WaitForSingleObject(W.ShadowIdleEvent, 1000) == WAIT_TIMEOUT && SUCCEEDED(W.Device->GetDeviceRemovedReason()))
		{
		}
	}

	void ProcessFrame(const FrameInput& input, const wchar_t* dumpPath, rt::WorkerStats& stats, rt::ShadowState& shadows)
	{
		W.Frame++;

		{
			// No trace in flight or starting may lose its geometry
			std::lock_guard scene(W.SceneMutex);
			WaitShadowIdle();
			ApplyReleases();

			if (W.Frame % 60 == 0)
			{
				EvictUnused(input.Settings.EvictAfterFrames);
			}

			FreeRetiredAlpha();
		}

		// Prepare the new meshes within the frame's budget
		std::vector<PendingBuild> builds;
		std::unordered_set<uint64_t> queued;
		uint64_t triangles = 0;
		PendingMeshes = 0;

		for (const rt::DrawItem& item : input.Items)
		{
			uint64_t key = MeshKey(item);

			if (W.Meshes.contains(key) || W.Banned.contains(key) || queued.contains(key))
			{
				continue;
			}

			if (builds.size() >= input.Settings.MaxNewBlasPerFrame || triangles >= input.Settings.MaxNewTrianglesPerFrame)
			{
				PendingMeshes++;
				continue;
			}

			PendingBuild build = {};
			PrepareResult result = PrepareMesh(item, input.Settings.MaxMeshExtent, build.Mesh);

			if (result == PrepareResult::NotReady)
			{
				PendingMeshes++;
				continue;
			}

			if (result != PrepareResult::Ok)
			{
				BanReason reason = result == PrepareResult::OutOfRange ? BanOutOfRange : result == PrepareResult::Extent ? BanExtent :
					result == PrepareResult::Empty ? BanEmpty : result == PrepareResult::Flat ? BanFlat : BanFormat;

				// The first few out of range meshes are logged, they point at capture bugs
				if (reason == BanOutOfRange && W.BannedCount[BanOutOfRange] < 10)
				{
					Log("Out of range: vb %u (+%u, stride %u) ib %u start %u count %u base %d format %u/%u", item.VertexBuffer, item.VertexOffset,
						item.VertexStride, item.IndexBuffer, item.StartIndex, item.IndexCount, item.BaseVertex, item.IndexFormat, item.PositionFormat);
				}

				W.Banned[key] = { reason, item.VertexBuffer, item.IndexBuffer };
				W.BannedCount[reason]++;
				TrackKey(key, item.VertexBuffer, item.IndexBuffer);
				continue;
			}

			build.Key = key;
			build.Item = &item;
			triangles += build.Mesh.Indices.size() / 3;
			queued.insert(key);
			builds.push_back(std::move(build));
		}

		W.Allocator->Reset();
		W.List->Reset(W.Allocator.Get(), nullptr);

		// Upload the prepared meshes and record their builds. The builds read straight from the upload heap.
		if (!builds.empty())
		{
			uint64_t uploadSize = 0;
			uint64_t scratchSize = 0;

			for (PendingBuild& build : builds)
			{
				build.VertexOffset = uploadSize;
				uploadSize = Align(uploadSize + build.Mesh.Vertices.size() * sizeof(float), 256);
				build.IndexOffset = uploadSize;
				uploadSize = Align(uploadSize + build.Mesh.Indices.size() * sizeof(uint32_t), 256);

				D3D12_RAYTRACING_GEOMETRY_DESC& geometry = build.Geometry;
				geometry.Type = D3D12_RAYTRACING_GEOMETRY_TYPE_TRIANGLES;
				geometry.Flags = D3D12_RAYTRACING_GEOMETRY_FLAG_OPAQUE;
				geometry.Triangles.VertexFormat = DXGI_FORMAT_R32G32B32_FLOAT;
				geometry.Triangles.VertexCount = (UINT)(build.Mesh.Vertices.size() / 3);
				geometry.Triangles.VertexBuffer.StrideInBytes = 12;
				geometry.Triangles.IndexFormat = DXGI_FORMAT_R32_UINT;
				geometry.Triangles.IndexCount = (UINT)build.Mesh.Indices.size();

				D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS& inputs = build.Inputs;
				inputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL;
				inputs.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE;
				inputs.NumDescs = 1;
				inputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
				inputs.pGeometryDescs = &geometry;

				W.Device->GetRaytracingAccelerationStructurePrebuildInfo(&inputs, &build.Prebuild);
				build.ScratchOffset = scratchSize;
				scratchSize = Align(scratchSize + build.Prebuild.ScratchDataSizeInBytes, AsAlignment);
			}

			if (EnsureBuffer(W.Upload, uploadSize, D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ, D3D12_RESOURCE_FLAG_NONE, L"Mesh upload") &&
				EnsureBuffer(W.Scratch, scratchSize, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
					L"BLAS scratch"))
			{
				uint8_t* mapped = nullptr;
				D3D12_RANGE noRead = { 0, 0 };
				W.Upload->Map(0, &noRead, reinterpret_cast<void**>(&mapped));
				D3D12_GPU_VIRTUAL_ADDRESS uploadAddress = W.Upload->GetGPUVirtualAddress();
				D3D12_GPU_VIRTUAL_ADDRESS scratchAddress = W.Scratch->GetGPUVirtualAddress();

				for (PendingBuild& build : builds)
				{
					memcpy(mapped + build.VertexOffset, build.Mesh.Vertices.data(), build.Mesh.Vertices.size() * sizeof(float));
					memcpy(mapped + build.IndexOffset, build.Mesh.Indices.data(), build.Mesh.Indices.size() * sizeof(uint32_t));
					build.Geometry.Triangles.VertexBuffer.StartAddress = uploadAddress + build.VertexOffset;
					build.Geometry.Triangles.IndexBuffer = uploadAddress + build.IndexOffset;

					Mesh mesh = {};

					if (!AllocateBlas(build.Prebuild.ResultDataMaxSizeInBytes, mesh.Allocation, mesh.Address))
					{
						break;
					}

					D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC desc = {};
					desc.Inputs = build.Inputs;
					desc.ScratchAccelerationStructureData = scratchAddress + build.ScratchOffset;
					desc.DestAccelerationStructureData = mesh.Address;
					W.List->BuildRaytracingAccelerationStructure(&desc, 0, nullptr);

					mesh.LastUsed = W.Frame;
					mesh.VertexBuffer = build.Item->VertexBuffer;
					mesh.IndexBuffer = build.Item->IndexBuffer;
					mesh.Vertices = (uint32_t)(build.Mesh.Vertices.size() / 3);
					mesh.Triangles = (uint32_t)(build.Mesh.Indices.size() / 3);

					for (int axis = 0; axis < 3; axis++)
					{
						mesh.Min[axis] = FLT_MAX;
						mesh.Max[axis] = -FLT_MAX;
					}

					for (size_t v = 0; v < build.Mesh.Vertices.size(); v++)
					{
						int axis = (int)(v % 3);
						mesh.Min[axis] = std::min(mesh.Min[axis], build.Mesh.Vertices[v]);
						mesh.Max[axis] = std::max(mesh.Max[axis], build.Mesh.Vertices[v]);
					}
					W.Meshes[build.Key] = mesh;
					TrackKey(build.Key, mesh.VertexBuffer, mesh.IndexBuffer);
				}

				W.Upload->Unmap(0, nullptr);
				UavBarrier();
			}
		}

		// Skinned draws, with what's left of the new mesh budget
		static std::vector<SkinDraw> skinDraws;
		LARGE_INTEGER skinStart;
		LARGE_INTEGER skinEnd;
		QueryPerformanceCounter(&skinStart);
		uint32_t meshBudget = input.Settings.MaxNewBlasPerFrame > builds.size() ? input.Settings.MaxNewBlasPerFrame - (uint32_t)builds.size() : 0;
		uint64_t triangleBudget = input.Settings.MaxNewTrianglesPerFrame > triangles ? input.Settings.MaxNewTrianglesPerFrame - triangles : 0;
		RecordSkinning(input, meshBudget, triangleBudget, skinDraws);
		W.SkinnedInstances = (uint32_t)skinDraws.size();

		if (!skinDraws.empty())
		{
			UavBarrier();
		}

		static std::vector<DynamicDraw> dynamicDraws;
		RecordDynamic(input, input.Settings.MaxNewBlasPerFrame, dynamicDraws);
		W.DynamicInstances = 0;

		if (!dynamicDraws.empty())
		{
			UavBarrier();
		}

		static std::vector<WindDraw> windDraws;
		RecordWind(input, meshBudget, triangleBudget, windDraws);
		W.WindInstances = 0;

		if (input.Dump || CompareNext)
		{
			Log("Scene of shadow frame %llu: wind time %.4f, %zu static draws (%u drawn, %u kept)", (unsigned long long)input.ShadowFrame, input.WindTime, windDraws.size(),
				W.WindFromDraws, W.WindFromKept);
		}

		if (!windDraws.empty())
		{
			UavBarrier();
		}

		QueryPerformanceCounter(&skinEnd);
		RecordAlphaUploads(input);

		// TLAS of every draw with a built mesh
		static std::vector<D3D12_RAYTRACING_INSTANCE_DESC> instances;
		instances.clear();
		W.InstanceItems.clear();
		W.InstanceOrigins.clear();
		W.CameraAttached = 0;
		W.AlphaInstances = 0;
		const float* eye = input.Camera + 12;
		static std::unordered_map<const rt::DrawItem*, uint64_t> lodDuplicates;
		lodDuplicates.clear();
		bool recordInstances = input.Dump || CompareNext;
		bool keepOtherLods = (input.Settings.DebugFlags & rt::WorkerDebugKeepOtherLods) != 0;
		FrameInstances.clear();
		stats.LodDuplicates = keepOtherLods ? 0 : FindOtherPassLods(input.Items, lodDuplicates);

		// BLAS geometry is opaque, an alpha tested instance overrides that: its hits come to the shader's query loop
		auto applyAlpha = [&](D3D12_RAYTRACING_INSTANCE_DESC& instance, const rt::DrawItem& item, uint64_t key)
		{
			uint32_t binding = input.Settings.DebugFlags & rt::WorkerDebugSolidAlpha ? 0 : FindAlphaBinding(item, key);

			if (binding)
			{
				instance.InstanceID = binding;
				instance.Flags |= D3D12_RAYTRACING_INSTANCE_FLAG_FORCE_NON_OPAQUE;
				W.AlphaInstances++;
			}
		};

		auto addInstance = [&](const rt::DrawItem& item, uint64_t key, Mesh& mesh, uint8_t origin)
		{
			mesh.LastUsed = W.Frame;
			W.InstanceItems.push_back({ item, key });
			W.InstanceOrigins.push_back(origin);

			D3D12_RAYTRACING_INSTANCE_DESC instance = {};
			memcpy(instance.Transform, item.World, sizeof(instance.Transform));
			instance.InstanceMask = 0xFF;
			instance.Flags = D3D12_RAYTRACING_INSTANCE_FLAG_TRIANGLE_CULL_DISABLE;
			instance.AccelerationStructure = mesh.Address;
			auto wind = WindAddresses.find(PersistKey(key, HashWorld(item.World)));

			if (wind != WindAddresses.end())
			{
				instance.AccelerationStructure = wind->second;
				W.WindInstances++;
			}

			applyAlpha(instance, item, key);
			instances.push_back(instance);

			if (recordInstances)
			{
				FrameInstances.push_back({ HashInstance(instance), item, mesh.Triangles });
			}
		};

		// The meshes drawn with each transform this frame
		static std::unordered_map<uint64_t, std::vector<const Mesh*>> drawnWorlds;
		// Where each mesh was drawn this frame
		static std::unordered_map<uint64_t, std::vector<DrawnPosition>> drawnPositions;
		drawnWorlds.clear();
		drawnPositions.clear();
		W.PersistedInstances = 0;

		for (const rt::DrawItem& item : input.Items)
		{
			if (instances.size() >= MaxInstances)
			{
				break;
			}

			if (lodDuplicates.contains(&item))
			{
				continue;
			}

			uint64_t key = MeshKey(item);
			auto it = W.Meshes.find(key);

			if (it == W.Meshes.end())
			{
				continue;
			}

			bool finite = true;

			for (float value : item.World)
			{
				finite &= std::isfinite(value) && std::fabs(value) < 1e7f;
			}

			if (!finite)
			{
				continue;
			}

			// Meshes placed at the eye follow the camera (sky dome and the like, pushed to the far plane by their
			// shader), as geometry they'd enclose the camera
			if (input.CameraValid)
			{
				float dx = item.World[3] - eye[0];
				float dy = item.World[7] - eye[1];
				float dz = item.World[11] - eye[2];

				if (dx * dx + dy * dy + dz * dz < 0.05f * 0.05f)
				{
					W.CameraAttached++;
					continue;
				}
			}

			uint64_t world = HashWorld(item.World);
			addInstance(item, key, it->second, 0);
			drawnWorlds[world].push_back(&it->second);
			drawnPositions[key].push_back({ item.World[3], item.World[7], item.World[11] });

			PersistedInstance& persisted = Persisted[PersistKey(key, world)];
			persisted.Sightings += persisted.Frame != W.Frame ? 1 : 0;
			persisted.Frame = W.Frame;
			persisted.MeshKey = key;

			// A pass without wind (a cascade drawing it with a plain shader) doesn't stop it swaying
			if (!item.WindFactor && !item.WindNoise && (persisted.Item.WindFactor || persisted.Item.WindNoise))
			{
				rt::DrawItem kept = item;
				kept.WindFactor = persisted.Item.WindFactor;
				kept.WindNoise = persisted.Item.WindNoise;
				memcpy(kept.WindGlobal, persisted.Item.WindGlobal, sizeof(kept.WindGlobal));
				persisted.Item = kept;
			}
			else
			{
				persisted.Item = item;
			}
		}

		// Instances the game didn't draw this frame are kept for a while: objects only in a distant shadow cascade (the
		// masts behind the camera, tree canopies) are drawn only when the game updates that cascade, every few frames.
		// A mesh can have many instances and each cascade draws only its own, so this goes per instance. Dropped when
		// its mesh is drawn close by (no ghosts of moving objects, see MovedDistance) or when another LOD of it is drawn
		// with the same transform.
		for (auto entry = Persisted.begin(); entry != Persisted.end();)
		{
			const PersistedInstance& persisted = entry->second;
			auto mesh = W.Meshes.find(persisted.MeshKey);
			bool stationary = persisted.Sightings >= StationarySightings;
			uint64_t age = W.Frame - persisted.Frame;
			bool expired = age > (stationary ? StationaryPersistFrames : PersistFrames);

			// Beyond PersistFrames only while it's close
			if (!expired && age > PersistFrames && input.CameraValid)
			{
				float dx = persisted.Item.World[3] - eye[0];
				float dy = persisted.Item.World[7] - eye[1];
				float dz = persisted.Item.World[11] - eye[2];
				expired = dx * dx + dy * dy + dz * dz > StationaryPersistDistance * StationaryPersistDistance;
			}

			if (expired || mesh == W.Meshes.end())
			{
				entry = Persisted.erase(entry);
				continue;
			}

			if (persisted.Frame != W.Frame)
			{
				const rt::DrawItem& item = persisted.Item;
				auto drawn = drawnWorlds.find(HashWorld(item.World));
				bool replaced = !keepOtherLods && drawn != drawnWorlds.end() &&
					std::any_of(drawn->second.begin(), drawn->second.end(), [&](const Mesh* other) { return IsOtherLod(item, mesh->second, *other); });
				bool moved = false;
				auto positions = drawnPositions.find(persisted.MeshKey);

				if (positions != drawnPositions.end())
				{
					float limit = persisted.Sightings < 2 ? MovedDistance : StationaryMovedDistance;
					moved = std::any_of(positions->second.begin(), positions->second.end(), [&](const DrawnPosition& position)
					{
						float dx = position.X - item.World[3];
						float dy = position.Y - item.World[7];
						float dz = position.Z - item.World[11];

						return dx * dx + dy * dy + dz * dz < limit * limit;
					});
				}

				// With a long life a replaced LOD can't just wait: it would come back beside the new one once neither is drawn
				if (moved || replaced)
				{
					entry = Persisted.erase(entry);
					continue;
				}

				if (instances.size() < MaxInstances)
				{
					addInstance(item, persisted.MeshKey, mesh->second, 1);
					W.PersistedInstances++;
				}
			}

			++entry;
		}

		for (const SkinDraw& draw : skinDraws)
		{
			if (instances.size() >= MaxInstances)
			{
				break;
			}

			bool finite = true;

			for (float value : draw.Item->Base.World)
			{
				finite &= std::isfinite(value) && std::fabs(value) < 1e7f;
			}

			if (!finite)
			{
				continue;
			}

			W.InstanceItems.push_back({ draw.Item->Base, draw.Key });
			W.InstanceOrigins.push_back(2);

			D3D12_RAYTRACING_INSTANCE_DESC instance = {};
			memcpy(instance.Transform, draw.Item->Base.World, sizeof(instance.Transform));
			instance.InstanceMask = 0xFF;
			instance.Flags = D3D12_RAYTRACING_INSTANCE_FLAG_TRIANGLE_CULL_DISABLE;
			instance.AccelerationStructure = draw.Mesh->Instances[draw.Instance].Address;
			applyAlpha(instance, draw.Item->Base, draw.Key);
			instances.push_back(instance);

			if (recordInstances)
			{
				FrameInstances.push_back({ HashInstance(instance), draw.Item->Base, draw.Mesh->IndexCount / 3 });
			}
		}

		for (const DynamicDraw& draw : dynamicDraws)
		{
			const rt::DrawItem& item = draw.Item->Base;
			bool finite = instances.size() < MaxInstances;

			for (float value : item.World)
			{
				finite &= std::isfinite(value) && std::fabs(value) < 1e7f;
			}

			if (!finite)
			{
				continue;
			}

			W.InstanceItems.push_back({ item, draw.Key });
			W.InstanceOrigins.push_back(3);

			D3D12_RAYTRACING_INSTANCE_DESC instance = {};
			memcpy(instance.Transform, item.World, sizeof(instance.Transform));
			instance.InstanceMask = 0xFF;
			instance.Flags = D3D12_RAYTRACING_INSTANCE_FLAG_TRIANGLE_CULL_DISABLE;
			instance.AccelerationStructure = draw.Mesh->Instances[draw.Instance].Address;
			instances.push_back(instance);
			W.DynamicInstances++;

			if (recordInstances)
			{
				FrameInstances.push_back({ HashInstance(instance), item, draw.Mesh->IndexCount / 3 });
			}
		}

		LARGE_INTEGER skinFrequency;
		QueryPerformanceFrequency(&skinFrequency);
		stats.SkinningMs = (float)((skinEnd.QuadPart - skinStart.QuadPart) * 1000.0 / skinFrequency.QuadPart);

		W.InstanceCount = (uint32_t)instances.size();
		bool tlasValid = false;

		if (W.InstanceCount)
		{
			D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS inputs = {};
			inputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL;
			inputs.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_BUILD;
			inputs.NumDescs = W.InstanceCount;
			inputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;

			D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO prebuild = {};
			W.Device->GetRaytracingAccelerationStructurePrebuildInfo(&inputs, &prebuild);
			std::swap(W.Tlas, W.TlasSpare);

			if (EnsureBuffer(W.InstanceBuffer, instances.size() * sizeof(D3D12_RAYTRACING_INSTANCE_DESC), D3D12_HEAP_TYPE_UPLOAD,
					D3D12_RESOURCE_STATE_GENERIC_READ, D3D12_RESOURCE_FLAG_NONE, L"TLAS instances") &&
				EnsureBuffer(W.TlasScratch, prebuild.ScratchDataSizeInBytes, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
					D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, L"TLAS scratch") &&
				EnsureBuffer(W.Tlas, prebuild.ResultDataMaxSizeInBytes, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE,
					D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, L"TLAS"))
			{
				void* mapped = nullptr;
				D3D12_RANGE noRead = { 0, 0 };
				W.InstanceBuffer->Map(0, &noRead, &mapped);
				memcpy(mapped, instances.data(), instances.size() * sizeof(D3D12_RAYTRACING_INSTANCE_DESC));
				W.InstanceBuffer->Unmap(0, nullptr);

				inputs.InstanceDescs = W.InstanceBuffer->GetGPUVirtualAddress();

				D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC desc = {};
				desc.Inputs = inputs;
				desc.ScratchAccelerationStructureData = W.TlasScratch->GetGPUVirtualAddress();
				desc.DestAccelerationStructureData = W.Tlas->GetGPUVirtualAddress();
				W.List->BuildRaytracingAccelerationStructure(&desc, 0, nullptr);
				UavBarrier();
				tlasValid = true;
			}
		}

		// The trace thread does Save view's shadow diagnostics with its next trace
		if (input.Dump)
		{
			W.DumpShadow = true;
		}

		// Validation view
		bool dumping = false;
		// Passes without camera fields leave many frames with no camera, a request waits for the next frame that has one
		constexpr uint32_t ViewMaxWait = 600;
		static bool viewPending = false;
		static uint32_t viewWait = 0;

		if (input.Dump)
		{
			viewPending = true;
			viewWait = 0;
		}

		if (viewPending)
		{
			const float* right = input.Camera;
			const float* up = input.Camera + 4;
			float rightLength = std::sqrt(right[0] * right[0] + right[1] * right[1] + right[2] * right[2]);
			float upLength = std::sqrt(up[0] * up[0] + up[1] * up[1] + up[2] * up[2]);
			uint32_t height = rightLength > 0.0f && upLength > 0.0f ? (uint32_t)std::clamp(ViewWidth * upLength / rightLength, 64.0f, 2048.0f) : 720;

			if (!tlasValid || !input.CameraValid)
			{
				if (++viewWait > ViewMaxWait)
				{
					Log("View not saved: %s for %u frames", !tlasValid ? "no instances" : "no camera", ViewMaxWait);
					viewPending = false;
				}
			}
			else if (viewPending = false; W.TracePipeline && EnsureViewTexture(height))
			{
				ID3D12DescriptorHeap* heaps[] = { W.TraceHeap.Get() };
				W.List->SetDescriptorHeaps(1, heaps);
				W.List->SetPipelineState(W.TracePipeline.Get());
				W.List->SetComputeRootSignature(W.TraceSignature.Get());
				W.List->SetComputeRootShaderResourceView(1, W.Tlas->GetGPUVirtualAddress());
				W.List->SetComputeRootDescriptorTable(2, W.TraceHeap->GetGPUDescriptorHandleForHeapStart());
				W.List->SetComputeRootUnorderedAccessView(3, W.Probes->GetGPUVirtualAddress());

				for (uint32_t mode = 0; mode < ViewModes; mode++)
				{
					uint32_t constants[TraceConstantCount] = {};
					memcpy(constants, input.Camera, 16 * sizeof(float));
					constants[16] = ViewWidth;
					constants[17] = height;
					constants[18] = mode;
					constants[19] = (input.Settings.FlipX ? 1u : 0u) | (input.Settings.FlipY ? 2u : 0u);
					constants[20] = height * mode;
					W.List->SetComputeRoot32BitConstants(0, TraceConstantCount, constants, 0);
					W.List->Dispatch((ViewWidth + 7) / 8, (height + 7) / 8, 1);
				}

				UavBarrier();
				Transition(W.Probes.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE);
				W.List->CopyBufferRegion(W.ProbeReadback.Get(), 0, W.Probes.Get(), 0, ProbeCount * 16);
				Transition(W.Probes.Get(), D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
				Transition(W.ViewTexture.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE);

				D3D12_TEXTURE_COPY_LOCATION source = {};
				source.pResource = W.ViewTexture.Get();
				source.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;

				D3D12_TEXTURE_COPY_LOCATION destination = {};
				destination.pResource = W.ViewReadback.Get();
				destination.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
				destination.PlacedFootprint.Footprint = { DXGI_FORMAT_R8G8B8A8_UNORM, ViewWidth, height * ViewModes, 1, W.ViewRowPitch };
				W.List->CopyTextureRegion(&destination, 0, 0, 0, &source, nullptr);

				Transition(W.ViewTexture.Get(), D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
				dumping = true;
			}
		}

		W.List->Close();
		ID3D12CommandList* lists[] = { W.List.Get() };

		LARGE_INTEGER start;
		LARGE_INTEGER end;
		LARGE_INTEGER frequency;
		QueryPerformanceCounter(&start);

		{
			std::lock_guard lock(W.QueueMutex);
			W.Queue->ExecuteCommandLists(1, lists);
		}

		// The trace thread traces against this TLAS from now on: its traces are submitted after the build to the same
		// queue, they run after it
		if (tlasValid)
		{
			std::lock_guard lock(W.TlasMutex);
			W.PublishedTlas = W.Tlas;
			W.PublishedTlasFrame = input.ShadowFrame;
			W.PublishedBuild = W.Frame;

			if (recordInstances)
			{
				PublishedInstances = FrameInstances;
			}
		}

		SetEvent(W.TlasEvent);

		if (!WaitForGpu())
		{
			return;
		}

		QueryPerformanceCounter(&end);
		QueryPerformanceFrequency(&frequency);
		stats.GpuMs = (float)((end.QuadPart - start.QuadPart) * 1000.0 / frequency.QuadPart);

		FlushInfoQueue();

		if (dumping)
		{
			void* mapped = nullptr;
			D3D12_RANGE range = { 0, (SIZE_T)W.ViewRowPitch * W.ViewHeight * ViewModes };

			if (SUCCEEDED(W.ViewReadback->Map(0, &range, &mapped)))
			{
				// RayTracingView.bmp, RayTracingView_Instances.bmp, RayTracingView_Triangles.bmp
				const wchar_t* suffixes[ViewModes] = { L"", L"_Instances", L"_Triangles" };
				std::wstring base = dumpPath;
				size_t dot = base.find_last_of(L'.');
				std::wstring stem = dot == std::wstring::npos ? base : base.substr(0, dot);

				for (uint32_t mode = 0; mode < ViewModes; mode++)
				{
					std::wstring path = stem + suffixes[mode] + L".bmp";
					WriteBmp(path.c_str(), static_cast<const uint8_t*>(mapped) + (size_t)W.ViewRowPitch * W.ViewHeight * mode, ViewWidth, W.ViewHeight,
						W.ViewRowPitch);
				}

				D3D12_RANGE noWrite = { 0, 0 };
				W.ViewReadback->Unmap(0, &noWrite);
				stats.DumpDone++;

				// Every instance of the saved frame, to look one up by its colour in the instances view (Trace.hlsl
				// HashColor of the index)
				if (FILE* file = _wfopen((stem + L"_InstanceList.txt").c_str(), L"w"))
				{
					static const char* origins[] = { "drawn", "kept", "skinned", "simulated" };

					for (size_t i = 0; i < W.InstanceItems.size(); i++)
					{
						const rt::DrawItem& item = W.InstanceItems[i].first;
						const float* m = item.World;
						auto mesh = W.Meshes.find(W.InstanceItems[i].second);
						fprintf(file, "%zu: %s%s%s%s%s%s, vb %u ib %u start %u count %u", i, origins[W.InstanceOrigins[i]],
							item.Flags & rt::DrawItemMainView ? " main view" : " other pass", item.Flags & rt::DrawItemOrthographic ? " (orthographic)" : "",
							item.Flags & rt::DrawItemAlphaTest ? ", alpha test" : "", item.Flags & rt::DrawItemColorWrite ? ", color write" : "",
							item.Flags & rt::DrawItemDepthWrite ? ", depth write" : "", item.VertexBuffer, item.IndexBuffer, item.StartIndex, item.IndexCount);

						if (item.AlphaTexture)
						{
							fprintf(file, ", alpha texture %u (threshold %.3f, UV scale %.3f %.3f)%s", item.AlphaTexture, item.AlphaThreshold, item.AlphaUvScale[0], item.AlphaUvScale[1],
									W.AlphaTextures.contains(item.AlphaTexture) ? "" : " not here yet");

							auto texture = W.AlphaTextures.find(item.AlphaTexture);
							auto alphaMesh = W.AlphaMeshes.find(W.InstanceItems[i].second);

							if (texture != W.AlphaTextures.end())
							{
								fprintf(file, ", sent %ux%u", texture->second.Width, texture->second.Height);

								// Texels of the sent top mip per metre, as FindAlphaBinding computes them
								if (alphaMesh != W.AlphaMeshes.end())
								{
									fprintf(file, ", %.0f texels/m", alphaMesh->second.UvDensity * std::sqrt(std::fabs(item.AlphaUvScale[0] * item.AlphaUvScale[1]) *
										(float)texture->second.Width * (float)texture->second.Height));
								}
							}
						}

						if (mesh != W.Meshes.end())
						{
							const Mesh& found = mesh->second;
							fprintf(file, ", %u triangles, local %.2f %.2f %.2f .. %.2f %.2f %.2f", found.Triangles, found.Min[0], found.Min[1], found.Min[2],
								found.Max[0], found.Max[1], found.Max[2]);
						}

						fprintf(file, ", world [%.3f %.3f %.3f %.2f] [%.3f %.3f %.3f %.2f] [%.3f %.3f %.3f %.2f]\n", m[0], m[1], m[2], m[3], m[4], m[5], m[6],
							m[7], m[8], m[9], m[10], m[11]);
					}

					// What the LOD filter took out of this frame's scene, and the main view mesh it preferred
					for (const auto& [item, mainKey] : lodDuplicates)
					{
						auto mesh = W.Meshes.find(MeshKey(*item));
						auto main = W.Meshes.find(mainKey);

						if (mesh == W.Meshes.end() || main == W.Meshes.end())
						{
							continue;
						}

						const Mesh& left = mesh->second;
						const Mesh& kept = main->second;
						const float* m = item->World;
						fprintf(file, "LOD left out: vb %u start %u, %u triangles, alpha texture %u, local %.2f %.2f %.2f .. %.2f %.2f %.2f, for main view vb %u, %u triangles, local %.2f %.2f %.2f .. %.2f %.2f %.2f, position %.2f %.2f %.2f\n",
							item->VertexBuffer, item->StartIndex, left.Triangles, item->AlphaTexture, left.Min[0], left.Min[1], left.Min[2], left.Max[0], left.Max[1], left.Max[2],
							kept.VertexBuffer, kept.Triangles, kept.Min[0], kept.Min[1], kept.Min[2], kept.Max[0], kept.Max[1], kept.Max[2], m[3], m[7], m[11]);
					}

					fclose(file);
				}

				Log("View saved: %u instances (%u camera attached skipped), eye %.2f %.2f %.2f, forward %.3f %.3f %.3f", W.InstanceCount, W.CameraAttached,
					eye[0], eye[1], eye[2], input.Camera[8], input.Camera[9], input.Camera[10]);
			}

			uint32_t* probes = nullptr;
			D3D12_RANGE probeRange = { 0, ProbeCount * 16 };

			if (SUCCEEDED(W.ProbeReadback->Map(0, &probeRange, reinterpret_cast<void**>(&probes))))
			{
				// One line per probe row, then every distinct instance that was hit
				std::vector<uint32_t> hitInstances;

				for (uint32_t row = 0; row < 5; row++)
				{
					char line[512] = {};
					size_t length = 0;

					for (uint32_t column = 0; column < 5; column++)
					{
						const uint32_t* probe = probes + (row * 5 + column) * 4;
						float t;
						memcpy(&t, &probe[2], sizeof(t));
						// probe[3] >> 1 = coincident instance + 1 (Trace.hlsl)
						uint32_t second = probe[3] >> 1;
						length += !probe[3] ? snprintf(line + length, sizeof(line) - length, "     miss         ") : second ?
							snprintf(line + length, sizeof(line) - length, " %5u@%7.2f&%-4u", probe[0], t, second - 1) :
							snprintf(line + length, sizeof(line) - length, " %5u@%7.2f     ", probe[0], t);

						auto addInstance = [&](uint32_t index)
						{
							if (std::find(hitInstances.begin(), hitInstances.end(), index) == hitInstances.end())
							{
								hitInstances.push_back(index);
							}
						};

						if (probe[3])
						{
							addInstance(probe[0]);
						}

						if (second)
						{
							addInstance(second - 1);
						}
					}

					Log("  Probes (instance@distance&coincident instance):%s", line);
				}

				for (uint32_t index : hitInstances)
				{
					if (index >= W.InstanceItems.size())
					{
						continue;
					}

					const rt::DrawItem& item = W.InstanceItems[index].first;
					auto found = W.Meshes.find(W.InstanceItems[index].second);

					// Skinned instances have no Mesh entry
					if (found == W.Meshes.end())
					{
						Log("  Instance %u: skinned, vb %u ib %u (start %u, count %u)", index, item.VertexBuffer, item.IndexBuffer, item.StartIndex, item.IndexCount);
						continue;
					}

					const Mesh& mesh = found->second;
					const float* m = item.World;
					Log("  Instance %u: vb %u (+%u, stride %u, format %u) ib %u (start %u, count %u, base %d), %u vertices, %u triangles, local %.2f %.2f %.2f .. %.2f %.2f %.2f",
						index, item.VertexBuffer, item.VertexOffset, item.VertexStride, item.PositionFormat, item.IndexBuffer, item.StartIndex, item.IndexCount,
						item.BaseVertex, mesh.Vertices, mesh.Triangles, mesh.Min[0], mesh.Min[1], mesh.Min[2], mesh.Max[0], mesh.Max[1], mesh.Max[2]);
					Log("    world [%.3f %.3f %.3f %.2f] [%.3f %.3f %.3f %.2f] [%.3f %.3f %.3f %.2f]", m[0], m[1], m[2], m[3], m[4], m[5], m[6], m[7], m[8], m[9],
						m[10], m[11]);
				}

				D3D12_RANGE noWrite = { 0, 0 };
				W.ProbeReadback->Unmap(0, &noWrite);
			}
		}

		if (!builds.empty() && W.Frame % 30 == 0)
		{
			Log("Frame %llu: %zu new meshes (%llu triangles), %zu meshes, %u instances, %u waiting", (unsigned long long)W.Frame, builds.size(),
				(unsigned long long)triangles, W.Meshes.size(), W.InstanceCount, PendingMeshes);
		}
	}

	// Which instance first blocked the sun rays of each probe pixel (Shadow.hlsl ShadowProbes), with the frame's
	// instance list (TLAS order)
	void LogShadowProbes(const ShadowWork& shadow, const std::vector<InstanceRecord>& instances)
	{
		const uint32_t* probes = nullptr;
		D3D12_RANGE range = { 0, ProbeCount * 16 };

		if (FAILED(W.ShadowProbeReadback->Map(0, &range, reinterpret_cast<void**>(const_cast<uint32_t**>(&probes)))))
		{
			return;
		}

		Log("Shadow probes, frame %llu (blocked rays of the probe pixels, first blocker), %zu instances listed:", (unsigned long long)shadow.Frame,
			instances.size());

		for (uint32_t i = 0; i < ProbeCount; i++)
		{
			const uint32_t* probe = probes + i * 4;
			float t;
			memcpy(&t, &probe[1], sizeof(t));

			if (!probe[0])
			{
				Log("  %u,%u: %u of %u blocked", i % 5, i / 5, probe[2], probe[3]);
				continue;
			}

			uint32_t index = probe[0] - 1;

			if (index < instances.size())
			{
				const rt::DrawItem& item = instances[index].Item;
				Log("  %u,%u: %u of %u blocked, first by instance %u at %.2f m: vb %u ib %u start %u, %u triangles, %s, at %.2f %.2f %.2f", i % 5, i / 5,
					probe[2], probe[3], index, t, item.VertexBuffer, item.IndexBuffer, item.StartIndex, instances[index].Triangles,
					item.Flags & rt::DrawItemMainView ? "main view" : "other pass", item.World[3], item.World[7], item.World[11]);
			}
			else
			{
				Log("  %u,%u: %u of %u blocked, first by instance %u at %.2f m", i % 5, i / 5, probe[2], probe[3], index, t);
			}
		}

		D3D12_RANGE noWrite = { 0, 0 };
		W.ShadowProbeReadback->Unmap(0, &noWrite);
	}

	// ---- Trace thread: traces each shadow frame as soon as the game publishes it, against the newest finished TLAS,
	// independently of the frame's scene update (which can take milliseconds with skinning). That lets the game wait
	// for the result within the frame (same frame mode). One trace in flight; Submitted is published right after the
	// submission, Done once the GPU finished.
	void ShadowThread(rt::FrameHeader* header, std::wstring dumpPath, std::atomic<bool>* stop, HANDLE shadowEvent)
	{
		rt::ShadowState& shadows = header->Shadows;
		uint64_t frequency = 0;
		W.Queue->GetTimestampFrequency(&frequency);

		while (!*stop && !W.Removed)
		{
			// The module sets the event on every publish, the timeout only covers a missed one (a sleep without the
			// event would take a whole 15.6 ms timer tick)
			WaitForSingleObject(shadowEvent ? shadowEvent : W.ShadowDoneEvent, shadowEvent ? 5 : 1);

			if (!W.ShadowPipeline)
			{
				continue;
			}

			// The newest published frame. If the module sent its own scene (same frame mode), its TLAS first: moving
			// objects (the ship, NPCs) were a frame off against the last frame's scene. A scene that doesn't arrive in
			// time (dropped because the worker was busy) isn't waited for long.
			uint64_t newest = 0;

			for (uint32_t i = 0; i < rt::ShadowSlots; i++)
			{
				newest = std::max(newest, (uint64_t)shadows.Slots[i].Frame);
			}

			if (newest > W.LastShadowFrame && header->ShadowFrame >= newest && W.PublishedTlasFrame < newest)
			{
				LARGE_INTEGER start;
				LARGE_INTEGER now;
				LARGE_INTEGER frequency;
				QueryPerformanceCounter(&start);
				QueryPerformanceFrequency(&frequency);

				do
				{
					WaitForSingleObject(W.TlasEvent, 1);
					QueryPerformanceCounter(&now);
				}
				while (W.PublishedTlasFrame < newest && (now.QuadPart - start.QuadPart) * 1000 < frequency.QuadPart * 6 && !*stop);
			}

			ComPtr<ID3D12Resource> tlas;
			std::vector<InstanceRecord> instances;

			{
				std::lock_guard lock(W.TlasMutex);
				tlas = W.PublishedTlas;

				if (W.DumpShadow || CompareNext)
				{
					// A trace of a frame against an older scene: everything that moves jumps back for a frame
					if (newest > W.LastShadowFrame)
					{
						Log("Trace of shadow frame %llu against the scene of frame %llu", (unsigned long long)newest, (unsigned long long)W.PublishedTlasFrame.load());
					}

					instances = PublishedInstances;
				}
			}

			if (!tlas)
			{
				continue;
			}

			ShadowWork shadow = {};
			bool dump = false;
			bool probe = false;

			{
				std::lock_guard scene(W.SceneMutex);
				W.ShadowAllocator->Reset();
				W.ShadowList->Reset(W.ShadowAllocator.Get(), nullptr);
				dump = W.DumpShadow;
				// The frame right after Save view's (that one traces the scene comparison)
				probe = !dump && CompareStage == 2;
				W.ShadowList->EndQuery(W.ShadowTimestamps.Get(), D3D12_QUERY_TYPE_TIMESTAMP, 0);
				shadow = RecordShadow(W.ShadowList.Get(), tlas->GetGPUVirtualAddress(), shadows, dump, probe);

				if (!shadow.Frame)
				{
					W.ShadowList->Close();
					continue;
				}

				W.ShadowList->EndQuery(W.ShadowTimestamps.Get(), D3D12_QUERY_TYPE_TIMESTAMP, 1);
				W.ShadowList->ResolveQueryData(W.ShadowTimestamps.Get(), D3D12_QUERY_TYPE_TIMESTAMP, 0, 2, W.ShadowTimestampReadback.Get(), 0);

				if (dump || CompareNext)
				{
					D3D12_RESOURCE_BARRIER barrier = {};
					barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
					W.ShadowList->ResourceBarrier(1, &barrier);
					// The flicker check's first frame goes to the second set, read together with the next frame's
					shadow.Readback = RecordShadowReadback(W.ShadowList.Get(), shadow.Slot, ShadowReadbacks[!dump && CompareStage == 2 ? 1 : 0]);
				}

				W.ShadowList->Close();
				ID3D12CommandList* lists[] = { W.ShadowList.Get() };

				{
					// After the game's GPU wrote the frame's input
					std::lock_guard lock(W.QueueMutex);
					W.Queue->Wait(W.ShadowFence.Get(), shadow.Frame);
					W.Queue->ExecuteCommandLists(1, lists);
					W.Queue->Signal(W.WorkerFence.Get(), shadow.Frame);
					W.Queue->Signal(W.ShadowDone.Get(), shadow.Frame);
				}

				W.ShadowSubmittedValue = shadow.Frame;

				if (dump)
				{
					W.DumpShadow = false;
				}

				MemoryBarrier();
				InterlockedExchange64(reinterpret_cast<volatile LONG64*>(&shadows.Submitted), (LONG64)shadow.Frame);
			}

			W.ShadowDone->SetEventOnCompletion(shadow.Frame, W.ShadowDoneEvent);

			while (WaitForSingleObject(W.ShadowDoneEvent, 1000) == WAIT_TIMEOUT)
			{
				if (FAILED(W.Device->GetDeviceRemovedReason()) || *stop)
				{
					break;
				}
			}

			if (W.ShadowDone->GetCompletedValue() < shadow.Frame)
			{
				continue;
			}

			uint64_t* timestamps = nullptr;
			D3D12_RANGE range = { 0, 16 };

			if (frequency && SUCCEEDED(W.ShadowTimestampReadback->Map(0, &range, reinterpret_cast<void**>(&timestamps))))
			{
				shadows.TraceMs = (float)((double)(timestamps[1] - timestamps[0]) * 1000.0 / (double)frequency);
				D3D12_RANGE noWrite = { 0, 0 };
				W.ShadowTimestampReadback->Unmap(0, &noWrite);
			}

			shadows.DoneCamera = shadow.Camera;
			shadows.DoneGeneration = W.ShadowGeneration;
			MemoryBarrier();
			InterlockedExchange64(reinterpret_cast<volatile LONG64*>(&shadows.Done), (LONG64)shadow.Frame);
			InterlockedExchange64(reinterpret_cast<volatile LONG64*>(&shadows.Processing), 0);
			bool shadowReadback = shadow.Readback;

			if (probe)
			{
				LogShadowProbes(shadow, instances);
			}

			// Save view diagnostics
			if (shadowReadback)
			{
				// <folder>\RayTracingView.bmp -> <folder>\RayTracingShadow_*.bmp
				std::wstring stem = dumpPath;
				stem = stem.substr(0, stem.find_last_of(L'.'));

				if (stem.size() >= 4 && stem.compare(stem.size() - 4, 4, L"View") == 0)
				{
					stem.resize(stem.size() - 4);
				}

				if (dump)
				{
					AnalyzeShadowReadback(shadow, shadows, stem);
					CompareStage = 2;
					CompareNext = true;
				}
				else if (CompareStage == 2)
				{
					// Only the frame's state now, its pixels are read with the second frame's
					static ShadowWork firstWork;
					firstWork = shadow;
					FirstSnapshot.Frame = shadow.Frame;
					FirstSnapshot.Instances = instances;
					FirstWork = &firstWork;
					CompareStage = 1;
				}
				else if (CompareStage == 1)
				{
					// The next frame right after: the detailed comparison
					static ShadowSnapshot second;
					second.Instances = instances;
					bool ok = FirstWork && TakeSnapshot(*FirstWork, FirstSnapshot, ShadowReadbacks[1]) && TakeSnapshot(shadow, second, ShadowReadbacks[0]);

					if (ok)
					{
						CompareSnapshots(FirstSnapshot, second, stem);
						EverFlipped.assign(FirstSnapshot.Visibility.size(), 0);
						TrackFlips(FirstSnapshot, second);
					}

					CompareStage = ok ? -FlickerFrames : 0;
					CompareNext = ok;
				}
				else if (CompareStage < 0)
				{
					// The frames after that: when the shadows change, and where they ever did
					static ShadowSnapshot later;
					later.Instances = instances;

					if (TakeSnapshot(shadow, later, ShadowReadbacks[0]))
					{
						TrackFlips(FirstSnapshot, later);
					}

					if (++CompareStage == 0)
					{
						CompareNext = false;
						WriteEverFlipped(stem);
					}
				}
			}
		}
	}

}

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int)
{
	// Short timed waits in the trace thread, the default 15.6 ms timer tick would stretch them
	timeBeginPeriod(1);
	int argc = 0;
	wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);

	// <game pid> <flags> "<log>" "<dump>"
	if (!argv || argc < 5)
	{
		return 1;
	}

	uint32_t gamePid = (uint32_t)wcstoul(argv[1], nullptr, 10);
	uint32_t flags = (uint32_t)wcstoul(argv[2], nullptr, 10);
	std::wstring dumpPath = argv[4];
	LogFile = _wfopen(argv[3], L"w");
	Log("Worker started for game pid %u", gamePid);

	HANDLE game = OpenProcess(SYNCHRONIZE, FALSE, gamePid);
	wchar_t name[128];

	rt::MakeName(name, std::size(name), rt::FrameMappingName, gamePid);
	HANDLE frameMapping = OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, name);
	rt::MakeName(name, std::size(name), rt::GeoMappingName, gamePid);
	HANDLE geoMapping = OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, name);
	rt::MakeName(name, std::size(name), rt::FrameEventName, gamePid);
	HANDLE frameEvent = OpenEventW(SYNCHRONIZE, FALSE, name);
	// Optional, the trace thread polls without it
	rt::MakeName(name, std::size(name), rt::ShadowEventName, gamePid);
	HANDLE shadowEvent = OpenEventW(SYNCHRONIZE, FALSE, name);

	auto* header = frameMapping ? static_cast<rt::FrameHeader*>(MapViewOfFile(frameMapping, FILE_MAP_ALL_ACCESS, 0, 0, rt::FrameMappingSize)) : nullptr;
	void* geo = geoMapping ? MapViewOfFile(geoMapping, FILE_MAP_ALL_ACCESS, 0, 0, rt::GeoMappingSize) : nullptr;

	if (!game || !header || !geo || !frameEvent)
	{
		Log("Opening the game's channels failed (%u)", (unsigned)GetLastError());

		return 2;
	}

	if (header->Magic != rt::FrameMagic || header->Version != rt::ProtocolVersion)
	{
		Log("Protocol mismatch: module version %u, worker version %u", header->Version, rt::ProtocolVersion);
		header->Stats.Status = rt::StatusExited;

		return 3;
	}

	rt::WorkerStats& stats = header->Stats;

	if (!CreateDevice(flags))
	{
		stats.Status = rt::StatusUnsupported;

		return 4;
	}

	if (!CreateTracePipeline())
	{
		Log("The validation view is unavailable");
	}

	W.GamePid = gamePid;

	if (!CreateShadowPipeline())
	{
		Log("The shadow pipeline is unavailable");
	}

	if (!CreateSkinPipeline())
	{
		Log("The skinning pipeline is unavailable, skinned meshes are left out");
	}

	// The geometry thread starts right away, the game streams buffers while it loads
	rt::GeoRing ring;
	ring.Attach(geo);
	std::atomic<bool> stopGeometry = false;
	std::thread geometryThread(GeometryThread, ring, &stopGeometry);
	std::atomic<bool> stopShadows = false;
	std::thread shadowThread(ShadowThread, header, dumpPath, &stopShadows, shadowEvent);

	stats.Status = rt::StatusRunning;
	Log("Ready");

	FrameInput input;
	uint32_t lastDump = header->DumpRequest;
	HANDLE waits[] = { frameEvent, game };

	for (;;)
	{
		DWORD wait = WaitForMultipleObjects(2, waits, FALSE, 1000);

		if (wait == WAIT_OBJECT_0 + 1 || header->Shutdown)
		{
			Log("Game exited");
			break;
		}

		uint64_t frame = header->Frame;

		if (frame == header->Consumed)
		{
			continue;
		}

		MemoryBarrier();
		uint32_t count = std::min(header->ItemCount, rt::MaxDrawItems);
		const auto* items = reinterpret_cast<const rt::DrawItem*>(reinterpret_cast<const uint8_t*>(header) + rt::DrawListOffset);
		input.Items.assign(items, items + count);
		uint32_t skinnedCount = std::min(header->SkinnedCount, rt::MaxSkinnedItems);
		const auto* skinned = reinterpret_cast<const rt::SkinnedItem*>(reinterpret_cast<const uint8_t*>(header) + rt::SkinnedListOffset);
		input.Skinned.assign(skinned, skinned + skinnedCount);
		uint32_t dynamicCount = std::min(header->DynamicCount, rt::MaxDynamicItems);
		uint32_t dynamicBytes = std::min(header->DynamicBytes, rt::DynamicDataSize);
		const auto* dynamicItems = reinterpret_cast<const rt::DynamicItem*>(reinterpret_cast<const uint8_t*>(header) + rt::DynamicListOffset);
		const uint8_t* dynamicData = reinterpret_cast<const uint8_t*>(header) + rt::DynamicDataOffset;
		input.Dynamic.assign(dynamicItems, dynamicItems + dynamicCount);
		input.DynamicData.assign(dynamicData, dynamicData + dynamicBytes);
		input.Settings = header->Settings;
		input.ShadowFrame = header->ShadowFrame;
		input.WindTime = header->WindTime;
		input.WindWeather = header->WindWeather;
		input.CameraValid = header->CameraValid != 0;
		memcpy(input.Camera, header->CameraRight, sizeof(float) * 4);
		memcpy(input.Camera + 4, header->CameraUp, sizeof(float) * 4);
		memcpy(input.Camera + 8, header->CameraForward, sizeof(float) * 4);
		memcpy(input.Camera + 12, header->Eye, sizeof(float) * 4);
		uint32_t dumpRequest = header->DumpRequest;
		input.Dump = dumpRequest != lastDump;
		lastDump = dumpRequest;
		MemoryBarrier();
		header->Consumed = frame;

		if (W.Removed)
		{
			continue;
		}

		ProcessFrame(input, dumpPath.c_str(), stats, header->Shadows);

		if (W.Removed)
		{
			stats.Status = rt::StatusDeviceRemoved;
			stats.RemovedReason = (uint32_t)W.Device->GetDeviceRemovedReason();
			continue;
		}

		stats.Frames = W.Frame;
		stats.BlasCount = (uint32_t)W.Meshes.size();
		stats.SkinnedInstances = W.SkinnedInstances;
		stats.DynamicInstances = W.DynamicInstances;
		stats.WindInstances = W.WindInstances;
		stats.SkinnedMeshes = (uint32_t)W.SkinMeshes.size();
		stats.BlasMB = (uint32_t)(W.BlasBytes >> 20);
		stats.Instances = W.InstanceCount;
		stats.PersistedInstances = W.PersistedInstances;
		stats.AlphaInstances = W.AlphaInstances;
		stats.AlphaTextures = (uint32_t)W.AlphaTextures.size();
		stats.AlphaTextureMB = (uint32_t)(W.AlphaTextureBytes >> 20);
		stats.AlphaMeshes = (uint32_t)W.AlphaMeshes.size();
		stats.Banned = (uint32_t)W.Banned.size();
		stats.BannedOutOfRange = W.BannedCount[BanOutOfRange];
		stats.BannedExtent = W.BannedCount[BanExtent];
		stats.BannedFlat = W.BannedCount[BanFlat];
		stats.PendingMeshes = PendingMeshes;

		{
			std::lock_guard lock(Store.Mutex);
			stats.GeometryCount = (uint32_t)Store.Buffers.size();
			stats.GeometryMB = (uint32_t)(Store.Bytes >> 20);
		}
	}

	stopGeometry = true;
	geometryThread.join();
	stopShadows = true;
	shadowThread.join();
	stats.Status = rt::StatusExited;

	return 0;
}
