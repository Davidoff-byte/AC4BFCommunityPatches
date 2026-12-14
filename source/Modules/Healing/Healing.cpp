// Healing for a playthrough without health regeneration: rum flasks (drink key, HUD, refills at rum barrels, taverns and the
// ship's wheel), tavern drinks and campfires. Ported from the AC4Healing ASI. Every engine call runs on the game thread,
// from the Human update; the drink key only queues a drink.
//
// Rum: a few flasks (Flasks). The drink key heals Heal of max health, plays Edward's swig from the SQ11_M20 white room
// scene (DrinkBRK) on the upper body only, so he can keep walking, with the scene's bottle in his right hand. Until that
// scene block is loaded (15 s after the player is first seen) the full body heal animation from Human_ActionKit plays
// instead. Refills: the drink key next to rum barrels or crates, a tavern drink, taking the helm of a ship (WheelRefill,
// once per WheelCooldown) and optionally cargo rum (CargoPerFlask).
// Campfire: standing within Radius of a campfire prop heals HealPerSecond of max health, DelayAfterHit seconds after the
// last hit. Campfire and rum barrel props are matched by their Visual mesh id, data\Healing\Props.txt.

#include <CommunityPatches/Module.h>
#include <Windows.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

CP_MODULE("Healing", "1.0.0", CP_CATEGORY_OTHER, "Rum flasks with a drink key and HUD, tavern drinks and campfires heal the player")

namespace
{
	// ------------------------------------------------------------------ settings

	struct
	{
		bool Enabled = true;
		bool LogHeals = false;
		bool Tavern = true;
		float TavernHeal = 1.0f;
		bool Campfire = true;
		float CampfireRadius = 5.0f;
		float CampfirePerSec = 0.04f;
		float CampfireCombatDelay = 6.0f;
		uint32_t PadDrink = 0x0002;
		int FlaskMax = 3;
		int CargoPerFlask = 0;
		float RumHeal = 0.5f;
		float RumCooldown = 3.0f;
		bool RumProps = true;
		float RumPropRadius = 3.0f;
		bool WheelRefill = true;
		float WheelCooldown = 300.0f;
		float WheelRadius = 25.0f;
		bool DrinkAnim = true;
		bool AnimMoveCancel = true;
		float AnimSeconds = 1.6f;
		uint32_t DrinkAlias = 0x8176F2F4;
		bool Bottle = true;
		uint32_t BottleBone = 0x3FB256E5;
		uint64_t BottleScene = 0x8E3CEE2F3ull;
		uint64_t BottlePrefer = 0x797BCB4C3ull;
		uint64_t BottleEntity = 0x1000E7431ull;
		bool SceneMoves = true;
		bool SceneUpper = true;
		float SceneSpeed = 1.57f;
		float SceneSeconds = 3.1f;
		uint32_t SceneAlias = 0x5265A179;
		uint32_t UpperRef = 0x875FB862;
		uint64_t SceneBlock = 0x8C7F3D31Aull;
		uint64_t SceneLoad = 0x32E21F7Full;
		float HurtAmount = 0.25f;
		bool Hud = true;
		float HudX = 0.123f;
		float HudY = 0.122f;
		float HudScale = 0.9f;
		float HudFadeAfter = 0.0f;
	} Settings;

	uint64_t GetHex(const char* section, const char* key, uint64_t defaultValue)
	{
		char text[32];
		sprintf_s(text, "0x%llX", static_cast<unsigned long long>(defaultValue));

		return _strtoui64(cp::Config::GetString(section, key, text).c_str(), nullptr, 0);
	}

	void LoadSettings()
	{
		auto& s = Settings;
		s.Enabled = cp::Config::GetBool("General", "Enabled", true);
		s.LogHeals = cp::Config::GetBool("General", "LogHeals", false);
		s.Tavern = cp::Config::GetBool("Tavern", "Enabled", true);
		s.TavernHeal = cp::Config::GetFloat("Tavern", "Heal", 1.0f);
		s.Campfire = cp::Config::GetBool("Campfire", "Enabled", true);
		s.CampfireRadius = cp::Config::GetFloat("Campfire", "Radius", 5.0f);
		s.CampfirePerSec = cp::Config::GetFloat("Campfire", "HealPerSecond", 0.04f);
		s.CampfireCombatDelay = cp::Config::GetFloat("Campfire", "DelayAfterHit", 6.0f);
		s.PadDrink = static_cast<uint32_t>(GetHex("Rum", "PadDrink", 0x0002));
		s.FlaskMax = cp::Config::GetInt("Rum", "Flasks", 3);
		s.CargoPerFlask = cp::Config::GetInt("Rum", "CargoPerFlask", 0);
		s.RumHeal = cp::Config::GetFloat("Rum", "Heal", 0.5f);
		s.RumCooldown = cp::Config::GetFloat("Rum", "Cooldown", 3.0f);
		s.RumProps = cp::Config::GetBool("Rum", "BarrelsRefill", true);
		s.RumPropRadius = cp::Config::GetFloat("Rum", "BarrelRadius", 3.0f);
		s.WheelRefill = cp::Config::GetBool("Rum", "WheelRefill", true);
		s.WheelCooldown = cp::Config::GetFloat("Rum", "WheelCooldown", 300.0f);
		s.WheelRadius = cp::Config::GetFloat("Rum", "WheelRadius", 25.0f);
		s.DrinkAnim = cp::Config::GetBool("Rum", "Animation", true);
		s.AnimMoveCancel = cp::Config::GetBool("Rum", "AnimMoveCancel", true);
		s.AnimSeconds = cp::Config::GetFloat("Rum", "AnimSeconds", 1.6f);
		s.DrinkAlias = static_cast<uint32_t>(GetHex("Rum", "AnimAlias", 0x8176F2F4));
		s.Bottle = cp::Config::GetBool("Rum", "Bottle", true);
		s.BottleBone = static_cast<uint32_t>(GetHex("Rum", "BottleBone", 0x3FB256E5));
		s.BottleScene = GetHex("Rum", "BottleScene", 0x8E3CEE2F3ull);
		s.BottlePrefer = GetHex("Rum", "BottlePrefer", 0x797BCB4C3ull);
		s.BottleEntity = GetHex("Rum", "BottleEntity", 0x1000E7431ull);
		s.SceneMoves = cp::Config::GetBool("Rum", "SceneMoves", true);
		s.SceneUpper = cp::Config::GetBool("Rum", "SceneUpper", true);
		s.SceneSpeed = cp::Config::GetFloat("Rum", "SceneSpeed", 1.57f);
		s.SceneSeconds = cp::Config::GetFloat("Rum", "SceneSeconds", 3.1f);
		s.SceneAlias = static_cast<uint32_t>(GetHex("Rum", "SceneAlias", 0x5265A179));
		s.UpperRef = static_cast<uint32_t>(GetHex("Rum", "UpperRef", 0x875FB862));
		s.SceneBlock = GetHex("Rum", "SceneBlock", 0x8C7F3D31Aull);
		s.SceneLoad = GetHex("Rum", "SceneLoad", 0x32E21F7Full);
		s.HurtAmount = cp::Config::GetFloat("Test", "HurtAmount", 0.25f);
		s.Hud = cp::Config::GetBool("Hud", "Enabled", true);
		s.HudX = cp::Config::GetFloat("Hud", "X", 0.123f);
		s.HudY = cp::Config::GetFloat("Hud", "Y", 0.122f);
		s.HudScale = cp::Config::GetFloat("Hud", "Scale", 0.9f);
		s.HudFadeAfter = cp::Config::GetFloat("Hud", "FadeAfter", 0.0f);
	}

	// ------------------------------------------------------------------ props (Visual mesh ids)

	struct Prop
	{
		uint64_t Id;
		char Role; // 'f' fire, 'r' rum
	};

	Prop Props[512];
	int PropCount = 0;

