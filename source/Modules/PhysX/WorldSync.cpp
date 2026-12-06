// With PhysX enabled, every physics frame the game takes the exclusive physics world lock, builds a
// refcounted hkpPhysicsSystem of the entire Havok world (hkpWorld::getWorldAsOneSystem) and pushes
// every rigid body through the APEX turbulence manager. Static bodies that are already registered
// are rejected only after cinfo construction, transform composition, CRC hashing and a map lookup
// for every shape and child shape, which costs milliseconds on a streamed in world.
// This replaces it with a sync that only hands the turbulence manager bodies it hasn't seen yet,
// while phantoms (character capsules) are still updated every frame.

#include "PhysX.h"

#include <deque>
#include <unordered_set>
#include <vector>

namespace PhysX::WorldSync
{
	namespace
	{
		// sub_427DA0 (PhysicWorldUpdate) - getWorldAsOneSystem, turbulence sync, removeReference
		constexpr uintptr_t WorldSyncAddr = 0x427DDB;
		constexpr size_t WorldSyncSize = 0x19;
		uintptr_t WorldSyncJumpBack = WorldSyncAddr + WorldSyncSize;

		// Turbulence manager listener for a rigid body being removed from the Havok world (sub_865400)
		constexpr uintptr_t RemoveBodyAddr = 0x865400;
		constexpr size_t RemoveBodySize = 0x6;
		uintptr_t RemoveBodyJumpBack = RemoveBodyAddr + RemoveBodySize;

		// Turbulence manager static triangle mesh submit (sub_860730), the wrapper cooks it on its next tick
		constexpr uintptr_t SubmitMeshAddr = 0x860730;
		constexpr size_t SubmitMeshSize = 0x6;
		uintptr_t SubmitMeshJumpBack = SubmitMeshAddr + SubmitMeshSize;

		// Not constexpr, the stubs call through them
		uintptr_t GetWorldAsOneSystemAddr = 0xC3AE30;
		uintptr_t SyncPhysicsSystemAddr = 0x8655D0;
		uintptr_t RemoveReferenceAddr = 0xBA31A0;

		// Layout of hkpPhysicsSystem as read by the turbulence manager sync (sub_8655D0)
		struct PhysicsSystem
		{
			uint32_t m_VTable;
			uint32_t m_MemSizeAndRefCount;
			uintptr_t* m_RigidBodies;
			int m_RigidBodyCount;
			int m_RigidBodyCapacity;
			uint32_t m_Constraints[3];
			uint32_t m_Actions[3];
			uintptr_t* m_Phantoms;
			int m_PhantomCount;
			int m_PhantomCapacity;
			uint32_t m_Name;
			uint32_t m_UserData;
			uint32_t m_Active;
		};

		static_assert(sizeof(PhysicsSystem) == 0x44, "hkpPhysicsSystem size mismatch");

		struct WorldSignature
		{
			uint64_t Sum = 0;
			uint64_t Xor = 0;
			size_t Count = 0;

			bool operator!=(const WorldSignature& other) const
			{
				return Sum != other.Sum || Xor != other.Xor || Count != other.Count;
			}
		};

		struct PendingBody
		{
			uintptr_t Body;
			uint64_t Key;
		};

		// Only touched from PhysicWorldUpdate while the physics world is locked exclusively
		std::vector<uintptr_t> CurrentBodies;
		std::deque<PendingBody> PendingBodies;
		std::vector<uintptr_t> Phantoms;
		std::unordered_set<uint64_t> KnownBodies;
		std::unordered_set<uint64_t> NextKnownBodies;
		WorldSignature LastSignature;
		uintptr_t LastWorld = 0;
		uintptr_t LastTurbulenceManager = 0;
		int LastPhysXLevel = -1;
		bool CacheDirty = true;
		int SubmittedTriangles = 0;

		// The cached sync needs the removal listener hook to forget bodies that left the world
		bool RemoveBodyInstalled = false;

		// Removal listeners can run outside PhysicWorldUpdate
		SRWLOCK RemovedBodiesLock = SRWLOCK_INIT;
		std::vector<uint64_t> RemovedBodies;

		template <typename T>
		T Read(uintptr_t address)
		{
			return *reinterpret_cast<T*>(address);
		}

		uint64_t GetBodyKey(uintptr_t body)
		{
			// hkpEntity::m_collidable.m_shape
			uintptr_t shape = Read<uintptr_t>(body + 0x10);

			return (static_cast<uint64_t>(body) << 32) | shape;
		}

		// hkpSimulationIsland::m_entities
		void AddIslandBodies(uintptr_t island, bool isFixedIsland)
		{
			uintptr_t* entities = Read<uintptr_t*>(island + 0x4C);
			int count = Read<int>(island + 0x50);

			for (int i = 0; i < count; i++)
			{
				// Same as getWorldAsOneSystem, the fixed island's first entity is the shapeless world body
				if (isFixedIsland && i == 0 && Read<uintptr_t>(entities[0] + 0x10) == 0)
				{
					continue;
				}

				CurrentBodies.push_back(entities[i]);
			}
		}

