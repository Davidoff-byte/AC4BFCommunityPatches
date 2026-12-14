// Rope dart swing: with the rope dart selected, hold the aim key (or the controller combo), look at a beam, wall, mast or
// roof edge and release: Edward throws the dart and a swing rope hangs from that point, its bottom just ahead of him, so
// the game's own rope swing (player state 41) takes it. A crosshair shows whether a shot from here makes a rope.
// Ported from the AC4Rope ASI.
//
// The rope is a copy of one of the Jackdaw's swing ropes (SHP_BRG_Jackdaw_RopeSwingAttached_01, object 0x8329D7BBB). When it
// is not in memory its datafile (SHP_BRG_Jackdaw 0x3BDBCBAD1, DataPC_extra_chr.forge) is loaded with the game's loader, the
// ship itself is never added to the world.
//
// Engine calls (AC4BFSP.exe, IDA):
//   0x54D4D0 cdecl() World*; 0x70E810 thiscall(World*) player entity; 0x70E860 / 0x70E880 thiscall(World*, Entity*)
//     World::AddEntity / RemoveEntity. 0x13905A0 cdecl(Entity*) AIEntityHelper::GetHuman.
//   0xA0BE50 thiscall(HandleManager 0x4DD5FA0, u64 id, void*) creates a reference (+1); the object is [hc] when [hc+8] bit 31
//     is set. 0xA2A6C0 cdecl(0, 0xA3FB90(), 0xA3FBA0(), u64 datafile id, HC** slot, 0, 0, 0, 0, 0) queues a forge load.
//   0x527BA0 thiscall(Entity*, Entity** out) copies an entity (vt[3](0, 0) + flags 4|8|0x800000). A copy of a template
//     that was never in the world has a hierarchy at +8 whose kind (+0x50) is cleared first, as the engine's own template
//     spawn sub_7B4470 does. It then writes the matrix into entity+0x10, calls sub_637B40(ent, ent+0x10) and AddEntity.
//   SwingRopeComponent (vt 0x270B3B0): RelativeRopeStartPosition +0xF0 (local; turned into world with the entity matrix on
//     every use, OnAddToWorld only rewrites the end at +0x100).
//   Ground grab test sub_198F9C0: the player within 0.6 m of the rope entity origin (the rope bottom), the player's row 1 .
//     the rope's row 1 >= 0.7071, comp+0xB8 == 0, length >= 0.05 m. So the rope's row 1 is Edward's facing toward the anchor.
//   0x1A7D330 cdecl() player state (41 Rope, 9 Beaming).
//   Selected tool, as sub_169F740: v3 = *(*(human+0x108)+4); if ((v3[+0x9C] & 7) == 1) comp = sub_5220D0(v3); handle =
//     comp+0x1C; sub_13AB100(&handle, &eq) = AssassinSelectedEquipment, 4 = rope dart.
//   Camera: sub_417650 publishes the camera position (0x2ABE530) and rotation quaternion (0x2ABE540). Which of its axes looks
//     forward is taken as the one closest to the camera -> Edward direction.
//   Ray: sub_4C6380 ctor (0xD0 bytes), sub_620E40(ray, layer, 0), sub_630600 CastWorld thiscall(ray, World*, from*, to*,
//     allHits, anyFacing), hits at ray+8 (+0 position, +0x10 normal, +0x20 distance, +0x28 type 1 ground / 4 wall /
//     8 ceiling), sub_4212A0 dtor. Layer 11 = static world geometry, as the game's floor probe.
//   Throw: ActionComponent = 0x5200C0 thiscall(player entity, *(ci*)0x278480C); 0x6625D0 thiscall(comp, alias, flags, 0,
//     *(u16*)0x1E5A380, 3) plays an animation alias. 97FA5D92 = xx_chain_throw_front_center_a.
//   Clip progress: anim = 0x5FC110(*(human+0x108)); 0x667170 thiscall(anim, 0, 0) -> double, the layer-0 track ratio.
//
// Faults inside engine calls that can hold a lock are not swallowed: the game is closed instead (a swallowed fault there hung
// the PC once).

#include <CommunityPatches/HumanUpdate.h>
#include <Windows.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

CP_MODULE("Rope", "1.0.0", "Gameplay", "Rope dart swing: throw the rope dart at a beam or wall and swing from the rope")

namespace
{
	// ------------------------------------------------------------------ settings

	struct
	{
		bool Enabled = true;
		bool RequireRopeDart = true;
		int AimKey = 'G';
		uint32_t PadAim = 0x0300;
		float Range = 40.0f;
		float MaxLength = 25.0f;
		float MinLength = 2.0f;
		float BottomAhead = 0.3f;
		int Layer = 11;
		int LifeSeconds = 120;
		bool Crosshair = true;
		float CrosshairSize = 1.0f;
		int ThrowStyle = 4;
		int ThrowFlags = 0;
		int RopeDelayMs = 350;
		float EndRatio = 0.97f;
		int StallMs = 120;
		uint64_t SourceObject = 0x8329D7BBBull;
		uint64_t SourceDatafile = 0x3BDBCBAD1ull;
	} Settings;

	constexpr int MaxSteps = 8;
	uint32_t SequenceAlias[MaxSteps];
	int SequenceMs[MaxSteps];
	int SequenceCount = 0;

	const char* const DefaultSequences[4] =
	{
		"0x97FA5D92@0,0x97FA5D9A@450",
		"0x95340E47@0",
		"0x97FA5D92@0,0x97FA5D94@450,0x97FA5D9A@900",
		"0x97FA5D92@0,0x97FA5D94@auto,0x97FA5D9A@auto",
	};

	uint64_t ParseU64(const std::string& text, uint64_t fallback)
	{
		uint64_t value = _strtoui64(text.c_str(), nullptr, 0);

		return value ? value : fallback;
	}