	void LoadProps()
	{
		PropCount = 0;
		std::filesystem::path path = cp::GetDirectory() / "data" / "Healing" / "Props.txt";
		FILE* file = nullptr;

		if (_wfopen_s(&file, path.c_str(), L"rb") != 0 || !file)
		{
			cp::LogWarning("%s missing, campfire and rum barrel detection off", path.string().c_str());

			return;
		}

		char line[256];

		while (fgets(line, sizeof(line), file) && PropCount < 512)
		{
			if (line[0] == ';' || line[0] == '#')
			{
				continue;
			}

			char role[16] = {};
			unsigned long long id = 0;

			if (sscanf_s(line, "%llx %15s", &id, role, static_cast<unsigned>(sizeof(role))) != 2 || !id)
			{
				continue;
			}

			Props[PropCount].Id = id;
			Props[PropCount].Role = role[0] == 'f' ? 'f' : role[0] == 'r' ? 'r' : 0;

			if (Props[PropCount].Role)
			{
				PropCount++;
			}
		}

		fclose(file);
		cp::Log("%d campfire and rum props", PropCount);
	}

	char RoleOf(uint64_t id)
	{
		for (int i = 0; i < PropCount; i++)
		{
			if (Props[i].Id == id)
			{
				return Props[i].Role;
			}
		}

		return 0;
	}

	// ------------------------------------------------------------------ memory helpers