		void AddIslandArrayBodies(uintptr_t* islands, int count)
		{
			for (int i = 0; i < count; i++)
			{
				AddIslandBodies(islands[i], false);
			}
		}

		void GatherBodies(uintptr_t world)
		{
			CurrentBodies.clear();

			uintptr_t fixedIsland = Read<uintptr_t>(world + 0x20);

			if (fixedIsland)
			{
				AddIslandBodies(fixedIsland, true);
			}

			AddIslandArrayBodies(Read<uintptr_t*>(world + 0x34), Read<int>(world + 0x38));
			AddIslandArrayBodies(Read<uintptr_t*>(world + 0x28), Read<int>(world + 0x2C));
		}

		void GatherPhantoms(uintptr_t world)
		{
			Phantoms.clear();

			uintptr_t* phantoms = Read<uintptr_t*>(world + 0x114);
			int count = Read<int>(world + 0x118);
			uintptr_t border = Read<uintptr_t>(world + 0x1CC);

			for (int i = 0; i < count; i++)
			{
				uintptr_t phantom = phantoms[i];
				bool isBorderPhantom = false;

				if (border)
				{
					for (int j = 0; j < 6; j++)
					{
						if (phantom == Read<uintptr_t>(border + 0x18 + j * 4))
						{
							isBorderPhantom = true;
						}
					}
				}

				if (!isBorderPhantom)
				{
					Phantoms.push_back(phantom);
				}
			}
		}

		WorldSignature GetSignature()
		{
			WorldSignature signature;

			for (uintptr_t body : CurrentBodies)
			{
				uint64_t key = GetBodyKey(body);

				signature.Sum += key;
				signature.Xor ^= key * 0x9E3779B97F4A7C15ull;
			}

			signature.Count = CurrentBodies.size();

			return signature;
		}

		void ResetCache()
		{
			KnownBodies.clear();
			PendingBodies.clear();
			LastSignature = WorldSignature();
		}

		double GetElapsedMilliseconds(LARGE_INTEGER start)
		{
			LARGE_INTEGER now;
			LARGE_INTEGER frequency;

			QueryPerformanceCounter(&now);
			QueryPerformanceFrequency(&frequency);

			return static_cast<double>(now.QuadPart - start.QuadPart) * 1000.0 / static_cast<double>(frequency.QuadPart);
		}

		void SyncPhysicsSystem(uintptr_t turbulenceManager, uintptr_t* bodies, int bodyCount, uintptr_t* phantoms, int phantomCount)
		{
			PhysicsSystem system = {};
			system.m_RigidBodies = bodies;
			system.m_RigidBodyCount = bodyCount;
			system.m_RigidBodyCapacity = bodyCount;
			system.m_Phantoms = phantoms;
			system.m_PhantomCount = phantomCount;
			system.m_PhantomCapacity = phantomCount;

			reinterpret_cast<void(__thiscall*)(uintptr_t, PhysicsSystem*)>(SyncPhysicsSystemAddr)(turbulenceManager, &system);
		}

		// Mesh record built by sub_864A60, +0x08 is the triangle count
		void __cdecl CountSubmittedMesh(uintptr_t record)
		{
			if (!record)
			{
				return;
			}

			SubmittedTriangles += Read<int>(record + 0x8);
		}

		void __cdecl RecordRemovedBody(uintptr_t body)
		{
			if (!SyncToggles.CachedWorldSync || !body)
			{
				return;
			}

			uint64_t key = GetBodyKey(body);

			AcquireSRWLockExclusive(&RemovedBodiesLock);
			RemovedBodies.push_back(key);
			ReleaseSRWLockExclusive(&RemovedBodiesLock);
		}

		// A body removed and re-added between two syncs keeps its key, forget it so it gets sent again
		void ForgetRemovedBodies()
		{
			AcquireSRWLockExclusive(&RemovedBodiesLock);

			if (!RemovedBodies.empty())
			{
				for (uint64_t key : RemovedBodies)
				{
					KnownBodies.erase(key);
				}

				RemovedBodies.clear();
				LastSignature = WorldSignature();
			}

			ReleaseSRWLockExclusive(&RemovedBodiesLock);
		}