	// alias@ms or alias@auto, comma separated. An auto step starts when the clip before it has played to EndRatio, or has
	// held still for StallMs, or after 3 s.
	void ParseSequence(const std::string& text)
	{
		char buffer[256];
		strncpy_s(buffer, text.c_str(), _TRUNCATE);
		SequenceCount = 0;
		char* context = nullptr;

		for (char* token = strtok_s(buffer, ", ", &context); token && SequenceCount < MaxSteps; token = strtok_s(nullptr, ", ", &context))
		{
			uint32_t alias = strtoul(token, nullptr, 0);

			if (!alias)
			{
				continue;
			}

			char* at = strchr(token, '@');
			SequenceAlias[SequenceCount] = alias;
			SequenceMs[SequenceCount] = !at ? 0 : _stricmp(at + 1, "auto") == 0 ? -1 : atoi(at + 1);
			SequenceCount++;
		}
	}

	void LoadSequence()
	{
		int style = Settings.ThrowStyle < 1 || Settings.ThrowStyle > 4 ? 4 : Settings.ThrowStyle;
		char key[16];
		sprintf_s(key, "Sequence%d", style);
		ParseSequence(cp::Config::GetString("Throw", key, DefaultSequences[style - 1]));
	}

	void LoadSettings()
	{
		auto& s = Settings;
		s.Enabled = cp::Config::GetBool("General", "Enabled", s.Enabled);
		s.RequireRopeDart = cp::Config::GetBool("Aim", "RequireRopeDart", s.RequireRopeDart);
		s.AimKey = cp::Config::GetInt("Keys", "Aim", s.AimKey);
		s.PadAim = strtoul(cp::Config::GetString("Keys", "PadAim", "0x0300").c_str(), nullptr, 0);
		s.Range = cp::Config::GetFloat("Aim", "Range", s.Range);
		s.MaxLength = cp::Config::GetFloat("Aim", "MaxRopeLength", s.MaxLength);
		s.MinLength = cp::Config::GetFloat("Aim", "MinRopeLength", s.MinLength);
		s.BottomAhead = cp::Config::GetFloat("Aim", "BottomAhead", s.BottomAhead);
		s.Layer = cp::Config::GetInt("Aim", "Layer", s.Layer);
		s.LifeSeconds = cp::Config::GetInt("Rope", "LifeSeconds", s.LifeSeconds);
		s.Crosshair = cp::Config::GetBool("Crosshair", "Enabled", s.Crosshair);
		s.CrosshairSize = cp::Config::GetFloat("Crosshair", "Size", s.CrosshairSize);
		s.ThrowStyle = cp::Config::GetInt("Throw", "Style", s.ThrowStyle);
		s.ThrowFlags = cp::Config::GetInt("Throw", "Flags", s.ThrowFlags);
		s.RopeDelayMs = cp::Config::GetInt("Throw", "RopeDelayMs", s.RopeDelayMs);
		s.EndRatio = cp::Config::GetFloat("Throw", "EndRatio", s.EndRatio);
		s.StallMs = cp::Config::GetInt("Throw", "StallMs", s.StallMs);
		s.SourceObject = ParseU64(cp::Config::GetString("Source", "Object", "0x8329D7BBB"), s.SourceObject);
		s.SourceDatafile = ParseU64(cp::Config::GetString("Source", "Datafile", "0x3BDBCBAD1"), s.SourceDatafile);

		for (int i = 0; i < 4; i++)
		{
			char key[16];
			sprintf_s(key, "Sequence%d", i + 1);
			cp::Config::GetString("Throw", key, DefaultSequences[i]);
		}

		LoadSequence();
	}

	// ------------------------------------------------------------------ memory

	template <typename T>
	bool Read(uintptr_t address, T& out)
	{
		if (address < 0x10000)
		{
			return false;
		}

		__try
		{
			out = *reinterpret_cast<const T*>(address);

			return true;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			return false;
		}
	}

	template <typename T>
	T ReadOr(uintptr_t address, T fallback)
	{
		T value;

		return Read(address, value) ? value : fallback;
	}

	bool ReadBytes(uintptr_t address, void* out, size_t size)
	{
		if (address < 0x10000)
		{
			return false;
		}

		__try
		{
			memcpy(out, reinterpret_cast<const void*>(address), size);

			return true;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			return false;
		}
	}

	uint32_t HandleObject(uint32_t container)
	{
		uint32_t object = 0;
		int32_t flags = 0;

		if (!container || !Read(container, object) || !Read(container + 8, flags))
		{
			return 0;
		}

		return object & static_cast<uint32_t>(flags >> 31);
	}

	bool BytesAre(uintptr_t address, const uint8_t* bytes, size_t size)
	{
		__try
		{
			return memcmp(reinterpret_cast<const void*>(address), bytes, size) == 0;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			return false;
		}
	}

	// ------------------------------------------------------------------ engine

	constexpr uintptr_t GetWorldAddr = 0x54D4D0;
	constexpr uintptr_t WorldPlayerAddr = 0x70E810;
	constexpr uintptr_t AddEntityAddr = 0x70E860;
	constexpr uintptr_t RemoveEntityAddr = 0x70E880;
	constexpr uintptr_t GetHumanAddr = 0x13905A0;
	constexpr uintptr_t HandleManagerAddr = 0x4DD5FA0;
	constexpr uintptr_t CreateReferenceAddr = 0xA0BE50;
	constexpr uintptr_t InstantiateAddr = 0x527BA0;
	constexpr uintptr_t PlaceAddr = 0x637B40;
	constexpr uintptr_t PlayerStateAddr = 0x1A7D330;
	constexpr uintptr_t LoadTaskAddr = 0xA2A6C0;
	constexpr uintptr_t FastStreamAddr = 0xA3FB90;
	constexpr uintptr_t LoadArgAddr = 0xA3FBA0;
	constexpr uintptr_t StatechartCompAddr = 0x5220D0;
	constexpr uintptr_t SelectedEquipmentAddr = 0x13AB100;
	constexpr uintptr_t GetComponentAddr = 0x5200C0;
	constexpr uintptr_t ActionComponentClassAddr = 0x278480C;
	constexpr uintptr_t PlayAliasAddr = 0x6625D0;
	constexpr uintptr_t PlayAliasArgAddr = 0x1E5A380;
	constexpr uintptr_t AnimOfAddr = 0x5FC110;
	constexpr uintptr_t TrackRatioAddr = 0x667170;
	constexpr uintptr_t RayCtorAddr = 0x4C6380;
	constexpr uintptr_t RayLayerAddr = 0x620E40;
	constexpr uintptr_t RayCastAddr = 0x630600;
	constexpr uintptr_t RayDtorAddr = 0x4212A0;
	constexpr uintptr_t CameraPositionAddr = 0x2ABE530;
	constexpr uintptr_t CameraRotationAddr = 0x2ABE540;
	constexpr uint32_t SwingRopeVtable = 0x270B3B0;
	constexpr uint32_t HierarchyKind = 0x50;
	constexpr int RopeDartEquipment = 4;
	constexpr int StateRope = 41;
	constexpr int StateBeaming = 9;