	template <class T>
	T ReadOr(uintptr_t address, T defaultValue)
	{
		__try
		{
			return *reinterpret_cast<const T*>(address);
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			return defaultValue;
		}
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

	// Handle container: +0 object, +8 flags (sign bit = resolved), +0xC/+0x10 id
	uint64_t HandleId(uint32_t handle)
	{
		return handle ? (static_cast<uint64_t>(ReadOr<uint32_t>(handle + 0x10, 0)) << 32) | ReadOr<uint32_t>(handle + 0xC, 0) : 0;
	}

	uint32_t HandleObject(uint32_t handle)
	{
		if (!handle)
		{
			return 0;
		}

		uint32_t object = ReadOr<uint32_t>(handle, 0);
		int32_t flags = static_cast<int32_t>(ReadOr<uint32_t>(handle + 8, 0));

		return object & static_cast<uint32_t>(flags >> 31);
	}

	// 0xA0BE50 thiscall(HandleManager 0x4DD5FA0, id low, id high, 0): reference to a data object by id, no load
	uint32_t CreateHandle(uint64_t id)
	{
		__try
		{
			return reinterpret_cast<uint32_t(__thiscall*)(void*, uint32_t, uint32_t, void*)>(0xA0BE50)(reinterpret_cast<void*>(0x4DD5FA0), static_cast<uint32_t>(id), static_cast<uint32_t>(id >> 32), nullptr);
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			return 0;
		}
	}

	// ------------------------------------------------------------------ engine (AC4BFSP.exe 1.08)

	constexpr uintptr_t GetWorldAddr = 0x54D4D0;        // cdecl() -> World*
	constexpr uintptr_t WorldPlayerAddr = 0x70E810;     // thiscall(World*) -> player entity
	constexpr uintptr_t GetHumanAddr = 0x13905A0;       // cdecl(entity) -> Human
	constexpr uintptr_t GetAIAddr = 0x6F5F70;           // cdecl(entity) -> AI
	constexpr uintptr_t SetLifeAddr = 0x115ACC0;        // CSrvPlayerHealth SetLife, thiscall(health, int)
	constexpr uint32_t PlayerHealthVtable = 0x269BBF8;
	constexpr uintptr_t InventoryCountAddr = 0x19DB9B0; // thiscall(&ai, category, int* out)
	constexpr uintptr_t InventoryRemoveAddr = 0x19DB5C0; // thiscall(&ai, count, category, 0, 0, 1)
	constexpr uint32_t VisualVtable = 0x1E7F568;
	constexpr uintptr_t GetComponentAddr = 0x5200C0;    // thiscall(entity, type) -> component
	constexpr uintptr_t ActionComponentType = 0x278480C;
	constexpr int RumCategory = 44;                     // ACGA_Resource_Rum

	uint32_t GetWorld()
	{
		return reinterpret_cast<uint32_t(__cdecl*)()>(GetWorldAddr)();
	}

	uint32_t GetPlayer()
	{
		__try
		{
			uint32_t world = GetWorld();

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

	uint32_t GetAI(uint32_t entity)
	{
		__try
		{
			return entity ? reinterpret_cast<uint32_t(__cdecl*)(uint32_t)>(GetAIAddr)(entity) : 0;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			return 0;
		}
	}

	uint32_t GetActionComponent(uint32_t entity)
	{
		return reinterpret_cast<uint32_t(__fastcall*)(uint32_t, void*, uint32_t)>(GetComponentAddr)(entity, nullptr, *reinterpret_cast<uint32_t*>(ActionComponentType));
	}

	// The player's CSrvPlayerHealth in the AI's service list (+0x70, count +0x76)
	uint32_t FindPlayerHealth(uint32_t ai)
	{
		if (!ai)
		{
			return 0;
		}

		uint32_t services = ReadOr<uint32_t>(ai + 0x70, 0);
		uint16_t count = ReadOr<uint16_t>(ai + 0x76, 0);

		if (!services || count == 0 || count > 64)
		{
			return 0;
		}

		for (uint16_t i = 0; i < count; i++)
		{
			uint32_t service = ReadOr<uint32_t>(services + 4u * i, 0);

			if (service && ReadOr<uint32_t>(service, 0) == PlayerHealthVtable)
			{
				return service;
			}
		}

		return 0;
	}

	int Life(uint32_t health)
	{
		return ReadOr<int16_t>(health + 0x5C, 0);
	}

	int MaxLife(uint32_t health)
	{
		return ReadOr<int16_t>(health + 0x5E, 0);
	}

	bool SetLife(uint32_t health, int value)
	{
		__try
		{
			reinterpret_cast<int(__fastcall*)(uint32_t, void*, int)>(SetLifeAddr)(health, nullptr, value);

			return true;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			return false;
		}
	}

	int RumCount(uint32_t ai)
	{
		uint32_t aiRef = ai;
		int count = 0;

		__try
		{
			reinterpret_cast<int(__fastcall*)(uint32_t*, void*, int, int*)>(InventoryCountAddr)(&aiRef, nullptr, RumCategory, &count);
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			return -1;
		}

		return count;
	}

	int RumRemove(uint32_t ai, int count)
	{
		uint32_t aiRef = ai;

		__try
		{
			return reinterpret_cast<int(__fastcall*)(uint32_t*, void*, int, int, int, int, int)>(InventoryRemoveAddr)(&aiRef, nullptr, count, RumCategory, 0, 0, 1);
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			return -2;
		}
	}

	bool EntityPosition(uint32_t entity, float position[3])
	{
		__try
		{
			memcpy(position, reinterpret_cast<const void*>(entity + 0x40), 12);
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			return false;
		}

		return std::isfinite(position[0]) && std::isfinite(position[1]) && std::isfinite(position[2]);
	}

	uint32_t VisualOf(uint32_t entity)
	{
		uint32_t components = ReadOr<uint32_t>(entity + 0x60, 0);
		uint16_t count = ReadOr<uint16_t>(entity + 0x66, 0);

		if (!components || count > 96)
		{
			return 0;
		}

		for (uint16_t i = 0; i < count; i++)
		{
			uint32_t component = ReadOr<uint32_t>(components + 4u * i, 0);

			if (component && ReadOr<uint32_t>(component, 0) == VisualVtable)
			{
				return component;
			}
		}

		return 0;
	}

	// ------------------------------------------------------------------ world scan

	struct ScanResult
	{
		float FireDistance = -1.0f;
		float RumDistance = -1.0f;
	};

	struct NearProp
	{
		float Distance;
		uint32_t Entity;
		uint64_t Mesh;
	};

	// World +0x80 entity array (handle containers), count +0x84. Near, when given, gets the 8 closest props with a mesh
	// within nearRadius (the "Log props near the player" button).
	ScanResult Scan(uint32_t player, const float playerPosition[3], float radius, NearProp* nearProps, int* nearCount, float nearRadius)
	{
		ScanResult result;
		uint32_t world = GetWorld();

		if (!world)
		{
			return result;
		}

		uint32_t list = ReadOr<uint32_t>(world + 0x80, 0);
		int count = ReadOr<int>(world + 0x84, 0);

		if (!list || count <= 0)
		{
			return result;
		}

		count = count > 60000 ? 60000 : count;
		float radius2 = radius * radius;
		float nearRadius2 = nearRadius * nearRadius;
		int found = 0;

		for (int i = 0; i < count; i++)
		{
			uint32_t handle = ReadOr<uint32_t>(list + 4u * i, 0);
			uint32_t entity = handle ? ReadOr<uint32_t>(handle, 0) : 0;
			float position[3];

			if (!entity || entity == player || !EntityPosition(entity, position))
			{
				continue;
			}

			float dx = position[0] - playerPosition[0], dy = position[1] - playerPosition[1], dz = position[2] - playerPosition[2];
			float distance2 = dx * dx + dy * dy + dz * dz;

			if (distance2 > radius2 && (!nearProps || distance2 > nearRadius2))
			{
				continue;
			}

			uint32_t visual = VisualOf(entity);
			uint64_t mesh = visual ? HandleId(ReadOr<uint32_t>(visual + 0xC, 0)) : 0;

			if (!mesh)
			{
				continue;
			}

			float distance = sqrtf(distance2);

			if (nearProps && distance2 <= nearRadius2)
			{
				if (found < 8)
				{
					nearProps[found++] = { distance, entity, mesh };
				}
				else
				{
					int farthest = 0;

					for (int k = 1; k < 8; k++)
					{
						if (nearProps[k].Distance > nearProps[farthest].Distance)
						{
							farthest = k;
						}
					}

					if (distance < nearProps[farthest].Distance)
					{
						nearProps[farthest] = { distance, entity, mesh };
					}
				}
			}

			if (distance2 > radius2)
			{
				continue;
			}

			char role = RoleOf(mesh);

			if (role == 'f' && (result.FireDistance < 0 || distance < result.FireDistance))
			{
				result.FireDistance = distance;
			}

			if (role == 'r' && (result.RumDistance < 0 || distance < result.RumDistance))
			{
				result.RumDistance = distance;
			}
		}

		if (nearCount)
		{
			*nearCount = found;
		}

		return result;
	}

	// ------------------------------------------------------------------ tavern drink: ActionPlayerDrink execute slot
	// vtable 0x26D87A0 ("ActionPlayerDrink", base AIAction), slot 22 at 0x26D87F8 = 0x15C5170. Byte +0x20 == 0 is the drink
	// (1 is the sober up / mission reset).

	constexpr uintptr_t DrinkSlotAddr = 0x26D87F8;
	constexpr uintptr_t DrinkExecuteAddr = 0x15C5170;
	volatile LONG TavernPending = 0;

	void __fastcall DrinkExecuteHook(uint32_t action, void* edx)
	{
		if (ReadOr<uint8_t>(action + 0x20, 0xFF) == 0)
		{
			InterlockedExchange(&TavernPending, 1);
		}

		reinterpret_cast<void(__fastcall*)(uint32_t, void*)>(DrinkExecuteAddr)(action, edx);
	}

	// ------------------------------------------------------------------ ship's wheel
	// 0x11FE840 thiscall(GcLShip, char) = take (1) / leave (0) the helm, writes GcLShip+0x39A only when it changes.
	// GcLShip+0xA4 = the ship entity. Only a 0 -> 1 change is queued, the tick checks the player is within WheelRadius.

	constexpr uintptr_t HelmSetAddr = 0x11FE840;
	uintptr_t HelmSetBack = HelmSetAddr + 6;
	volatile LONG HelmShip = 0;

	void __fastcall OnHelmSet(uint32_t ship, int flag)
	{
		if (static_cast<uint8_t>(flag) == 1 && ReadOr<uint8_t>(ship + 0x39A, 1) == 0)
		{
			InterlockedExchange(&HelmShip, static_cast<LONG>(ReadOr<uint32_t>(ship + 0xA4, 0)));
		}
	}

	// push ebp / mov ebp, esp / mov eax, [ebp+8] replaced by the jump
	__declspec(naked) void HelmSetStub()
	{
		__asm
		{
			push ecx
			push edx
			mov edx, [esp + 0Ch]
			call OnHelmSet
			pop edx
			pop ecx
			push ebp
			mov ebp, esp
			mov eax, [ebp + 8]
			jmp dword ptr [HelmSetBack]
		}
	}

	// ------------------------------------------------------------------ drink animation, full body fallback
	// The game's ActivityPlayAnimation start / stop sequences (0x161C990 / 0x15DDBE0), used until the scene block is in.

	namespace Anim
	{
		void* VirtualAt(void* object, int offset)
		{
			return (*reinterpret_cast<void***>(object))[offset / 4];
		}

		void* Behaviour(void* entity)
		{
			void* x = reinterpret_cast<void*(__fastcall*)(void*, void*)>(0x5220D0)(entity, nullptr);

			return x ? *reinterpret_cast<void**>(static_cast<uint8_t*>(x) + 0x24) : nullptr;
		}

		void* Interface(void* behaviour, int id)
		{
			return reinterpret_cast<void*(__thiscall*)(void*, int)>(VirtualAt(behaviour, 0x48))(behaviour, id);
		}

		void Hold(void* behaviour, char on)
		{
			reinterpret_cast<void(__cdecl*)(void*, char)>(0x144E960)(behaviour, on);
		}

		int Start(uint32_t entity, uint32_t alias)
		{
			void* behaviour = Behaviour(reinterpret_cast<void*>(entity));

			if (!behaviour)
			{
				return 0;
			}

			int result = 0;

			if (void* i73 = Interface(behaviour, 0x49))
			{
				if (void* i17 = Interface(behaviour, 0x11))
				{
					reinterpret_cast<int(__thiscall*)(void*, int)>(VirtualAt(i17, 0xBD8))(i17, 0);
				}

				if (reinterpret_cast<uint8_t(__thiscall*)(void*, int)>(VirtualAt(i73, 0))(i73, 1))
				{
					result = reinterpret_cast<int(__thiscall*)(void*, uint32_t, int, int, int, void*, int, int, void*, int, int, int, int, int, int)>(VirtualAt(i73, 4))(i73, alias, 1, 1, 0, nullptr, 1, 0, nullptr, 0, 0, 0, 0, 0, 0);
				}

				Hold(behaviour, 1);
			}
			else if (void* i112 = Interface(behaviour, 0x70))
			{
				if (reinterpret_cast<uint8_t(__thiscall*)(void*)>(VirtualAt(i112, 0))(i112))
				{
					reinterpret_cast<int(__thiscall*)(void*)>(VirtualAt(i112, 4))(i112);
					uint32_t component = GetActionComponent(entity);
					result = component ? reinterpret_cast<int(__fastcall*)(uint32_t, void*, uint32_t, int, int, int, int)>(0x6625D0)(component, nullptr, alias, 0x0B, 0, 0xFFFF, 3) : 0;
				}

				Hold(behaviour, 1);
			}

			if (void* i92 = Interface(behaviour, 0x5C))
			{
				reinterpret_cast<int(__thiscall*)(void*, int)>(VirtualAt(i92, 0x34))(i92, 0);
			}

			return result;
		}

		void Stop(uint32_t entity)
		{
			void* behaviour = Behaviour(reinterpret_cast<void*>(entity));

			if (!behaviour)
			{
				return;
			}

			if (void* i73 = Interface(behaviour, 0x49))
			{
				if (void* i17 = Interface(behaviour, 0x11))
				{
					reinterpret_cast<int(__thiscall*)(void*, int)>(VirtualAt(i17, 0xBD8))(i17, 1);
				}

				if (reinterpret_cast<uint8_t(__thiscall*)(void*, int)>(VirtualAt(i73, 0x18))(i73, 0))
				{
					reinterpret_cast<int(__thiscall*)(void*)>(VirtualAt(i73, 0x1C))(i73);
				}
			}
			else if (void* i112 = Interface(behaviour, 0x70))
			{
				if (reinterpret_cast<uint8_t(__thiscall*)(void*)>(VirtualAt(i112, 8))(i112))
				{
					reinterpret_cast<int(__thiscall*)(void*)>(VirtualAt(i112, 0xC))(i112);
				}
			}

			Hold(behaviour, 0);
		}
	}

	// ------------------------------------------------------------------ game thread state

	uint32_t Player = 0;
	uint32_t PlayerAI = 0;
	uint32_t Health = 0;
	volatile uint32_t PlayerHuman = 0;
	volatile DWORD LastResolve = 0;
	volatile LONG InTick = 0;
	int LastLife = 0;
	DWORD LastHitAt = 0, LastTick = 0, LastScan = 0, LastDrink = 0, LastWheelRefill = 0, LastSeen = 0;
	float FireAccumulator = 0.0f;
	volatile float FireDistance = -1.0f, RumDistance = -1.0f;
	volatile LONG DrinkPending = 0, HurtPending = 0, ProbePending = 0;
	uint32_t AnimEntity = 0;
	DWORD AnimStopAt = 0;
	float AnimSeconds = 1.6f;
	bool AnimUpper = false;

	// HUD state, read on the render thread
	volatile LONG Flasks = -1;
	volatile DWORD HudSeen = 0, FlasksChanged = 0;

	void SaveFlasks()
	{
		FlasksChanged = GetTickCount();
		cp::Config::SetInt("State", "Flasks", Flasks);
	}

	void LoadFlasks()
	{
		int count = cp::Config::GetInt("State", "Flasks", Settings.FlaskMax);
		Flasks = count > Settings.FlaskMax ? Settings.FlaskMax : count;
		FlasksChanged = GetTickCount();
	}

	void RefillFlasks(const char* reason)
	{
		if (Flasks < Settings.FlaskMax)
		{
			cp::Log("Flasks refilled (%s): %d -> %d", reason, Flasks, Settings.FlaskMax);
			Flasks = Settings.FlaskMax;
			SaveFlasks();
			MessageBeep(MB_ICONASTERISK);
		}
	}

	void Heal(float fraction, const char* reason)
	{
		if (!Health || ReadOr<uint32_t>(Health, 0) != PlayerHealthVtable)
		{
			return;
		}

		int life = Life(Health);
		int maxLife = MaxLife(Health);

		if (life <= 0 || maxLife <= 0 || life >= maxLife)
		{
			return;
		}

		int add = static_cast<int>(ceilf(fraction * maxLife));
		add = add < 1 ? 1 : add;
		bool ok = SetLife(Health, life + add > maxLife ? maxLife : life + add);
		LastLife = Life(Health);

		if (Settings.LogHeals || !ok)
		{
			cp::Log("Heal (%s): %d -> %d of %d%s", reason, life, LastLife, maxLife, ok ? "" : ", exception");
		}
	}

	// ------------------------------------------------------------------ bottle in hand
	// A copy (0x527BA0) of the SQ11_M20 scene bottle CIN_Onion_Bottle_01A, else the crowd life bottle when something loaded
	// it, else TPL_Props_Bottle (resident, untextured). Attached to RightHand_Weapon_Ref the way the game's sub_19064C0 does
	// it, its physics component switched off, removed with 0x70E880.

	namespace Bottle
	{
		struct BoneArgument
		{
			uint32_t Data[4];
		};

		uint32_t Entity = 0;
		uint32_t Handles[3] = {};
		__declspec(align(16)) float Identity[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };

		uint32_t Template()
		{
			uint64_t ids[3] = { Settings.BottleScene, Settings.BottlePrefer, Settings.BottleEntity };

			for (int i = 0; i < 3; i++)
			{
				if (!ids[i])
				{
					continue;
				}

				if (!Handles[i])
				{
					Handles[i] = CreateHandle(ids[i]);
				}

				if (uint32_t object = HandleObject(Handles[i]))
				{
					return object;
				}
			}

			return 0;
		}

		int Attach(uint32_t item, uint32_t character, uint32_t bone)
		{
			__try
			{
				uint32_t component = reinterpret_cast<uint32_t(__thiscall*)(uint32_t)>(0x5220C0)(character);

				if (!component)
				{
					return -2;
				}

				uint32_t boneRef[2] = {};
				reinterpret_cast<void(__thiscall*)(uint32_t, uint32_t*, uint32_t)>(0x4234A0)(component, boneRef, bone);
				int result = -3;

				if (reinterpret_cast<char(__thiscall*)(uint32_t*)>(0x49DAD0)(boneRef))
				{
					BoneArgument argument = {};
					reinterpret_cast<void(__thiscall*)(BoneArgument*, uint32_t*)>(0x4D4D10)(&argument, boneRef);
					reinterpret_cast<void(__thiscall*)(uint32_t, BoneArgument, void*, int, int, int)>(0x6352C0)(item, argument, Identity, 0, 0, 1);
					result = 1;
				}

				reinterpret_cast<void(__thiscall*)(uint32_t*)>(0x16A8F70)(boneRef);

				return result;
			}
			__except (EXCEPTION_EXECUTE_HANDLER)
			{
				return -1;
			}
		}

		void Show(uint32_t character)
		{
			if (Entity)
			{
				return;
			}

			uint32_t source = Template();

			if (!source)
			{
				return;
			}

			uint32_t copy = 0;

			__try
			{
				reinterpret_cast<int(__thiscall*)(uint32_t, uint32_t*)>(0x527BA0)(source, &copy);
			}
			__except (EXCEPTION_EXECUTE_HANDLER)
			{
				copy = 0;
			}

			if (!copy)
			{
				return;
			}

			int attached = Attach(copy, character, Settings.BottleBone);

			__try
			{
				uint32_t type = reinterpret_cast<uint32_t(__cdecl*)()>(0x7357E0)();
				uint32_t physics = reinterpret_cast<uint32_t(__thiscall*)(uint32_t, uint32_t)>(0x5281A0)(copy, type);

				if (physics)
				{
					if (reinterpret_cast<char(__thiscall*)(uint32_t)>(0x735890)(physics))
					{
						reinterpret_cast<void(__thiscall*)(uint32_t, char)>(0x738AB0)(physics, 0);
					}

					*reinterpret_cast<uint8_t*>(physics + 0x155) = 0;
				}
			}
			__except (EXCEPTION_EXECUTE_HANDLER)
			{
			}

			Entity = copy;

			if (attached != 1)
			{
				cp::LogWarning("Bottle attach returned %d", attached);
			}
		}

		void Hide()
		{
			if (!Entity)
			{
				return;
			}

			__try
			{
				uint32_t world = ReadOr<uint32_t>(Entity + 0x5C, 0);

				if (world)
				{
					reinterpret_cast<void(__thiscall*)(uint32_t, uint32_t)>(0x70E880)(world, Entity);
				}
			}
			__except (EXCEPTION_EXECUTE_HANDLER)
			{
			}

			Entity = 0;
		}
	}

	// ------------------------------------------------------------------ white room scene swig
	// SceneLoad = data block 0x32E21F7F (DataPC_WhiteRoom, SQ11_M20: the bottle and the IdleDrunk / DrinkBRK clips), asked
	// for with the loader 0xA2A6C0 once, 15 s after the player is first seen (asking during a world load hung the game).
	// ActionBlock 0x8C7F3D31A from it is pushed into Edward's ActionKit like DynamicActionBlockLoaderOperator does it,
	// 0x4914D0 thiscall(kit, &handle). Upper body: DrinkBRK gets the smoke bomb action's (0x875FB862) layer entry +0x0C and
	// +0x10, and +0x2C |= 0x40, both copied at runtime.
	// Upper layer slots: ActionComponent+76 = layer table, 8 bytes per layer {slots, ?, u16 count at +6}, layer 1 = upper.
	// Slot = 124 bytes, slot+40 = anim node, node+680 = playing Action, node+0x250 = clip time, +0x234 = clip length. The
	// clip holds its last frame, so the drink is stopped with the game's slot stop 0x4C7700 thiscall(slot, 0, 0). Speed:
	// the node's SeekNormalized (vtable +92, 0x7343B0) moves the node and its clip players dt * (SceneSpeed - 1) ahead.

	namespace Scene
	{
		uint32_t BlockHandle = 0;
		uint32_t KitDoneFor = 0;
		bool Upper = false;
		bool Requested = false;
		uint32_t LoadHandle = 0;

		int LoaderFilter(EXCEPTION_POINTERS* info)
		{
			cp::LogError("Scene block loader threw %08X at %08X", static_cast<unsigned>(info->ExceptionRecord->ExceptionCode), static_cast<unsigned>(reinterpret_cast<uintptr_t>(info->ExceptionRecord->ExceptionAddress)));

			return EXCEPTION_CONTINUE_SEARCH;
		}

		void Load()
		{
			LoadHandle = CreateHandle(Settings.SceneLoad);

			if (!LoadHandle)
			{
				return;
			}

			int stream = reinterpret_cast<int(__cdecl*)()>(0xA3FB90)();
			int context = reinterpret_cast<int(__cdecl*)()>(0xA3FBA0)();
			char result = 0;

			__try
			{
				result = reinterpret_cast<char(__cdecl*)(int, int, int, uint64_t, int, int, int, int, int, char)>(0xA2A6C0)(0, stream, context, Settings.SceneLoad, static_cast<int>(reinterpret_cast<uintptr_t>(&LoadHandle)), 0, 0, 0, 0, 0);
			}
			__except (LoaderFilter(GetExceptionInformation()))
			{
			}

			cp::Log("Scene block %llX requested (%d)", static_cast<unsigned long long>(Settings.SceneLoad), static_cast<int>(result));
		}

		uint32_t Kit()
		{
			__try
			{
				uint32_t component = GetActionComponent(Player);

				if (!component)
				{
					return 0;
				}

				uint32_t kit = *reinterpret_cast<uint32_t*>(component + 92);

				return kit ? kit : HandleObject(*reinterpret_cast<uint32_t*>(component + 12));
			}
			__except (EXCEPTION_EXECUTE_HANDLER)
			{
				return 0;
			}
		}

		bool Ready()
		{
			return KitDoneFor && KitDoneFor == Player;
		}

		void Push()
		{
			if (!Settings.SceneMoves || !Player || KitDoneFor == Player)
			{
				return;
			}

			if (!BlockHandle)
			{
				BlockHandle = CreateHandle(Settings.SceneBlock);
			}

			if (!HandleObject(BlockHandle))
			{
				return;
			}

			uint32_t kit = Kit();

			if (!kit)
			{
				return;
			}

			__try
			{
				reinterpret_cast<void(__thiscall*)(uint32_t, uint32_t*)>(0x4914D0)(kit, &BlockHandle);
				cp::Log("Scene drink added to the player's actions");
			}
			__except (EXCEPTION_EXECUTE_HANDLER)
			{
				cp::LogError("Adding the scene actions threw");
			}

			KitDoneFor = Player;
		}

		// 0x489970 ActionKit::FindAction thiscall(kit, alias)
		uint32_t Find(uint32_t alias)
		{
			uint32_t kit = Kit();

			if (!kit)
			{
				return 0;
			}

			__try
			{
				return reinterpret_cast<uint32_t(__thiscall*)(uint32_t, uint32_t)>(0x489970)(kit, alias);
			}
			__except (EXCEPTION_EXECUTE_HANDLER)
			{
				return 0;
			}
		}

		void MakeUpper()
		{
			if (Upper || !Settings.SceneUpper)
			{
				return;
			}

			uint32_t action = Find(Settings.SceneAlias);
			uint32_t reference = Find(Settings.UpperRef);

			if (!action || !reference)
			{
				return;
			}

			__try
			{
				*reinterpret_cast<uint32_t*>(action + 0x0C) = *reinterpret_cast<uint32_t*>(reference + 0x0C);
				*reinterpret_cast<uint32_t*>(action + 0x10) = *reinterpret_cast<uint32_t*>(reference + 0x10);
				*reinterpret_cast<uint8_t*>(action + 0x2C) |= 0x40;
			}
			__except (EXCEPTION_EXECUTE_HANDLER)
			{
				cp::LogError("Upper body drink patch threw");
			}

			Upper = true;
		}

		template <class F>
		int ForDrinkSlots(F f)
		{
			uint32_t action = Find(Settings.SceneAlias);

			if (!action)
			{
				return 0;
			}

			int count = 0;

			__try
			{
				uint32_t component = GetActionComponent(Player);
				uint32_t layers = component ? *reinterpret_cast<uint32_t*>(component + 76) : 0;

				if (!layers)
				{
					return 0;
				}

				uint32_t slots = *reinterpret_cast<uint32_t*>(layers + 8);
				uint16_t slotCount = *reinterpret_cast<uint16_t*>(layers + 14);

				for (uint16_t i = 0; slots && i < slotCount && i < 16; i++)
				{
					uint32_t slot = slots + 124 * i;
					uint32_t node = *reinterpret_cast<uint32_t*>(slot + 40);

					if (node && *reinterpret_cast<uint32_t*>(node + 680) == action)
					{
						f(slot, node);
						count++;
					}
				}
			}
			__except (EXCEPTION_EXECUTE_HANDLER)
			{
				return -1;
			}

			return count;
		}

		void Advance(float seconds)
		{
			ForDrinkSlots([seconds](uint32_t, uint32_t node)
			{
				float length = *reinterpret_cast<float*>(node + 0x234);
				float time = *reinterpret_cast<float*>(node + 0x250) + seconds;
				time = time > length - 0.001f ? length - 0.001f : time;
				uint32_t seek = (*reinterpret_cast<uint32_t**>(node))[92 / 4];

				if (seek == 0x7343B0 && length > 0)
				{
					reinterpret_cast<void(__thiscall*)(uint32_t, float, int)>(seek)(node, time / length, 0);
				}
			});
		}

		float Progress()
		{
			float progress = -1.0f;

			ForDrinkSlots([&progress](uint32_t, uint32_t node)
			{
				float length = *reinterpret_cast<float*>(node + 0x234);

				if (progress < 0)
				{
					progress = *reinterpret_cast<float*>(node + 0x250) / (length > 0 ? length : 1.0f);
				}
			});

			return progress;
		}

		int StopSlots()
		{
			return ForDrinkSlots([](uint32_t slot, uint32_t)
			{
				reinterpret_cast<void(__thiscall*)(uint32_t, char, int)>(0x4C7700)(slot, 0, 0);
			});
		}
	}

	// ------------------------------------------------------------------ actions

	void DrinkRum()
	{
		DWORD now = GetTickCount();

		if (now - LastDrink < static_cast<DWORD>(Settings.RumCooldown * 1000))
		{
			return;
		}

		if (Settings.RumProps && RumDistance >= 0 && RumDistance <= Settings.RumPropRadius)
		{
			RefillFlasks("rum barrel");

			return;
		}

		if (Flasks <= 0 && Settings.CargoPerFlask > 0)
		{
			int before = RumCount(PlayerAI);

			if (before >= Settings.CargoPerFlask)
			{
				RumRemove(PlayerAI, Settings.CargoPerFlask);

				if (RumCount(PlayerAI) < before)
				{
					Flasks = 1;
					SaveFlasks();
				}
			}
		}

		if (Flasks <= 0)
		{
			MessageBeep(MB_ICONHAND);

			return;
		}

		Flasks = Flasks - 1;
		SaveFlasks();
		LastDrink = now;
		Heal(Settings.RumHeal, "rum");

		if (!Settings.DrinkAnim || !Player)
		{
			return;
		}

		if (Settings.Bottle)
		{
			Bottle::Show(Player);
		}

		bool scene = Scene::Ready();
		uint32_t alias = scene ? Settings.SceneAlias : Settings.DrinkAlias;
		float seconds = scene ? Settings.SceneSeconds : Settings.AnimSeconds;
		int result = -1;
		bool upper = scene && Scene::Upper;

		__try
		{
			if (upper)
			{
				uint32_t component = GetActionComponent(Player);
				result = component ? reinterpret_cast<int(__fastcall*)(uint32_t, void*, uint32_t, int, int, int, int)>(0x6625D0)(component, nullptr, alias, 0x0B, 0, 0xFFFF, 3) : 0;
			}
			else
			{
				result = Anim::Start(Player, alias);
			}
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			result = -1;
		}

		if (result != -1)
		{
			AnimEntity = Player;
			AnimStopAt = now + static_cast<DWORD>(seconds * 1000);
			AnimSeconds = seconds;
			AnimUpper = upper;
		}
	}

	void LogNearProps(const float position[3])
	{
		NearProp found[8];
		int count = 0;
		float radius = Settings.CampfireRadius > Settings.RumPropRadius ? Settings.CampfireRadius : Settings.RumPropRadius;
		Scan(Player, position, radius, found, &count, 4.0f);
		cp::Log("%d props with a mesh within 4 m of %.1f %.1f %.1f:", count, position[0], position[1], position[2]);

		for (int i = 0; i < count; i++)
		{
			char role = RoleOf(found[i].Mesh);
			cp::Log("  %.2f m mesh 0x%llx %s", found[i].Distance, static_cast<unsigned long long>(found[i].Mesh), role == 'f' ? "fire" : role == 'r' ? "rum" : "");
		}
	}

	bool AnyMoveKey()
	{
		HWND foreground = GetForegroundWindow();
		DWORD pid = 0;

		if (foreground)
		{
			GetWindowThreadProcessId(foreground, &pid);
		}

		return pid == GetCurrentProcessId() && ((GetAsyncKeyState('W') | GetAsyncKeyState('A') | GetAsyncKeyState('S') | GetAsyncKeyState('D')) & 0x8000);
	}

	// ------------------------------------------------------------------ controller
	// XInput, the game's own xinput1_3.dll. PadDrink is an XINPUT_GAMEPAD button mask (plus 0x10000 LT / 0x20000 RT past
	// half travel), every bit held. The drink runs once when the whole mask goes down, while the game window is focused.

	namespace Pad
	{
		struct State
		{
			DWORD Packet;
			WORD Buttons;
			BYTE LeftTrigger;
			BYTE RightTrigger;
			SHORT Sticks[4];
		};

		DWORD(WINAPI* GetState)(DWORD, State*) = nullptr;
		bool Tried = false;
		bool WasDown = false;

		uint32_t Buttons()
		{
			if (!Tried)
			{
				Tried = true;

				for (const char* name : { "xinput1_3.dll", "xinput1_4.dll", "xinput9_1_0.dll" })
				{
					HMODULE module = GetModuleHandleA(name);
					module = module ? module : LoadLibraryA(name);

					if (module && (GetState = reinterpret_cast<DWORD(WINAPI*)(DWORD, State*)>(GetProcAddress(module, "XInputGetState"))) != nullptr)
					{
						break;
					}
				}
			}

			if (!GetState)
			{
				return 0;
			}

			for (DWORD i = 0; i < 4; i++)
			{
				State state = {};

				if (GetState(i, &state) == ERROR_SUCCESS)
				{
					return state.Buttons | (state.LeftTrigger > 127 ? 0x10000u : 0) | (state.RightTrigger > 127 ? 0x20000u : 0);
				}
			}

			return 0;
		}
	}

	bool GameFocused()
	{
		HWND foreground = GetForegroundWindow();
		DWORD pid = 0;

		if (foreground)
		{
			GetWindowThreadProcessId(foreground, &pid);
		}

		return pid == GetCurrentProcessId();
	}

	void Tick()
	{
		if (!Settings.Enabled)
		{
			return;
		}

		DWORD now = GetTickCount();
		float dt = LastTick ? (now - LastTick) / 1000.0f : 0.0f;
		DWORD dtMs = LastTick ? now - LastTick : 0;
		LastTick = now;

		// The game rebuilds the player on reloads and outfit changes
		static DWORD lastResolve = 0;

		if (!Health || now - lastResolve > 500)
		{
			lastResolve = now;
			Player = GetPlayer();
			PlayerAI = GetAI(Player);
			uint32_t health = FindPlayerHealth(PlayerAI);

			if (health != Health)
			{
				Health = health;
				LastLife = health ? Life(health) : 0;
			}
		}

		if (!Health)
		{
			return;
		}

		if (Flasks < 0)
		{
			LoadFlasks();
		}

		HudSeen = now;
		int life = Life(Health);

		if (life < LastLife)
		{
			LastHitAt = now;
		}

		LastLife = life;
		float position[3];
		bool havePosition = EntityPosition(Player, position);

		if (havePosition && (Settings.Campfire || Settings.RumProps) && PropCount && now - LastScan > 500)
		{
			LastScan = now;
			float radius = Settings.CampfireRadius > Settings.RumPropRadius ? Settings.CampfireRadius : Settings.RumPropRadius;
			ScanResult scan = Scan(Player, position, radius, nullptr, nullptr, 0);
			FireDistance = scan.FireDistance;
			RumDistance = scan.RumDistance;
		}

		if (InterlockedExchange(&ProbePending, 0) && havePosition)
		{
			LogNearProps(position);
		}

		if (InterlockedExchange(&TavernPending, 0) && Settings.Tavern)
		{
			Heal(Settings.TavernHeal, "tavern drink");
			RefillFlasks("tavern");
		}

		if (uint32_t ship = static_cast<uint32_t>(InterlockedExchange(&HelmShip, 0)))
		{
			float shipPosition[3];
			bool aboard = havePosition && EntityPosition(ship, shipPosition)
				&& (shipPosition[0] - position[0]) * (shipPosition[0] - position[0]) + (shipPosition[1] - position[1]) * (shipPosition[1] - position[1]) + (shipPosition[2] - position[2]) * (shipPosition[2] - position[2]) <= Settings.WheelRadius * Settings.WheelRadius;
			bool ready = !LastWheelRefill || now - LastWheelRefill >= static_cast<DWORD>(Settings.WheelCooldown * 1000);

			if (Settings.WheelRefill && aboard && ready && Flasks < Settings.FlaskMax)
			{
				LastWheelRefill = now;
				RefillFlasks("ship's wheel");
			}
		}

		if (Settings.Campfire && FireDistance >= 0 && FireDistance <= Settings.CampfireRadius && life > 0 && life < MaxLife(Health)
			&& now - LastHitAt > static_cast<DWORD>(Settings.CampfireCombatDelay * 1000))
		{
			FireAccumulator += dt * Settings.CampfirePerSec * MaxLife(Health);

			if (FireAccumulator >= 1.0f)
			{
				int add = static_cast<int>(FireAccumulator);
				FireAccumulator -= add;
				Heal(static_cast<float>(add) / MaxLife(Health) - 1e-4f, "campfire");
			}
		}
		else
		{
			FireAccumulator = 0.0f;
		}

		bool padDown = Settings.PadDrink && !cp::Gui::IsOpen() && GameFocused() && (Pad::Buttons() & Settings.PadDrink) == Settings.PadDrink;

		if (padDown && !Pad::WasDown)
		{
			InterlockedExchange(&DrinkPending, 1);
		}

		Pad::WasDown = padDown;

		if (InterlockedExchange(&DrinkPending, 0))
		{
			DrinkRum();
		}

		if (InterlockedExchange(&HurtPending, 0) && life > 1)
		{
			int value = life - static_cast<int>(ceilf(Settings.HurtAmount * MaxLife(Health)));
			SetLife(Health, value < 1 ? 1 : value);
		}

		if (Settings.Bottle && Settings.DrinkAnim && Settings.SceneLoad && !Scene::Requested)
		{
			if (!LastSeen)
			{
				LastSeen = now;
			}
			else if (now - LastSeen > 15000)
			{
				Scene::Requested = true;
				Scene::Load();
			}
		}

		static DWORD lastScene = 0;

		if (now - lastScene > 1000)
		{
			lastScene = now;
			Scene::Push();

			if (Scene::Ready())
			{
				Scene::MakeUpper();
			}

			if (Settings.Bottle && Settings.DrinkAnim)
			{
				Bottle::Template();
			}
		}

		// Moving ends the full body fallback drink at once
		if (AnimEntity && !AnimUpper && Settings.AnimMoveCancel && AnyMoveKey()
			&& static_cast<LONG>(now - (AnimStopAt - static_cast<DWORD>(AnimSeconds * 1000))) > 150)
		{
			AnimStopAt = now;
		}

		if (AnimEntity && AnimUpper)
		{
			if (Settings.SceneSpeed > 1.0f && dtMs && dtMs < 200)
			{
				Scene::Advance(dtMs / 1000.0f * (Settings.SceneSpeed - 1.0f));
			}

			if (Scene::Progress() >= 0.999f)
			{
				AnimStopAt = now;
			}
		}

		if (AnimEntity && static_cast<LONG>(now - AnimStopAt) >= 0)
		{
			if (AnimUpper)
			{
				Scene::StopSlots();
			}
			else if (AnimEntity == Player)
			{
				__try
				{
					Anim::Stop(AnimEntity);
				}
				__except (EXCEPTION_EXECUTE_HANDLER)
				{
				}
			}

			AnimEntity = 0;
			Bottle::Hide();
		}
	}

	// ------------------------------------------------------------------ pump: Human update
	// sub_16FA7D0 (Human update) calls sub_16BC160 (its only caller) at 0x16FAA43 with ecx = the Human, on every path. It
	// runs for every Human and on several threads, only the player's runs the tick.

	constexpr uintptr_t HumanUpdateCallAddr = 0x16FAA43;
	uintptr_t HumanUpdateOriginal = 0;

	void __cdecl Pump(uint32_t human)
	{
		DWORD now = GetTickCount();

		if (human != PlayerHuman)
		{
			if (now - LastResolve < 250)
			{
				return;
			}

			LastResolve = now;
			uint32_t playerHuman = GetHuman(GetPlayer());
			PlayerHuman = playerHuman;

			if (human != playerHuman)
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

	__declspec(naked) void HumanUpdateStub()
	{
		__asm
		{
			pushad
			pushfd
			push ecx
			call Pump
			add esp, 4
			popfd
			popad
			jmp dword ptr [HumanUpdateOriginal]
		}
	}

	// ------------------------------------------------------------------ keybinds

	void __cdecl DrinkKey(void*)
	{
		InterlockedExchange(&DrinkPending, 1);
	}

	void __cdecl HurtKey(void*)
	{
		InterlockedExchange(&HurtPending, 1);
	}

	// ------------------------------------------------------------------ HUD

	void DrawFlask(ImDrawList* list, ImVec2 position, float height, bool full, float alpha)
	{
		float width = height * 0.46f, neckWidth = width * 0.36f, neckHeight = height * 0.26f, corkHeight = height * 0.1f;
		ImU32 shadow = IM_COL32(0, 0, 0, static_cast<int>(150 * alpha));
		ImU32 line = IM_COL32(235, 232, 220, static_cast<int>((full ? 235 : 110) * alpha));
		ImU32 fill = IM_COL32(196, 120, 34, static_cast<int>(225 * alpha));
		ImU32 fillHighlight = IM_COL32(242, 186, 92, static_cast<int>(200 * alpha));
		ImU32 cork = IM_COL32(150, 110, 70, static_cast<int>((full ? 230 : 90) * alpha));
		float thickness = height * 0.06f > 1.5f ? height * 0.06f : 1.5f;
		ImVec2 body0(position.x, position.y + corkHeight + neckHeight), body1(position.x + width, position.y + height);
		ImVec2 neck0(position.x + (width - neckWidth) * 0.5f, position.y + corkHeight), neck1(neck0.x + neckWidth, body0.y + thickness);
		ImVec2 cork0(neck0.x - thickness * 0.3f, position.y), cork1(neck1.x + thickness * 0.3f, position.y + corkHeight);
		ImVec2 offset(thickness * 0.7f, thickness * 0.7f);

		list->AddRectFilled(ImVec2(body0.x + offset.x, body0.y + offset.y), ImVec2(body1.x + offset.x, body1.y + offset.y), shadow, width * 0.3f);
		list->AddRectFilled(ImVec2(neck0.x + offset.x, neck0.y + offset.y), ImVec2(neck1.x + offset.x, neck1.y + offset.y), shadow);

		if (full)
		{
			list->AddRectFilled(ImVec2(body0.x + thickness, body0.y + height * 0.12f), ImVec2(body1.x - thickness, body1.y - thickness), fill, width * 0.25f);
			list->AddRectFilled(ImVec2(body0.x + thickness * 1.8f, body0.y + height * 0.16f), ImVec2(body0.x + thickness * 1.8f + width * 0.14f, body1.y - height * 0.12f), fillHighlight, width * 0.1f);
		}

		list->AddRect(body0, body1, line, width * 0.3f, 0, thickness);
		list->AddRect(neck0, neck1, line, 0, 0, thickness);
		list->AddRectFilled(cork0, cork1, cork, thickness * 0.5f);
	}

	// Only while the player updates (in the world, not paused or loading)
	void __cdecl RenderOverlay(void*)
	{
		DWORD now = GetTickCount();

		if (!Settings.Enabled || !Settings.Hud || Flasks < 0 || now - HudSeen > 400)
		{
			return;
		}

		float alpha = 1.0f;

		if (Settings.HudFadeAfter > 0)
		{
			float t = (now - FlasksChanged) / 1000.0f;
			alpha = t < Settings.HudFadeAfter ? 1.0f : t < Settings.HudFadeAfter + 1 ? 1.0f - (t - Settings.HudFadeAfter) : 0.0f;
		}

		if (alpha <= 0)
		{
			return;
		}

		ImVec2 size = ImGui::GetIO().DisplaySize;
		ImDrawList* list = ImGui::GetForegroundDrawList();
		float height = size.y * 0.034f * Settings.HudScale, gap = height * 0.22f;
		ImVec2 position(size.x * Settings.HudX, size.y * Settings.HudY);
		int count = Settings.FlaskMax > 12 ? 12 : Settings.FlaskMax;

		for (int i = 0; i < count; i++)
		{
			DrawFlask(list, position, height, i < Flasks, alpha);
			position.x += height * 0.46f + gap;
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

	void IntDrag(const char* label, const char* section, const char* key, int* value, int min, int max)
	{
		ImGui::SetNextItemWidth(150.0f);
		ImGui::DragInt(label, value, 0.1f, min, max, "%d", ImGuiSliderFlags_AlwaysClamp);

		if (ImGui::IsItemDeactivatedAfterEdit())
		{
			cp::Config::SetInt(section, key, *value);
		}
	}

	void __cdecl RenderPanel(void*)
	{
		auto& s = Settings;
		Checkbox("Enabled", "General", "Enabled", &s.Enabled);
		ImGui::SameLine();
		Checkbox("Log heals", "General", "LogHeals", &s.LogHeals);

		ImGui::SeparatorText("Rum flasks");
		IntDrag("Flasks", "Rum", "Flasks", &s.FlaskMax, 1, 12);
		ImGui::SetNextItemWidth(150.0f);

		if (ImGui::InputScalar("Controller drink", ImGuiDataType_U32, &s.PadDrink, nullptr, nullptr, "%X", ImGuiInputTextFlags_CharsHexadecimal))
		{
			char text[16];
			sprintf_s(text, "0x%X", s.PadDrink);
			cp::Config::SetString("Rum", "PadDrink", text);
		}

		cp::Gui::HelpMarker("XInput button mask, every button held (combos work), 0 = none. D-pad up 1, down 2, left 4, right 8, Back 20, L3 40, R3 80, LB 100, RB 200, A 1000, B 2000, X 4000, Y 8000, LT 10000, RT 20000. The keyboard key is the Drink keybind.");
		FloatDrag("Heal per flask", "Rum", "Heal", &s.RumHeal, 0.01f, 0.0f, 1.0f);
		cp::Gui::HelpMarker("Fraction of max health.");
		FloatDrag("Cooldown", "Rum", "Cooldown", &s.RumCooldown, 0.1f, 0.0f, 60.0f, "%.1f s");
		Checkbox("Rum barrels refill", "Rum", "BarrelsRefill", &s.RumProps);
		ImGui::BeginDisabled(!s.RumProps);
		FloatDrag("Barrel distance", "Rum", "BarrelRadius", &s.RumPropRadius, 0.1f, 0.5f, 20.0f, "%.1f m");
		ImGui::EndDisabled();
		Checkbox("Ship's wheel refills", "Rum", "WheelRefill", &s.WheelRefill);
		ImGui::BeginDisabled(!s.WheelRefill);
		FloatDrag("Wheel cooldown", "Rum", "WheelCooldown", &s.WheelCooldown, 1.0f, 0.0f, 3600.0f, "%.0f s");
		ImGui::EndDisabled();
		IntDrag("Cargo rum per flask", "Rum", "CargoPerFlask", &s.CargoPerFlask, 0, 100);
		cp::Gui::HelpMarker("With no flask left, the drink key fills one from this much cargo rum. 0 = off.");
		Checkbox("Drink animation", "Rum", "Animation", &s.DrinkAnim);
		ImGui::BeginDisabled(!s.DrinkAnim);
		ImGui::SameLine();
		Checkbox("Bottle in hand", "Rum", "Bottle", &s.Bottle);
		Checkbox("Upper body only", "Rum", "SceneUpper", &s.SceneUpper);
		cp::Gui::HelpMarker("Edward keeps walking while he drinks. Takes effect on the next load.");
		FloatDrag("Animation speed", "Rum", "SceneSpeed", &s.SceneSpeed, 0.01f, 1.0f, 4.0f);
		cp::Gui::HelpMarker("1.57 = about 2 s.");
		ImGui::EndDisabled();

		ImGui::SeparatorText("Tavern and campfire");
		Checkbox("Tavern drink heals", "Tavern", "Enabled", &s.Tavern);
		ImGui::BeginDisabled(!s.Tavern);
		FloatDrag("Tavern heal", "Tavern", "Heal", &s.TavernHeal, 0.01f, 0.0f, 1.0f);
		ImGui::EndDisabled();
		Checkbox("Campfires heal", "Campfire", "Enabled", &s.Campfire);
		ImGui::BeginDisabled(!s.Campfire);
		FloatDrag("Campfire distance", "Campfire", "Radius", &s.CampfireRadius, 0.1f, 0.5f, 20.0f, "%.1f m");
		FloatDrag("Heal per second", "Campfire", "HealPerSecond", &s.CampfirePerSec, 0.001f, 0.0f, 1.0f, "%.3f");
		FloatDrag("Delay after a hit", "Campfire", "DelayAfterHit", &s.CampfireCombatDelay, 0.1f, 0.0f, 60.0f, "%.1f s");
		ImGui::EndDisabled();

		ImGui::SeparatorText("HUD");
		Checkbox("Show flasks", "Hud", "Enabled", &s.Hud);
		ImGui::BeginDisabled(!s.Hud);
		FloatDrag("##HudX", "Hud", "X", &s.HudX, 0.001f, 0.0f, 1.0f, "X: %.3f");
		ImGui::SameLine();
		FloatDrag("Position", "Hud", "Y", &s.HudY, 0.001f, 0.0f, 1.0f, "Y: %.3f");
		FloatDrag("Scale", "Hud", "Scale", &s.HudScale, 0.01f, 0.2f, 4.0f);
		FloatDrag("Fade after", "Hud", "FadeAfter", &s.HudFadeAfter, 0.1f, 0.0f, 60.0f, "%.1f s");
		cp::Gui::HelpMarker("Hides the flasks this long after the count last changed. 0 = always shown.");
		ImGui::EndDisabled();

		ImGui::SeparatorText("Status");

		if (!Health)
		{
			ImGui::TextDisabled("No player.");
		}
		else
		{
			ImGui::Text("Health %d / %d, flasks %d / %d", Life(Health), MaxLife(Health), static_cast<int>(Flasks), s.FlaskMax);
			ImGui::Text("Campfire %s, rum barrels %s", FireDistance >= 0 ? "near" : "-", RumDistance >= 0 ? "near" : "-");
			ImGui::Text("Scene drink %s", Scene::Ready() ? (Scene::Upper ? "ready, upper body" : "ready") : "not loaded yet");
		}

		ImGui::Text("%d campfire and rum props", PropCount);

		if (ImGui::Button("Log props near the player"))
		{
			InterlockedExchange(&ProbePending, 1);
		}

		cp::Gui::HelpMarker("Writes the meshes within 4 m to the log, to add rows to data\\Healing\\Props.txt.");
		FloatDrag("Hurt amount", "Test", "HurtAmount", &s.HurtAmount, 0.01f, 0.0f, 1.0f);
		cp::Gui::HelpMarker("For the Hurt keybind (unbound by default), never below 1 health.");
	}

	bool CheckGameBytes()
	{
		struct
		{
			uintptr_t Address;
			uint8_t Bytes[8];
			size_t Size;
		} checks[] =
		{
			{ SetLifeAddr, { 0x55, 0x8B, 0xEC, 0x56, 0x8B, 0xF1 }, 6 },
			{ InventoryCountAddr, { 0x55, 0x8B, 0xEC, 0x8B, 0x01, 0x85, 0xC0, 0x74 }, 8 },
			{ InventoryRemoveAddr, { 0x53, 0x8B, 0xDC, 0x83, 0xEC, 0x08 }, 6 },
			{ GetAIAddr, { 0x55, 0x8B, 0xEC, 0x8B, 0x45, 0x08, 0x85, 0xC0 }, 8 },
		};

		for (auto& check : checks)
		{
			if (!BytesAre(check.Address, check.Bytes, check.Size))
			{
				cp::LogError("Game code at %08X differs, not installed", static_cast<unsigned>(check.Address));

				return false;
			}
		}

		return true;
	}
}

bool ModuleLoad()
{
	LoadSettings();
	LoadProps();

	if (!CheckGameBytes())
	{
		return false;
	}

	HumanUpdateOriginal = reinterpret_cast<uintptr_t>(cp::Patch::Call(HumanUpdateCallAddr, &HumanUpdateStub));

	if (!HumanUpdateOriginal)
	{
		cp::LogError("Human update hook not installed");

		return false;
	}

	uint32_t hook = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&DrinkExecuteHook));

	if (!cp::Patch::Bytes(DrinkSlotAddr, { 0x70, 0x51, 0x5C, 0x01 },
		{ static_cast<uint8_t>(hook), static_cast<uint8_t>(hook >> 8), static_cast<uint8_t>(hook >> 16), static_cast<uint8_t>(hook >> 24) }))
	{
		cp::LogWarning("Tavern drink hook not installed");
	}

	if (!cp::Patch::Jump(HelmSetAddr, 6, &HelmSetStub, { 0x55, 0x8B, 0xEC, 0x8B, 0x45, 0x08 }))
	{
		cp::LogWarning("Ship's wheel hook not installed");
	}

	cp::Gui::AddKeybind("Drink", 'O', DrinkKey);
	cp::Gui::AddKeybind("Hurt", 0, HurtKey);
	cp::Gui::AddPanel("Healing", RenderPanel);
	cp::Gui::AddOverlay(RenderOverlay);

	cp::Log("Installed");

	return true;
}