		void __cdecl SyncWorld(uintptr_t world, uintptr_t turbulenceManager)
		{
			int physXLevel = GetPhysXLevel();

			if (CacheDirty || world != LastWorld || turbulenceManager != LastTurbulenceManager || physXLevel != LastPhysXLevel)
			{
				ResetCache();
				CacheDirty = false;
				LastWorld = world;
				LastTurbulenceManager = turbulenceManager;
				LastPhysXLevel = physXLevel;
			}

			ForgetRemovedBodies();
			Cache::LogStats();

			GatherBodies(world);
			GatherPhantoms(world);

			WorldSignature signature = GetSignature();

			if (signature != LastSignature)
			{
				NextKnownBodies.clear();
				NextKnownBodies.reserve(CurrentBodies.size());

				for (uintptr_t body : CurrentBodies)
				{
					uint64_t key = GetBodyKey(body);

					NextKnownBodies.insert(key);

					if (KnownBodies.find(key) == KnownBodies.end())
					{
						PendingBodies.push_back({ body, key });
					}
				}

				KnownBodies.swap(NextKnownBodies);
				LastSignature = signature;
			}

			LARGE_INTEGER start;

			QueryPerformanceCounter(&start);

			// Phantoms are character capsules that move, keep them updated every frame
			SyncPhysicsSystem(turbulenceManager, nullptr, 0, Phantoms.data(), static_cast<int>(Phantoms.size()));

			// Submitting a body is cheap here, but every triangle mesh is cooked on the APEX wrapper's next tick while it
			// holds the lock the render thread polls every frame. Limit the triangles submitted per frame so each tick
			// only cooks a bounded amount, newly streamed in bodies are spread over the following frames
			bool sentBody = false;

			SubmittedTriangles = 0;

			while (!PendingBodies.empty())
			{
				if (sentBody && SyncToggles.SyncBudget && (SubmittedTriangles >= SyncToggles.SyncTriangleBudget || GetElapsedMilliseconds(start) >= SyncToggles.SyncBudgetMilliseconds))
				{
					break;
				}

				PendingBody pending = PendingBodies.front();
				PendingBodies.pop_front();

				// Bodies that left the world while queued are no longer known and may already be freed
				if (KnownBodies.find(pending.Key) == KnownBodies.end())
				{
					continue;
				}

				uintptr_t body = pending.Body;

				SyncPhysicsSystem(turbulenceManager, &body, 1, nullptr, 0);
				sentBody = true;

				// The sync bails out when the turbulence manager flags an error, retry the body next frame
				if (Read<uint32_t>(turbulenceManager + 0x24))
				{
					PendingBodies.push_front(pending);

					break;
				}
			}
		}

		void __cdecl EnsureCookingCache()
		{
			Cache::EnsureInstalled();
		}

		// esi = &world, [ebp - 0x8] = turbulence manager
		void __declspec(naked) WorldSyncStub()
		{
			__asm
			{
				pushad
				call EnsureCookingCache
				popad
				cmp SyncToggles.CachedWorldSync, 0
				je Original
				cmp RemoveBodyInstalled, 0
				je Original

				pushad
				push dword ptr [ebp - 0x8]
				push dword ptr [esi]
				call SyncWorld
				add esp, 0x8
				popad
				jmp WorldSyncJumpBack

			Original:
				mov CacheDirty, 1
				mov ecx, [esi]
				call GetWorldAsOneSystemAddr
				mov ecx, [ebp - 0x8]
				mov edi, eax
				push edi
				call SyncPhysicsSystemAddr
				mov ecx, edi
				call RemoveReferenceAddr
				jmp WorldSyncJumpBack
			}
		}

		void __declspec(naked) SubmitMeshStub()
		{
			__asm
			{
				pushad
				// Mesh record is the first stack argument, past the 0x20 bytes of pushad
				push dword ptr [esp + 0x24]
				call CountSubmittedMesh
				add esp, 0x4
				popad
				push ebp
				mov ebp, esp
				sub esp, 0x54
				jmp SubmitMeshJumpBack
			}
		}

		void __declspec(naked) RemoveBodyStub()
		{
			__asm
			{
				pushad
				// Removed body is the first stack argument, past the 0x20 bytes of pushad
				push dword ptr [esp + 0x24]
				call RecordRemovedBody
				add esp, 0x4
				popad
				push ebx
				mov ebx, esp
				sub esp, 0x8
				jmp RemoveBodyJumpBack
			}
		}
	}

	void Install()
	{
		RemoveBodyInstalled = cp::Patch::Jump(RemoveBodyAddr, RemoveBodySize, &RemoveBodyStub, { 0x53, 0x8B, 0xDC, 0x83, 0xEC, 0x08 });

		if (!RemoveBodyInstalled)
		{
			cp::LogWarning("Cached world sync not available, PhysX keeps syncing the entire world every frame");
		}

		// Only counts triangles for the sync triangle budget
		if (!cp::Patch::Jump(SubmitMeshAddr, SubmitMeshSize, &SubmitMeshStub, { 0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x54 }))
		{
			cp::LogWarning("Sync triangle budget not available, only the time budget applies");
		}

		if (!cp::Patch::Jump(WorldSyncAddr, WorldSyncSize, &WorldSyncStub, {
			0x8B, 0x0E, 0xE8, 0x4E, 0x30, 0x81, 0x00, 0x8B, 0x4D, 0xF8, 0x8B, 0xF8, 0x57, 0xE8, 0xE3, 0xD7,
			0x43, 0x00, 0x8B, 0xCF, 0xE8, 0xAC, 0xB3, 0x77, 0x00 }))
		{
			cp::LogWarning("Cached world sync and cooking cache not installed, PhysX keeps syncing the entire world every frame");
		}
	}
}