	int Fatal(const char* where, EXCEPTION_POINTERS* pointers)
	{
		const EXCEPTION_RECORD* record = pointers ? pointers->ExceptionRecord : nullptr;
		cp::LogError("Exception %08X at %p in %s, closing the game so a held engine lock can't hang it", record ? record->ExceptionCode : 0,
			record ? record->ExceptionAddress : nullptr, where);
		TerminateProcess(GetCurrentProcess(), 0xDEAD);

		return EXCEPTION_EXECUTE_HANDLER;
	}

	uint32_t World()
	{
		__try
		{
			return reinterpret_cast<uint32_t(__cdecl*)()>(GetWorldAddr)();
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			return 0;
		}
	}

	uint32_t Player()
	{
		__try
		{
			uint32_t world = World();

			return world ? reinterpret_cast<uint32_t(__fastcall*)(uint32_t, void*)>(WorldPlayerAddr)(world, nullptr) : 0;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			return 0;
		}
	}

	uint32_t GetHuman(uint32_t entity)
	{
		__try
		{
			return entity ? reinterpret_cast<uint32_t(__cdecl*)(uint32_t)>(GetHumanAddr)(entity) : 0;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			return 0;
		}
	}

	int PlayerState()
	{
		__try
		{
			return reinterpret_cast<int(__cdecl*)()>(PlayerStateAddr)();
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			return -99;
		}
	}

	int SelectedEquipment(uint32_t human)
	{
		if (!human)
		{
			return -1;
		}

		uint32_t a = ReadOr<uint32_t>(human + 0x108, 0);
		uint32_t v3 = a ? ReadOr<uint32_t>(a + 4, 0) : 0;

		if (!v3 || (ReadOr<uint32_t>(v3 + 0x9C, 0) & 7) != 1)
		{
			return -1;
		}

		int equipment = -1;

		__try
		{
			uint32_t component = reinterpret_cast<uint32_t(__fastcall*)(uint32_t, void*)>(StatechartCompAddr)(v3, nullptr);

			if (!component)
			{
				return -1;
			}

			uint32_t handle = *reinterpret_cast<uint32_t*>(component + 0x1C);
			equipment = 0;
			reinterpret_cast<int(__fastcall*)(uint32_t*, void*, int*)>(SelectedEquipmentAddr)(&handle, nullptr, &equipment);
		}
		__except (Fatal("selected equipment", GetExceptionInformation()))
		{
		}

		return equipment;
	}

	uint32_t CreateReference(uint64_t id)
	{
		using Func = uint32_t(__thiscall*)(void*, uint32_t, uint32_t, void*);

		__try
		{
			return reinterpret_cast<Func>(CreateReferenceAddr)(reinterpret_cast<void*>(HandleManagerAddr), static_cast<uint32_t>(id), static_cast<uint32_t>(id >> 32), nullptr);
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			return 0;
		}
	}

	bool AskLoad(uint64_t id, uint32_t* slot)
	{
		__try
		{
			int stream = reinterpret_cast<int(__cdecl*)()>(FastStreamAddr)();
			int arg = reinterpret_cast<int(__cdecl*)()>(LoadArgAddr)();
			reinterpret_cast<char(__cdecl*)(int, int, int, uint64_t, int, int, int, int, int, char)>(LoadTaskAddr)(0, stream, arg, id, static_cast<int>(reinterpret_cast<uintptr_t>(slot)), 0, 0, 0, 0, 0);

			return true;
		}
		__except (Fatal("datafile load", GetExceptionInformation()))
		{
			return false;
		}
	}

	uint32_t Instantiate(uint32_t source)
	{
		uint32_t copy = 0;

		__try
		{
			reinterpret_cast<int(__fastcall*)(uint32_t, void*, uint32_t*)>(InstantiateAddr)(source, nullptr, &copy);
		}
		__except (Fatal("instantiate", GetExceptionInformation()))
		{
			return 0;
		}

		return copy;
	}

	bool AddEntity(uint32_t entity)
	{
		__try
		{
			uint32_t world = World();

			if (!world)
			{
				return false;
			}

			reinterpret_cast<void(__fastcall*)(uint32_t, void*, uint32_t)>(AddEntityAddr)(world, nullptr, entity);

			return true;
		}
		__except (Fatal("AddEntity", GetExceptionInformation()))
		{
			return false;
		}
	}

	bool RemoveEntity(uint32_t entity)
	{
		__try
		{
			uint32_t world = World();

			if (!world)
			{
				return false;
			}

			reinterpret_cast<void(__fastcall*)(uint32_t, void*, uint32_t)>(RemoveEntityAddr)(world, nullptr, entity);

			return true;
		}
		__except (Fatal("RemoveEntity", GetExceptionInformation()))
		{
			return false;
		}
	}

	bool Place(uint32_t entity, const float matrix[16])
	{
		__try
		{
			memcpy(reinterpret_cast<void*>(entity + 0x10), matrix, 64);
			reinterpret_cast<void(__fastcall*)(uint32_t, void*, uint32_t)>(PlaceAddr)(entity, nullptr, entity + 0x10);

			return true;
		}
		__except (Fatal("place", GetExceptionInformation()))
		{
			return false;
		}
	}

