// Every static Havok mesh the game hands to the APEX particle module is cooked into a PhysX triangle mesh
// (BlockingViewMesh, PxCooking::cookTriangleMesh into a memory blob, then PxPhysics::createTriangleMesh).
// The cooking runs while the module holds the lock the render thread polls every frame, so newly streamed in
// areas stall the frame. Cooked blobs are deterministic for the same vertex/index data, so they're stored in
// cache\PhysXCache.bin, loaded when the APEX module is, and handed back instead of cooking again.
//
// File format (shared with the offline cache builder): the 8 byte magic "AC4PXC01", then entries of
// uint64 FNV-1a hash of the mesh, uint32 blob size and the cooked blob.

#include "PhysX.h"

#include <cstdio>
#include <cstring>
#include <io.h>
#include <unordered_map>
#include <vector>

namespace PhysX::Cache
{
	namespace
	{
		// ApexParticles_x86.dll - "jmp CookTriangleMesh" thunk every caller goes through, and its target
		constexpr uintptr_t CookThunkRva = 0x3337;
		constexpr uintptr_t CookFuncRva = 0x19E20;
		constexpr uint8_t CookFuncPrologue[6] = { 0x55, 0x8B, 0xEC, 0x6A, 0xFF, 0x68 };

		constexpr char CacheFileMagic[8] = { 'A', 'C', '4', 'P', 'X', 'C', '0', '1' };

		typedef void*(__thiscall* CookTriangleMeshFunc)(void* cooker, int vertexCount, const void* vertices, int vertexStride, int triangleCount, const void* indices, int* outSize);
		typedef void*(__cdecl* GetAllocatorFunc)();
		typedef void*(__thiscall* AllocateFunc)(void* allocator, size_t size, const char* typeName, const char* filename, int line);

		CookTriangleMeshFunc OriginalCookTriangleMesh = nullptr;
		void* PhysXAllocator = nullptr;
		bool Installed = false;
		bool InstallFailed = false;

		SRWLOCK CookedMeshesLock = SRWLOCK_INIT;
		std::unordered_map<uint64_t, std::vector<uint8_t>> CookedMeshes;
		FILE* CacheFile = nullptr;

		volatile LONG Hits = 0;
		volatile LONG Misses = 0;
		volatile LONG MissMicroseconds = 0;
		volatile LONG MaxMissMicroseconds = 0;
		LARGE_INTEGER LastStatsTime = {};

		std::filesystem::path GetCacheFilePath()
		{
			std::filesystem::path directory = cp::GetDirectory() / "cache";
			std::error_code error;

			std::filesystem::create_directories(directory, error);

			return directory / "PhysXCache.bin";
		}

		// FNV-1a over the raw vertex and index data
		uint64_t HashMesh(int vertexCount, const void* vertices, int vertexStride, int triangleCount, const void* indices)
		{
			uint64_t hash = 0xCBF29CE484222325ull;

			auto mix = [&hash](const void* data, size_t size)
			{
				const uint8_t* bytes = static_cast<const uint8_t*>(data);

				for (size_t i = 0; i < size; i++)
				{
					hash ^= bytes[i];
					hash *= 0x100000001B3ull;
				}
			};

			mix(&vertexCount, sizeof(vertexCount));
			mix(&triangleCount, sizeof(triangleCount));
			mix(vertices, static_cast<size_t>(vertexCount) * vertexStride);
			mix(indices, static_cast<size_t>(triangleCount) * 12);

			return hash;
		}

		void LoadCacheFile()
		{
			std::filesystem::path path = GetCacheFilePath();
			FILE* file = nullptr;
			bool valid = false;
			long validLength = 0;

			if (_wfopen_s(&file, path.c_str(), L"rb") == 0 && file)
			{
				char magic[8] = {};

				valid = fread(magic, 1, sizeof(magic), file) == sizeof(magic) && memcmp(magic, CacheFileMagic, sizeof(magic)) == 0;
				validLength = valid ? static_cast<long>(sizeof(magic)) : 0;

				while (valid)
				{
					uint64_t key = 0;
					uint32_t size = 0;

					if (fread(&key, sizeof(key), 1, file) != 1 || fread(&size, sizeof(size), 1, file) != 1)
					{
						break;
					}

					std::vector<uint8_t> blob(size);

					if (size == 0 || fread(blob.data(), 1, size, file) != size)
					{
						break;
					}

					CookedMeshes[key] = std::move(blob);
					validLength = ftell(file);
				}

				fclose(file);
			}

			// New meshes cooked in game (missing from the prebuilt cache, or modded) are appended. A partial entry left
			// by a crash while appending is cut off, the file is only recreated when it isn't a cache file at all
			if (valid && _wfopen_s(&CacheFile, path.c_str(), L"r+b") == 0 && CacheFile)
			{
				_chsize_s(_fileno(CacheFile), validLength);
				fseek(CacheFile, 0, SEEK_END);
			}
			else
			{
				CookedMeshes.clear();

				if (_wfopen_s(&CacheFile, path.c_str(), L"wb") == 0 && CacheFile)
				{
					fwrite(CacheFileMagic, 1, sizeof(CacheFileMagic), CacheFile);
					fflush(CacheFile);
				}
				else
				{
					cp::LogWarning("Couldn't create %s, newly cooked meshes aren't saved", reinterpret_cast<const char*>(path.u8string().c_str()));
				}
			}
		}