	bool EntityMatrix(uint32_t entity, float matrix[16])
	{
		return entity && ReadBytes(entity + 0x10, matrix, 64);
	}

	uint32_t SwingComponent(uint32_t entity)
	{
		uint32_t components = 0;
		uint16_t count = 0;

		if (!Read(entity + 0x60, components) || !Read(entity + 0x66, count) || !components || count > 256)
		{
			return 0;
		}

		for (uint16_t i = 0; i < count; i++)
		{
			uint32_t component = ReadOr<uint32_t>(components + 4u * i, 0);

			if (component && ReadOr<uint32_t>(component, 0) == SwingRopeVtable)
			{
				return component;
			}
		}

		return 0;
	}

	// ------------------------------------------------------------------ state (game thread, inside the tick)

	volatile uint32_t PlayerHuman = 0;
	volatile DWORD LastResolve = 0;
	volatile LONG InTick = 0;

	uint32_t SourceReference = 0;
	uint32_t DatafileReference = 0;
	bool LoadAsked = false;

	uint32_t Rope = 0;
	uint32_t RopeSource = 0;
	uint32_t RopePlayer = 0;
	DWORD RopeAt = 0;

	bool Aiming = false;
	volatile LONG CrosshairState = 0;
	volatile DWORD CrosshairTick = 0;

	// The rope to copy: the loaded source object, its datafile load asked for once while it is missing
	uint32_t Source()
	{
		if (!SourceReference)
		{
			SourceReference = CreateReference(Settings.SourceObject);
		}

		uint32_t object = HandleObject(SourceReference);

		if (object || !Settings.SourceDatafile)
		{
			return object;
		}

		if (!DatafileReference)
		{
			DatafileReference = CreateReference(Settings.SourceDatafile);
		}

		if (!LoadAsked && DatafileReference && !HandleObject(DatafileReference))
		{
			LoadAsked = true;
			bool queued = AskLoad(Settings.SourceDatafile, &DatafileReference);
			cp::Log("Rope %llX not loaded, datafile %llX load %s", Settings.SourceObject, Settings.SourceDatafile, queued ? "queued" : "failed");
		}

		return 0;
	}

	void RemoveRope(const char* why)
	{
		if (!Rope)
		{
			return;
		}

		bool removed = RemoveEntity(Rope);
		cp::Log("Rope %08X removed (%s)%s", Rope, why, removed ? "" : ", failed");
		Rope = 0;
		RopeSource = 0;
		RopePlayer = 0;
	}

	// ------------------------------------------------------------------ aim

	bool CameraRay(float from[3], float direction[3])
	{
		float position[4] = {}, q[4] = {};

		if (!ReadBytes(CameraPositionAddr, position, 16) || !ReadBytes(CameraRotationAddr, q, 16))
		{
			return false;
		}

		float length = sqrtf(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);

		if (length < 0.5f || length > 1.5f)
		{
			return false;
		}

		float x = q[0] / length, y = q[1] / length, z = q[2] / length, w = q[3] / length;
		const float rows[3][3] =
		{
			{ 1 - 2 * (y * y + z * z), 2 * (x * y + w * z), 2 * (x * z - w * y) },
			{ 2 * (x * y - w * z), 1 - 2 * (x * x + z * z), 2 * (y * z + w * x) },
			{ 2 * (x * z + w * y), 2 * (y * z - w * x), 1 - 2 * (x * x + y * y) },
		};

		float player[16] = {};

		if (!EntityMatrix(Player(), player))
		{
			return false;
		}

		float toPlayer[3] = { player[12] - position[0], player[13] - position[1], player[14] + 1.2f - position[2] };
		float toLength = sqrtf(toPlayer[0] * toPlayer[0] + toPlayer[1] * toPlayer[1] + toPlayer[2] * toPlayer[2]);

		if (toLength < 1e-3f)
		{
			return false;
		}

		// The axis (+-X, +-Y, +-Z of the rotation) closest to the camera -> Edward direction looks forward
		int best = 0;
		float bestDot = -2.0f;

		for (int axis = 0; axis < 6; axis++)
		{
			float sign = (axis & 1) ? -1.0f : 1.0f;
			const float* row = rows[axis >> 1];
			float dot = sign * (row[0] * toPlayer[0] + row[1] * toPlayer[1] + row[2] * toPlayer[2]) / toLength;

			if (dot > bestDot)
			{
				bestDot = dot;
				best = axis;
			}
		}

		float sign = (best & 1) ? -1.0f : 1.0f;

		for (int i = 0; i < 3; i++)
		{
			from[i] = position[i];
			direction[i] = sign * rows[best >> 1][i];
		}

		return true;
	}

	bool CastStatic(const float from[3], const float to[3], float hit[3], float normal[3], int* type)
	{
		alignas(16) uint8_t ray[0xD0];
		alignas(16) float start[4] = { from[0], from[1], from[2], 0 };
		alignas(16) float end[4] = { to[0], to[1], to[2], 0 };
		uint32_t world = World();

		if (!world)
		{
			return false;
		}

		bool found = false, built = false;

		__try
		{
			reinterpret_cast<void(__fastcall*)(void*, void*)>(RayCtorAddr)(ray, nullptr);
			built = true;
			reinterpret_cast<void(__fastcall*)(void*, void*, int, int)>(RayLayerAddr)(ray, nullptr, Settings.Layer, 0);
			bool hitAny = reinterpret_cast<bool(__fastcall*)(void*, void*, uint32_t, float*, float*, int, int)>(RayCastAddr)(ray, nullptr, world, start, end, 0, 0);
			uint32_t hits = *reinterpret_cast<uint32_t*>(ray + 8);

			if (hitAny && hits && *reinterpret_cast<uint16_t*>(ray + 0xE))
			{
				memcpy(hit, reinterpret_cast<void*>(hits), 12);
				memcpy(normal, reinterpret_cast<void*>(hits + 0x10), 12);
				*type = *reinterpret_cast<int*>(hits + 0x28);
				found = true;
			}
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			found = false;
		}

		if (built)
		{
			__try
			{
				reinterpret_cast<void(__fastcall*)(void*, void*)>(RayDtorAddr)(ray, nullptr);
			}
			__except (EXCEPTION_EXECUTE_HANDLER)
			{
			}
		}

		return found;
	}

	bool AimPoint(float hit[3], float normal[3], int* type)
	{
		float from[3], direction[3];

		if (!CameraRay(from, direction))
		{
			return false;
		}

		float to[3] = { from[0] + direction[0] * Settings.Range, from[1] + direction[1] * Settings.Range, from[2] + direction[2] * Settings.Range };

		return CastStatic(from, to, hit, normal, type);
	}

	// The rope a shot at this hit makes, the same rules for the shot and the crosshair. False with the reason when none.
	bool PlanRope(const float hit[3], const float normal[3], int type, float bottom[3], float* forwardX, float* forwardY, float top[3], char* why, size_t whySize)
	{
		if (type == 1)
		{
			sprintf_s(why, whySize, "the hit is ground");

			return false;
		}

		float player[16] = {};

		if (!EntityMatrix(Player(), player))
		{
			sprintf_s(why, whySize, "no player");

			return false;
		}

		// Top 5 cm out of the surface, bottom just ahead of Edward at his feet, facing the anchor
		for (int i = 0; i < 3; i++)
		{
			top[i] = hit[i] + normal[i] * 0.05f;
		}

		float fx = top[0] - player[12], fy = top[1] - player[13];
		float length = sqrtf(fx * fx + fy * fy);

		if (length < 0.3f)
		{
			fx = player[4];
			fy = player[5];
			length = sqrtf(fx * fx + fy * fy);
		}

		if (length < 1e-3f)
		{
			sprintf_s(why, whySize, "no direction");

			return false;
		}

		fx /= length;
		fy /= length;

		if (top[2] < player[14] + 1.0f)
		{
			sprintf_s(why, whySize, "the anchor is %.2f m above Edward, too low", top[2] - player[14]);

			return false;
		}

		bottom[0] = player[12] + fx * Settings.BottomAhead;
		bottom[1] = player[13] + fy * Settings.BottomAhead;
		bottom[2] = player[14];
		float dx = top[0] - bottom[0], dy = top[1] - bottom[1], dz = top[2] - bottom[2];
		float ropeLength = sqrtf(dx * dx + dy * dy + dz * dz);

		if (ropeLength > Settings.MaxLength)
		{
			sprintf_s(why, whySize, "the rope would be %.1f m (max %.0f)", ropeLength, Settings.MaxLength);

			return false;
		}

		if (ropeLength < Settings.MinLength)
		{
			sprintf_s(why, whySize, "the rope would be %.1f m (min %.1f)", ropeLength, Settings.MinLength);

			return false;
		}

		*forwardX = fx;
		*forwardY = fy;

		return true;
	}