		void* __fastcall CookTriangleMesh(void* cooker, void*, int vertexCount, const void* vertices, int vertexStride, int triangleCount, const void* indices, int* outSize)
		{
			if (!SyncToggles.CookingCache || !vertices || !indices || vertexCount <= 0 || triangleCount <= 0 || !outSize)
			{
				return OriginalCookTriangleMesh(cooker, vertexCount, vertices, vertexStride, triangleCount, indices, outSize);
			}

			uint64_t key = HashMesh(vertexCount, vertices, vertexStride, triangleCount, indices);

			AcquireSRWLockShared(&CookedMeshesLock);

			auto cached = CookedMeshes.find(key);

			if (cached != CookedMeshes.end())
			{
				size_t size = cached->second.size();
				// The caller frees the blob with physx::shdfnd::Allocator::deallocate
				AllocateFunc allocate = reinterpret_cast<AllocateFunc>((*reinterpret_cast<uintptr_t**>(PhysXAllocator))[1]);
				void* blob = allocate(PhysXAllocator, size, "PhysXCache", "Cache.cpp", __LINE__);

				if (blob)
				{
					memcpy(blob, cached->second.data(), size);
					*outSize = static_cast<int>(size);
				}

				ReleaseSRWLockShared(&CookedMeshesLock);

				if (blob)
				{
					InterlockedIncrement(&Hits);

					return blob;
				}
			}
			else
			{
				ReleaseSRWLockShared(&CookedMeshesLock);
			}

			LARGE_INTEGER start;
			LARGE_INTEGER end;
			LARGE_INTEGER frequency;

			QueryPerformanceCounter(&start);

			void* blob = OriginalCookTriangleMesh(cooker, vertexCount, vertices, vertexStride, triangleCount, indices, outSize);

			QueryPerformanceCounter(&end);
			QueryPerformanceFrequency(&frequency);

			LONG microseconds = static_cast<LONG>((end.QuadPart - start.QuadPart) * 1000000 / frequency.QuadPart);

			InterlockedIncrement(&Misses);
			InterlockedExchangeAdd(&MissMicroseconds, microseconds);

			if (blob && *outSize > 0)
			{
				AcquireSRWLockExclusive(&CookedMeshesLock);

				if (microseconds > MaxMissMicroseconds)
				{
					MaxMissMicroseconds = microseconds;
				}

				if (CookedMeshes.find(key) == CookedMeshes.end())
				{
					uint32_t size = static_cast<uint32_t>(*outSize);
					const uint8_t* bytes = static_cast<const uint8_t*>(blob);

					CookedMeshes[key] = std::vector<uint8_t>(bytes, bytes + size);

					if (CacheFile)
					{
						fwrite(&key, sizeof(key), 1, CacheFile);
						fwrite(&size, sizeof(size), 1, CacheFile);
						fwrite(blob, 1, size, CacheFile);
						fflush(CacheFile);
					}
				}

				ReleaseSRWLockExclusive(&CookedMeshesLock);
			}

			return blob;
		}
	}

	// ApexParticles_x86.dll is only loaded once the game creates the turbulence manager, install on first use
	void EnsureInstalled()
	{
		if (Installed || InstallFailed)
		{
			return;
		}

		HMODULE apexParticles = GetModuleHandleA("ApexParticles_x86.dll");
		HMODULE physXCommon = GetModuleHandleA("PhysX3Common_x86.dll");

		if (!apexParticles || !physXCommon)
		{
			return;
		}

		uintptr_t base = reinterpret_cast<uintptr_t>(apexParticles);
		const uint8_t* thunk = reinterpret_cast<const uint8_t*>(base + CookThunkRva);
		uintptr_t cookFunc = base + CookFuncRva;
		GetAllocatorFunc getAllocator = reinterpret_cast<GetAllocatorFunc>(GetProcAddress(physXCommon, "?getAllocator@shdfnd@physx@@YAAAVPxAllocatorCallback@2@XZ"));

		if (thunk[0] != 0xE9 || reinterpret_cast<uintptr_t>(thunk + 5) + *reinterpret_cast<const int32_t*>(thunk + 1) != cookFunc ||
			memcmp(reinterpret_cast<const void*>(cookFunc), CookFuncPrologue, sizeof(CookFuncPrologue)) != 0 || !getAllocator)
		{
			InstallFailed = true;
			cp::LogWarning("Cooking cache: unexpected ApexParticles_x86.dll version, not installed");

			return;
		}

		PhysXAllocator = getAllocator();
		OriginalCookTriangleMesh = reinterpret_cast<CookTriangleMeshFunc>(cookFunc);

		LoadCacheFile();

		if (!cp::Patch::Jump(base + CookThunkRva, 5, reinterpret_cast<const void*>(&CookTriangleMesh), { thunk[0], thunk[1], thunk[2], thunk[3], thunk[4] }))
		{
			InstallFailed = true;
			cp::LogWarning("Cooking cache not installed");

			return;
		}

		Installed = true;

		QueryPerformanceCounter(&LastStatsTime);

		cp::Log("Cooking cache installed, %u cooked meshes loaded", static_cast<unsigned int>(CookedMeshes.size()));
	}

	void LogStats()
	{
		if (!Installed || !SyncToggles.LogCookingStats)
		{
			return;
		}

		LARGE_INTEGER now;
		LARGE_INTEGER frequency;

		QueryPerformanceCounter(&now);
		QueryPerformanceFrequency(&frequency);

		if (now.QuadPart - LastStatsTime.QuadPart < frequency.QuadPart * 2)
		{
			return;
		}

		LastStatsTime = now;

		LONG hits = InterlockedExchange(&Hits, 0);
		LONG misses = InterlockedExchange(&Misses, 0);
		LONG missMicroseconds = InterlockedExchange(&MissMicroseconds, 0);
		LONG maxMissMicroseconds = InterlockedExchange(&MaxMissMicroseconds, 0);

		if (hits || misses)
		{
			cp::Log("Cooking: %d cooked (%.2f ms total, %.2f ms max), %d from cache", misses, missMicroseconds / 1000.0, maxMissMicroseconds / 1000.0, hits);
		}
	}
}