	// A rope copy: bottom (the entity origin) at bottom, row 1 along (fx, fy), top (RelativeRopeStartPosition) at top
	bool BuildRope(const float bottom[3], float fx, float fy, const float top[3])
	{
		uint32_t source = Source();

		if (!source || !SwingComponent(source))
		{
			cp::LogWarning("Rope template not loaded yet, no rope");

			return false;
		}

		uint32_t copy = Instantiate(source);

		if (!copy)
		{
			cp::LogWarning("Rope copy failed");

			return false;
		}

		uint32_t hierarchy = ReadOr<uint32_t>(copy + 8, 0);

		if (hierarchy)
		{
			__try
			{
				*reinterpret_cast<uint32_t*>(hierarchy + HierarchyKind) = 0;
			}
			__except (EXCEPTION_EXECUTE_HANDLER)
			{
			}
		}

		const float x[3] = { fy, -fx, 0 }, y[3] = { fx, fy, 0 };
		float matrix[16] = { x[0], x[1], 0, 0, y[0], y[1], 0, 0, 0, 0, 1, 0, bottom[0], bottom[1], bottom[2], 1 };
		uint32_t component = SwingComponent(copy);
		const float d[3] = { top[0] - bottom[0], top[1] - bottom[1], top[2] - bottom[2] };
		// World -> rope local (the rows are orthonormal)
		const float start[4] = { d[0] * x[0] + d[1] * x[1], d[0] * y[0] + d[1] * y[1], d[2], 0 };

		__try
		{
			if (component)
			{
				memcpy(reinterpret_cast<void*>(component + 0xF0), start, 16);
			}
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
		}

		if (!Place(copy, matrix) || !AddEntity(copy))
		{
			cp::LogWarning("Rope %08X not added to the world", copy);

			return false;
		}

		Rope = copy;
		RopeSource = source;
		RopePlayer = Player();
		RopeAt = GetTickCount();
		cp::Log("Rope %08X, %.1f m", copy, sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]));

		return true;
	}

	// ------------------------------------------------------------------ throw animation

	float PendingHit[3], PendingNormal[3];
	int PendingType = 0;
	DWORD PendingAt = 0;
	bool Pending = false;

	int SequenceNext = MaxSteps;
	DWORD SequenceStart = 0;
	DWORD StepAt = 0;
	DWORD ProgressMoved = 0;
	float LastProgress = -1.0f;

	void PlayAlias(uint32_t alias)
	{
		uint32_t player = Player();

		__try
		{
			uint32_t component = reinterpret_cast<uint32_t(__fastcall*)(uint32_t, void*, uint32_t)>(GetComponentAddr)(player, nullptr, *reinterpret_cast<uint32_t*>(ActionComponentClassAddr));

			if (component)
			{
				reinterpret_cast<int(__fastcall*)(uint32_t, void*, uint32_t, int, int, int, int)>(PlayAliasAddr)(component, nullptr, alias, Settings.ThrowFlags, 0,
					*reinterpret_cast<uint16_t*>(PlayAliasArgAddr), 3);
			}
		}
		__except (Fatal("throw animation", GetExceptionInformation()))
		{
		}
	}

	bool StartThrow()
	{
		int state = PlayerState();

		if (state == StateRope || state == StateBeaming || !SequenceCount)
		{
			return false;
		}

		SequenceStart = GetTickCount();
		SequenceNext = 0;

		return true;
	}

	float ClipProgress()
	{
		float ratio = -1.0f;

		__try
		{
			uint32_t human = PlayerHuman;
			uint32_t a = human ? *reinterpret_cast<uint32_t*>(human + 0x108) : 0;
			uint32_t anim = a ? reinterpret_cast<uint32_t(__fastcall*)(uint32_t, void*)>(AnimOfAddr)(a, nullptr) : 0;

			if (anim)
			{
				ratio = static_cast<float>(reinterpret_cast<double(__fastcall*)(uint32_t, void*, int, int)>(TrackRatioAddr)(anim, nullptr, 0, 0));
			}
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			ratio = -2.0f;
		}

		return ratio;
	}

	void TickThrow()
	{
		if (SequenceNext >= SequenceCount || !SequenceStart)
		{
			return;
		}

		DWORD now = GetTickCount();

		if (SequenceNext > 0 && SequenceMs[SequenceNext] < 0)
		{
			float progress = ClipProgress();

			if (progress != LastProgress)
			{
				ProgressMoved = now;
			}

			bool ended = progress >= Settings.EndRatio;
			bool stalled = now - ProgressMoved >= static_cast<DWORD>(Settings.StallMs) && now - StepAt >= 150;
			bool late = now - StepAt >= 3000;
			LastProgress = progress;

			if (!ended && !stalled && !late)
			{
				return;
			}
		}
		else if (static_cast<int>(now - (SequenceStart + static_cast<DWORD>(SequenceMs[SequenceNext] < 0 ? 0 : SequenceMs[SequenceNext]))) < 0)
		{
			return;
		}

		int state = PlayerState();

		if (SequenceNext > 0 && (state == StateRope || state == StateBeaming))
		{
			SequenceNext = SequenceCount;

			return;
		}

		PlayAlias(SequenceAlias[SequenceNext++]);
		StepAt = ProgressMoved = now;
		LastProgress = -1.0f;
	}

	// ------------------------------------------------------------------ fire

	bool RopeDartSelected()
	{
		return !Settings.RequireRopeDart || SelectedEquipment(PlayerHuman) == RopeDartEquipment;
	}

	void Fire()
	{
		if (!RopeDartSelected())
		{
			return;
		}

		float hit[3], normal[3], bottom[3], top[3], fx, fy;
		int type = 0;
		char why[96];

		if (!AimPoint(hit, normal, &type))
		{
			cp::Log("Nothing to attach to, no rope");

			return;
		}

		if (!PlanRope(hit, normal, type, bottom, &fx, &fy, top, why, sizeof(why)))
		{
			cp::Log("No rope: %s", why);

			return;
		}

		// The rope appears when the dart would land, planned again then (Edward may have moved)
		if (StartThrow())
		{
			memcpy(PendingHit, hit, sizeof(hit));
			memcpy(PendingNormal, normal, sizeof(normal));
			PendingType = type;
			PendingAt = GetTickCount() + static_cast<DWORD>(Settings.RopeDelayMs);
			Pending = true;

			return;
		}

		RemoveRope("replaced");
		BuildRope(bottom, fx, fy, top);
	}

	void TickPending()
	{
		if (!Pending || static_cast<int>(GetTickCount() - PendingAt) < 0)
		{
			return;
		}

		Pending = false;
		float bottom[3], top[3], fx, fy;
		char why[96];

		if (!PlanRope(PendingHit, PendingNormal, PendingType, bottom, &fx, &fy, top, why, sizeof(why)))
		{
			cp::Log("No rope after the throw: %s", why);

			return;
		}

		RemoveRope("replaced");
		BuildRope(bottom, fx, fy, top);
	}

	void TickRope()
	{
		if (!Rope)
		{
			return;
		}

		// The copy shares sub-objects with its source and goes before it. A new player (a memory exit, a reload) means the
		// world may be going away: the world owns the removal then, the rope is forgotten (removing it there crashed).
		if (Player() != RopePlayer)
		{
			cp::Log("Rope %08X left to the world (player changed)", Rope);
			Rope = 0;
			RopeSource = 0;
			RopePlayer = 0;

			return;
		}

		if (HandleObject(SourceReference) != RopeSource)
		{
			RemoveRope("source unloaded");

			return;
		}

		if (Settings.LifeSeconds > 0 && GetTickCount() - RopeAt > static_cast<DWORD>(Settings.LifeSeconds) * 1000)
		{
			RemoveRope("lifetime");
		}
	}

	// ------------------------------------------------------------------ input

	struct PadState
	{
		DWORD Packet;
		WORD Buttons;
		BYTE LeftTrigger, RightTrigger;
		SHORT LX, LY, RX, RY;
	};

	using XInputGetStateFunc = DWORD(WINAPI*)(DWORD, PadState*);
	XInputGetStateFunc XInputGetState = nullptr;
	DWORD XInputTried = 0;

	// Every bit of mask held on any pad; triggers past 30/255 are 0x10000 (LT) and 0x20000 (RT)
	bool PadHeld(uint32_t mask)
	{
		if (!mask)
		{
			return false;
		}

		if (!XInputGetState)
		{
			if (GetTickCount() - XInputTried < 2000)
			{
				return false;
			}

			XInputTried = GetTickCount();

			for (const char* name : { "xinput1_3.dll", "xinput1_4.dll", "xinput9_1_0.dll" })
			{
				HMODULE module = GetModuleHandleA(name);

				if (module && (XInputGetState = reinterpret_cast<XInputGetStateFunc>(GetProcAddress(module, "XInputGetState"))) != nullptr)
				{
					break;
				}
			}

			if (!XInputGetState)
			{
				return false;
			}
		}

		for (DWORD i = 0; i < 4; i++)
		{
			PadState state = {};

			if (XInputGetState(i, &state) != ERROR_SUCCESS)
			{
				continue;
			}

			uint32_t held = state.Buttons;

			if (state.LeftTrigger > 30)
			{
				held |= 0x10000;
			}

			if (state.RightTrigger > 30)
			{
				held |= 0x20000;
			}

			if ((held & mask) == mask)
			{
				return true;
			}
		}

		return false;
	}

	bool GameFocused()
	{
		HWND window = GetForegroundWindow();
		DWORD pid = 0;

		if (window)
		{
			GetWindowThreadProcessId(window, &pid);
		}

		return pid == GetCurrentProcessId();
	}

	bool AimHeld()
	{
		if (cp::Gui::IsOpen() || !GameFocused())
		{
			return false;
		}

		bool modifier = ((GetAsyncKeyState(VK_CONTROL) | GetAsyncKeyState(VK_MENU) | GetAsyncKeyState(VK_SHIFT)) & 0x8000) != 0;
		bool key = Settings.AimKey && !modifier && (GetAsyncKeyState(Settings.AimKey) & 0x8000);

		return key || PadHeld(Settings.PadAim);
	}

	// ------------------------------------------------------------------ tick

	void Tick()
	{
		DWORD now = GetTickCount();

		// Held = aiming, released = fire
		bool held = AimHeld();

		if (!held && Aiming)
		{
			Fire();
		}

		Aiming = held;

		TickThrow();
		TickPending();

		// Crosshair: 1 = rope dart selected, no rope from here; 2 = a shot now makes a rope. Ten checks a second.
		static DWORD lastCrosshair = 0;

		if (now - lastCrosshair >= 100)
		{
			lastCrosshair = now;
			LONG state = 0;

			if (Settings.Crosshair && RopeDartSelected())
			{
				state = 1;
				float hit[3], normal[3], bottom[3], top[3], fx, fy;
				int type;
				char why[96];

				if (AimPoint(hit, normal, &type) && PlanRope(hit, normal, type, bottom, &fx, &fy, top, why, sizeof(why)))
				{
					state = 2;
				}
			}

			CrosshairState = state;
		}

		CrosshairTick = now;
		TickRope();
	}

	void __cdecl Pump(uint32_t human)
	{
		if (!Settings.Enabled)
		{
			return;
		}

		DWORD now = GetTickCount();

		// Only inside the player's own Human update (it runs on several threads)
		if (human != PlayerHuman)
		{
			if (now - LastResolve < 250)
			{
				return;
			}

			LastResolve = now;
			PlayerHuman = GetHuman(Player());

			if (human != PlayerHuman)
			{
				return;
			}
		}

		if (InterlockedCompareExchange(&InTick, 1, 0) != 0)
		{
			return;
		}

		__try
		{
			Tick();
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			cp::LogError("Exception %08X in the tick", GetExceptionCode());
		}

		InterlockedExchange(&InTick, 0);
	}

	// ------------------------------------------------------------------ crosshair

	// Only while the player updates (in the world, not paused or loading) with the rope dart selected
	void __cdecl RenderOverlay(void*)
	{
		DWORD now = GetTickCount();
		LONG state = CrosshairState;

		if (!Settings.Enabled || !Settings.Crosshair || state <= 0 || now - CrosshairTick > 300)
		{
			return;
		}

		ImVec2 size = ImGui::GetIO().DisplaySize;
		ImDrawList* list = ImGui::GetForegroundDrawList();
		ImVec2 center(size.x * 0.5f, size.y * 0.5f);
		float radius = size.y * 0.011f * Settings.CrosshairSize;
		float thickness = size.y > 1200 ? 2.0f : 1.5f;
		ImU32 shadow = IM_COL32(0, 0, 0, 110);

		if (state == 2)
		{
			// A shot here makes a rope: a gold ring with a dot, slowly pulsing
			float pulse = 0.5f + 0.5f * sinf(now * 0.008f);
			ImU32 color = IM_COL32(255, 214, 90, 235);
			ImU32 glow = IM_COL32(255, 214, 90, static_cast<int>(50 + 60 * pulse));
			list->AddCircle(center, radius * 1.15f + 1, shadow, 32, thickness + 1.5f);
			list->AddCircle(center, radius * (1.35f + 0.25f * pulse), glow, 32, thickness);
			list->AddCircle(center, radius * 1.15f, color, 32, thickness);
			list->AddCircleFilled(center, radius * 0.28f, color, 16);
		}
		else
		{
			// Nothing to swing from here: a small dim cross
			ImU32 color = IM_COL32(230, 230, 230, 120);
			float gap = radius * 0.35f, length = radius * 0.9f;
			const ImVec2 lines[4][2] =
			{
				{ { center.x - length, center.y }, { center.x - gap, center.y } },
				{ { center.x + gap, center.y }, { center.x + length, center.y } },
				{ { center.x, center.y - length }, { center.x, center.y - gap } },
				{ { center.x, center.y + gap }, { center.x, center.y + length } },
			};

			for (auto& line : lines)
			{
				list->AddLine(line[0], line[1], shadow, thickness + 1.5f);
			}

			for (auto& line : lines)
			{
				list->AddLine(line[0], line[1], color, thickness);
			}
		}
	}

	// ------------------------------------------------------------------ panel

	void Checkbox(const char* label, const char* section, const char* key, bool* value)
	{
		if (ImGui::Checkbox(label, value))
		{
			cp::Config::SetBool(section, key, *value);
		}
	}

	void FloatDrag(const char* label, const char* section, const char* key, float* value, float speed, float min, float max, const char* format = "%.2f")
	{
		ImGui::SetNextItemWidth(150.0f);
		ImGui::DragFloat(label, value, speed, min, max, format, ImGuiSliderFlags_AlwaysClamp);

		if (ImGui::IsItemDeactivatedAfterEdit())
		{
			cp::Config::SetFloat(section, key, *value);
		}
	}

	void IntDrag(const char* label, const char* section, const char* key, int* value, int min, int max, const char* format = "%d")
	{
		ImGui::SetNextItemWidth(150.0f);
		ImGui::DragInt(label, value, 1.0f, min, max, format, ImGuiSliderFlags_AlwaysClamp);

		if (ImGui::IsItemDeactivatedAfterEdit())
		{
			cp::Config::SetInt(section, key, *value);
		}
	}

	void HexInput(const char* label, const char* section, const char* key, uint32_t* value)
	{
		ImGui::SetNextItemWidth(150.0f);

		if (ImGui::InputScalar(label, ImGuiDataType_U32, value, nullptr, nullptr, "%X", ImGuiInputTextFlags_CharsHexadecimal))
		{
			char text[16];
			sprintf_s(text, "0x%X", *value);
			cp::Config::SetString(section, key, text);
		}
	}

	void __cdecl RenderPanel(void*)
	{
		auto& s = Settings;
		Checkbox("Enabled", "General", "Enabled", &s.Enabled);
		ImGui::TextDisabled("Hold the aim key with the rope dart selected, look at a beam or wall, release to throw.");

		ImGui::SeparatorText("Aim");
		HexInput("Aim key", "Keys", "Aim", reinterpret_cast<uint32_t*>(&s.AimKey));
		cp::Gui::HelpMarker("Windows virtual key code, held = aim, released = throw. 47 = G. Not with Ctrl, Alt or Shift held.");
		HexInput("Controller aim", "Keys", "PadAim", &s.PadAim);
		cp::Gui::HelpMarker("XInput button mask, every button held. D-pad up 1, down 2, left 4, right 8, Back 20, L3 40, R3 80, LB 100, RB 200, A 1000, B 2000, X 4000, Y 8000, LT 10000, RT 20000. 300 = LB+RB, 0 = none.");
		Checkbox("Rope dart must be selected", "Aim", "RequireRopeDart", &s.RequireRopeDart);
		FloatDrag("Reach", "Aim", "Range", &s.Range, 0.5f, 5.0f, 100.0f, "%.0f m");
		FloatDrag("Longest rope", "Aim", "MaxRopeLength", &s.MaxLength, 0.5f, 2.0f, 60.0f, "%.1f m");
		FloatDrag("Shortest rope", "Aim", "MinRopeLength", &s.MinLength, 0.1f, 0.5f, 10.0f, "%.1f m");
		FloatDrag("Rope bottom ahead", "Aim", "BottomAhead", &s.BottomAhead, 0.01f, 0.0f, 0.6f, "%.2f m");
		cp::Gui::HelpMarker("The game lets Edward grab a rope within 0.6 m of its bottom.");
		IntDrag("Rope lifetime", "Rope", "LifeSeconds", &s.LifeSeconds, 0, 3600, s.LifeSeconds ? "%d s" : "forever");

		ImGui::SeparatorText("Throw");
		static const char* const styles[] = { "Throw, pull back at 450 ms", "Missed throw clip", "Throw, pull, stand (timed)", "Throw, pull, stand (follows the clips)" };
		int style = (s.ThrowStyle < 1 || s.ThrowStyle > 4 ? 4 : s.ThrowStyle) - 1;
		ImGui::SetNextItemWidth(260.0f);

		if (ImGui::Combo("Animation", &style, styles, 4))
		{
			s.ThrowStyle = style + 1;
			cp::Config::SetInt("Throw", "Style", s.ThrowStyle);
			LoadSequence();
		}

		IntDrag("Rope appears after", "Throw", "RopeDelayMs", &s.RopeDelayMs, 0, 2000, "%d ms");

		ImGui::SeparatorText("Crosshair");
		Checkbox("Show crosshair", "Crosshair", "Enabled", &s.Crosshair);
		cp::Gui::HelpMarker("While the rope dart is selected: a gold ring = a throw here makes a rope, a dim cross = no rope from here.");
		FloatDrag("Size", "Crosshair", "Size", &s.CrosshairSize, 0.01f, 0.3f, 4.0f);

		ImGui::SeparatorText("Status");
		ImGui::Text("Rope template %s, rope %s", HandleObject(SourceReference) ? "loaded" : "not loaded yet", Rope ? "out" : "-");
	}
}

bool ModuleLoad()
{
	LoadSettings();

	// Prologues of the engine functions called (AC4BFSP.exe)
	static const struct
	{
		uintptr_t Address;
		uint8_t Bytes[8];
	} checks[] =
	{
		{ InstantiateAddr, { 0x55, 0x8B, 0xEC, 0x56, 0x6A, 0x01, 0x6A, 0x00 } },
		{ PlaceAddr, { 0x55, 0x8B, 0xEC, 0x8B, 0x41, 0x08, 0x85, 0xC0 } },
		{ AddEntityAddr, { 0x55, 0x8B, 0xEC, 0x8B, 0x45, 0x08, 0x6A, 0x00 } },
		{ RayCastAddr, { 0x53, 0x8B, 0xDC, 0x83, 0xEC, 0x08, 0x83, 0xE4 } },
		{ PlayAliasAddr, { 0x55, 0x8B, 0xEC, 0x8B, 0x41, 0x08, 0x3B, 0x05 } },
		{ SelectedEquipmentAddr, { 0x55, 0x8B, 0xEC, 0x8B, 0x01, 0x85, 0xC0, 0x74 } },
		{ LoadTaskAddr, { 0x55, 0x8B, 0xEC, 0x8B, 0x45, 0x30, 0x8B, 0x4D } },
	};

	for (auto& check : checks)
	{
		// The Combat module hooks the animation play function with a 6 byte jump, the rest must still be the game's
		bool hooked = check.Address == PlayAliasAddr && ReadOr<uint8_t>(PlayAliasAddr, 0) == 0xE9 && BytesAre(PlayAliasAddr + 6, check.Bytes + 6, 2);

		if (!hooked && !BytesAre(check.Address, check.Bytes, sizeof(check.Bytes)))
		{
			cp::LogError("Game code at %08X differs, not installed", static_cast<unsigned>(check.Address));

			return false;
		}
	}

	if (!cp::HumanUpdate::Add(Pump))
	{
		return false;
	}

	cp::Gui::AddPanel("Rope dart", RenderPanel);
	cp::Gui::AddOverlay(RenderOverlay);
	cp::Log("Installed");

	return true;
}
