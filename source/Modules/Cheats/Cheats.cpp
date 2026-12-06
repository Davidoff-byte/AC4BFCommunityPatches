// Player cheats and gameplay tweaks. Ported from AC4Tweaker's Player.cpp, Unlocks.cpp, CLAssassinHook.cpp, the time scale
// part of Game.cpp and the Player and Ship tabs of its GUI. Every cheat is off by default.

#include <CommunityPatches/Module.h>
#include <AC4/Global.h>
#include <AC4/ACHook.h>
#include <AC4/CLAssassin.h>
#include <AC4/DebugTask.h>
#include <AC4/PadManager.h>
#include <AC4/ObjectBlockAllocator.h>
#include <AC4/ActionSetPlayerEntityBuilder.h>
#include <AC4/Scimitar/LoadingThread.h>
#include <AC4/Scimitar/World/World.h>
#include <AC4/Scimitar/Entity/Entity.h>
#include <AC4/Scimitar/Entity/AI/Human.h>
#include <AC4/Scimitar/Entity/AI/AIEntityHelper.h>
#include <AC4/Scimitar/Entity/Components/AIComponent.h>
#include <Windows.h>
#include <cfloat>

CP_MODULE("Cheats", "1.0.0", CP_CATEGORY_DEVELOPER, "Player cheats (noclip, infinite health and resources), slow motion, cosmetic unlocks and ship rear cannons")

namespace
{
	constexpr uintptr_t HealthAddr = 0x115AD07;
	constexpr size_t HealthSize = 0x6;
	uintptr_t HealthJumpBack = HealthAddr + HealthSize;

	constexpr uintptr_t ResourceAddAddr = 0x11A1F3D;
	constexpr size_t ResourceAddSize = 0x5;
	uintptr_t ResourceAddJumpBack = ResourceAddAddr + ResourceAddSize;

	constexpr uintptr_t ResourceSubAddr = 0x11A1F6F;
	constexpr size_t ResourceSubSize = 0x5;
	uintptr_t ResourceSubJumpBack = ResourceSubAddr + ResourceSubSize;

	constexpr uintptr_t HumanUpdateAddr = 0x16FAACD;
	constexpr size_t HumanUpdateSize = 0x6;
	uintptr_t HumanUpdateJumpBack = HumanUpdateAddr + HumanUpdateSize;

	constexpr uintptr_t CLAssassinUpdateAddr = 0x1809F19;
	constexpr size_t CLAssassinUpdateSize = 0x5;
	uintptr_t CLAssassinUpdateJumpBack = CLAssassinUpdateAddr + CLAssassinUpdateSize;

	constexpr uintptr_t GameSpeedAddr = 0xA047EA;
	constexpr size_t GameSpeedSize = 0x6;
	uintptr_t GameSpeedJumpBack = GameSpeedAddr + GameSpeedSize;
	constexpr uintptr_t ClockTicksPerMsAddr = 0x4DD3E80;

	constexpr uintptr_t RearCannonsAddr = 0x195B03F;
	constexpr size_t RearCannonsSize = 0x8;
	uintptr_t RearCannonsJumpBack = RearCannonsAddr + RearCannonsSize;
	uintptr_t RearCannonsTaken = 0x195B05D;

	constexpr uintptr_t DecreaseWantedLevelFunc = 0x13989B0;
	constexpr uintptr_t IncreaseWantedLevelFunc = 0x1398990;
	constexpr uintptr_t ChangeNotorietyLevelFunc = 0x13C9FE0;
	constexpr uintptr_t NotorietyManagerAddr = 0x4DECBE0;
	constexpr uintptr_t WorldGetPlayerFunc = 0x70E810;

	struct Settings
	{
		bool InfiniteHealth = false;
		bool InfiniteMoney = false;
		bool InfiniteWood = false;
		bool InfiniteMetal = false;
		bool InfiniteCloth = false;
		bool InfiniteSmokeBombs = false;
		bool InfiniteBullets = false;
		bool InfiniteSleepDarts = false;
		bool InfiniteBerserkDarts = false;
		bool InfiniteRopeDarts = false;
		bool InfiniteHarpoons = false;
		bool InfiniteThrowingKnives = false;
		bool EnableRearCannons = false;
		bool UnlockAllCosmetics = false;
		float TimeScale = 0.01f;
	} Settings;

	struct State
	{
		bool SlowMo = false;
		uint32_t SlowMoTicksPerMs = 10000;
		bool InDebugContext = false;
		uintptr_t CLAssassin = 0;
	} State;

	namespace Requests
	{
		volatile LONG ToggleNoclip = 0;
		volatile LONG ToggleHood = 0;
		volatile LONG ToggleCrouch = 0;
		volatile LONG IncreaseWantedLevel = 0;
		volatile LONG DecreaseWantedLevel = 0;
		// -1 is none
		volatile LONG SetWantedLevel = -1;
		volatile LONG Outfit = -1;
	}

	struct OutfitEntry
	{
		uint64_t ID;
		const char* Name;
	};

	// Maybe we can build this list from the Outfit mapping from ProgressionManager
	const OutfitEntry Outfits[] = {
		{ 11821907168, "Default" },
		{ 45806627405, "Altair" },
		{ 40580630672, "Captain Drake" },
		{ 40580630700, "Captain Morgan" },
		{ 41248197769, "Cloak 1" },
		{ 41248197847, "Cloak 2" },
		{ 41248197841, "Cloak 3" },
		{ 45806627570, "Connor" },
		{ 45806627434, "Ezio" },
		{ 35417784240, "Flash Back 1" },
		{ 40082293678, "Flash Back 2" },
		{ 32235282346, "Foreigner" },
		{ 40580630679, "Haytham" },
		{ 40580630686, "Hunter" },
		{ 38189378033, "Legend" },
		{ 33792577160, "Marooned" },
		{ 40580630714, "Mayan 1st Civilization" },
		{ 40580630721, "Poacher" },
		{ 41248197817, "Regular 1" },
		{ 41248197835, "Regular 2" },
		{ 41248197829, "Regular 3" },
		{ 41248197823, "Regular 4" },
		{ 40580630707, "Shark Hunter" },
		{ 31435962304, "Simple Sailor" },
		{ 40580630658, "Stealth" },
		{ 40580630665, "Stede Bonnet" },
		{ 26085355659, "Swim" },
		{ 40580630643, "Templar Armor" },
		{ 30976163456, "Walpole" },
		{ 41248197853, "Walpole 1" },
		{ 41248197865, "Walpole 2" },
		{ 41248197859, "Walpole 3" },
		{ 40580630693, "Whaler" },
		{ 28590678566, "Present Day" },
		{ 29595990948, "Aveline" },
	};

	constexpr int OutfitCount = sizeof(Outfits) / sizeof(Outfits[0]);

	namespace Player
	{
		Entity* GetPlayer()
		{
			World* world = World::GetCurrentWorld();

			if (!world)
			{
				return nullptr;
			}

			return reinterpret_cast<Entity*>(Hook::CallClassMethod<int, World*>(WorldGetPlayerFunc, world));
		}

		Human* GetHuman()
		{
			return reinterpret_cast<Human*>(AIEntityHelper::GetHuman(reinterpret_cast<int>(GetPlayer())));
		}

		BhvAssassin* GetBhvAssassin()
		{
			Entity* player = GetPlayer();

			if (player)
			{
				return static_cast<BhvAssassin*>(player->GetBehaviorComponent());
			}

			return nullptr;
		}

		bool IsInDebugContext(Human* human)
		{
			return human && human->GetCurrentContextID(1) == 3;
		}

		void ToggleNoclip(Human* human)
		{
			BhvAssassin* bhv = GetBhvAssassin();

			if (!bhv)
			{
				return;
			}

			if (IsInDebugContext(human))
			{
				bhv->SwitchActorToGameMode();
			}
			else
			{
				bhv->SwitchActorToDebugMode(false);
			}
		}

		void ToggleHood(Human* human)
		{
			human->SetHasHood(true);

			if ((int)human->GetHoodState() == HumanData::HoodState_HoodDown)
			{
				human->PutHoodUp(false, false, 0);
			}
			else
			{
				human->PutHoodDown(false, false, 0);
			}

			human->SetHasHood(false);
		}

		void ToggleCrouch(Human* human)
		{
			human->SetIsCrouched(!human->GetIsCrouched());
		}

		void SetWantedLevel(int value)
		{
			int notorietyManager = *reinterpret_cast<int*>(NotorietyManagerAddr);

			if (!notorietyManager)
			{
				cp::LogWarning("Failed to update wanted level.");
				return;
			}

			int notorietyLogic = *reinterpret_cast<int*>(notorietyManager + 0xC);

			if (!notorietyLogic)
			{
				cp::LogWarning("Failed to update wanted level.");
				return;
			}

			Hook::CallClassMethod<int*, int, int, int, int>(ChangeNotorietyLevelFunc, notorietyLogic, value, 1, 1);
			cp::Log("Set wanted level to: %d", value);
		}

		bool SwapPlayerEntityBuilder(uint64_t id)
		{
			int entityBuilder = LoadingThread::LoadFile(id, false);

			if (!entityBuilder)
			{
				return false;
			}

			World* world = World::GetCurrentWorld();

			if (!world)
			{
				return false;
			}

			int worldHandle = world->GetHandle();

			if (!worldHandle)
			{
				return false;
			}

			int hash = Global::GetCRC32("ActionSetPlayerEntityBuilder");
			int object = ObjectBlockAllocator::CreateObject(hash, id - hash, 0);

			if (!object)
			{
				return false;
			}

			ActionSetPlayerEntityBuilder* action = reinterpret_cast<ActionSetPlayerEntityBuilder*>(object);
			action->EntityBuilderHandle = entityBuilder;
			action->WorldHandle = worldHandle;
			action->unk05 = 0;
			action->unk07 = 0;
			action->unk08 = 1;
			action->unk09 = 1;
			action->unk10 = 0;

			action->HandleBuilderActionSet();

			return true;
		}

		void PrintTransform()
		{
			Entity* player = GetPlayer();

			if (!player)
			{
				return;
			}

			const HookMath::Transform& m = player->m_GlobalMatrix;

			cp::Log("Player Transform:\n%f\t%f\t%f\t%f\n%f\t%f\t%f\t%f\n%f\t%f\t%f\t%f\n%f\t%f\t%f\t%f",
				m.M11, m.M12, m.M13, m.M14,
				m.M21, m.M22, m.M23, m.M24,
				m.M31, m.M32, m.M33, m.M34,
				m.M41, m.M42, m.M43, m.M44);
		}
	}

	// Most of these have to run on a game thread otherwise the game crashes, hooking Human::Update is the easiest
	void __cdecl OnHumanUpdate(Human* human)
	{
		Entity* player = Player::GetPlayer();

		if (!player || reinterpret_cast<Human*>(AIEntityHelper::GetHuman(reinterpret_cast<int>(player))) != human)
		{
			return;
		}

		if (InterlockedExchange(&Requests::ToggleNoclip, 0))
		{
			Player::ToggleNoclip(human);
		}

		if (InterlockedExchange(&Requests::ToggleHood, 0))
		{
			Player::ToggleHood(human);
		}

		if (InterlockedExchange(&Requests::ToggleCrouch, 0))
		{
			Player::ToggleCrouch(human);
		}

		if (InterlockedExchange(&Requests::IncreaseWantedLevel, 0))
		{
			Hook::CallCdeclMethod<int, int, int>(IncreaseWantedLevelFunc, 1, reinterpret_cast<int>(player));
		}

		if (InterlockedExchange(&Requests::DecreaseWantedLevel, 0))
		{
			Hook::CallCdeclMethod<int, int, int>(DecreaseWantedLevelFunc, 1, reinterpret_cast<int>(player));
		}

		LONG wantedLevel = InterlockedExchange(&Requests::SetWantedLevel, -1);

		if (wantedLevel >= 0)
		{
			Player::SetWantedLevel(wantedLevel);
		}

		LONG outfit = InterlockedExchange(&Requests::Outfit, -1);

		if (outfit >= 0 && outfit < OutfitCount && !Player::SwapPlayerEntityBuilder(Outfits[outfit].ID))
		{
			cp::LogWarning("Couldn't switch the outfit to %s", Outfits[outfit].Name);
		}

		State.InDebugContext = Player::IsInDebugContext(human);
	}

	void __declspec(naked) HumanUpdate()
	{
		__asm
		{
			pushad
			push esi
			call OnHumanUpdate
			add esp, 0x4
			popad

			mov ecx, [esi + 0x108]
			jmp HumanUpdateJumpBack
		}
	}

	void __declspec(naked) Health()
	{
		__asm
		{
			cmp Settings.InfiniteHealth, 0
			je Original
			mov ax, [esi + 0x5E]

		Original:
			mov [esi + 0x5C], ax
			test edi, edi
			jmp HealthJumpBack
		}
	}

	uint32_t __cdecl AdjustResource(uint32_t type, uint32_t value)
	{
		switch (type)
		{
		case 1:
			return Settings.InfiniteMoney ? 999999 : value;
		case 5:
			return Settings.InfiniteSmokeBombs ? 15 : value;
		case 8:
			return Settings.InfiniteThrowingKnives ? 1 : value;
		case 11:
			return Settings.InfiniteBullets ? 30 : value;
		case 32:
			return Settings.InfiniteRopeDarts ? 15 : value;
		case 35:
			return Settings.InfiniteSleepDarts ? 15 : value;
		case 36:
			return Settings.InfiniteBerserkDarts ? 15 : value;
		case 41:
			return Settings.InfiniteWood ? 2000 : value;
		case 42:
			return Settings.InfiniteMetal ? 2000 : value;
		case 43:
			return Settings.InfiniteCloth ? 2000 : value;
		case 65:
			return Settings.InfiniteHarpoons ? 40 : value;
		default:
			return value;
		}
	}

	void __declspec(naked) ResourceAdd()
	{
		__asm
		{
			push eax
			push edx
			push ecx
			push edi
			call AdjustResource
			add esp, 0x8
			mov ecx, eax
			pop edx
			pop eax

			mov [esi + 0xC], ecx
			pop esi
			pop ebp
			jmp ResourceAddJumpBack
		}
	}

	void __declspec(naked) ResourceSub()
	{
		__asm
		{
			push ecx
			push edx
			push eax
			push edi
			call AdjustResource
			add esp, 0x8
			pop edx
			pop ecx

			mov [ecx + 0xC], eax
			mov al, 1
			jmp ResourceSubJumpBack
		}
	}

	void __declspec(naked) CLAssassinUpdate()
	{
		__asm
		{
			cmp dword ptr [ecx], 0x026896C8
			jne Original
			mov State.CLAssassin, ecx

		Original:
			mov ecx, [ecx + 0x5C]
			mov edx, [ecx]
			jmp CLAssassinUpdateJumpBack
		}
	}

	void __declspec(naked) GameSpeed()
	{
		__asm
		{
			cmp State.SlowMo, 0
			je Original
			mov edx, State.SlowMoTicksPerMs
			jmp GameSpeedJumpBack

		Original:
			mov edx, dword ptr ds:[0x04DD3E80]
			jmp GameSpeedJumpBack
		}
	}

	void __declspec(naked) RearCannons()
	{
		__asm
		{
			cmp ecx, 0x1E00
			je Taken
			cmp Settings.EnableRearCannons, 0
			jne Taken
			jmp RearCannonsJumpBack

		Taken:
			jmp RearCannonsTaken
		}
	}

	namespace Unlocks
	{
		constexpr uintptr_t Check1Addr = 0x159F761;
		constexpr size_t Check1Size = 0x6;
		uintptr_t Check1JumpBack = Check1Addr + Check1Size;
		uintptr_t Check1Unlocked = 0x159F788;

		constexpr uintptr_t Check2Addr = 0x1B09F41;
		constexpr size_t Check2Size = 0x6;
		uintptr_t Check2JumpBack = Check2Addr + Check2Size;
		uintptr_t Check2Unlocked = 0x1B09F75;

		constexpr uintptr_t Check3Addr = 0x13AE268;
		constexpr size_t Check3Size = 0x9;
		uintptr_t Check3JumpBack = Check3Addr + Check3Size;
		uintptr_t Check3Locked = 0x13AE244;

		constexpr uintptr_t Check4Addr = 0x12E7E7E;
		constexpr size_t Check4Size = 0x6;
		uintptr_t Check4JumpBack = Check4Addr + Check4Size;
		uintptr_t Check4Unlocked = 0x12E7F00;

		void __declspec(naked) Check1()
		{
			__asm
			{
				cmp Settings.UnlockAllCosmetics, 0
				jne Unlocked
				cmp byte ptr [ebx + 0x38], 0
				je Unlocked
				jmp Check1JumpBack

			Unlocked:
				jmp Check1Unlocked
			}
		}

		void __declspec(naked) Check2()
		{
			__asm
			{
				cmp Settings.UnlockAllCosmetics, 0
				jne Unlocked
				cmp byte ptr [eax + 0x38], 0
				je Unlocked
				jmp Check2JumpBack

			Unlocked:
				jmp Check2Unlocked
			}
		}

		void __declspec(naked) Check3()
		{
			__asm
			{
				cmp Settings.UnlockAllCosmetics, 0
				jne Unlocked
				cmp byte ptr [ecx + 0x38], 0
				lea ecx, [ebp + 0xC]
				jne Locked
				jmp Check3JumpBack

			Locked:
				jmp Check3Locked

			Unlocked:
				lea ecx, [ebp + 0xC]
				jmp Check3JumpBack
			}
		}

		void __declspec(naked) Check4()
		{
			__asm
			{
				je Unlocked
				cmp Settings.UnlockAllCosmetics, 0
				jne Unlocked
				jmp Check4JumpBack

			Unlocked:
				jmp Check4Unlocked
			}
		}

		bool Install()
		{
			bool installed = cp::Patch::Jump(Check1Addr, Check1Size, &Check1, { 0x80, 0x7B, 0x38, 0x00, 0x74, 0x21 });
			installed &= cp::Patch::Jump(Check2Addr, Check2Size, &Check2, { 0x80, 0x78, 0x38, 0x00, 0x74, 0x2E });
			installed &= cp::Patch::Jump(Check3Addr, Check3Size, &Check3, { 0x80, 0x79, 0x38, 0x00, 0x8D, 0x4D, 0x0C, 0x75, 0xD3 });
			installed &= cp::Patch::Jump(Check4Addr, Check4Size, &Check4, { 0x0F, 0x84, 0x7C, 0x00, 0x00, 0x00 });

			return installed;
		}
	}

	void UpdateGameSpeed()
	{
		if (Settings.TimeScale < 0.00000465671287f)
		{
			Settings.TimeScale = 0.00000465671287f;
		}

		uint32_t ticksPerMs = *reinterpret_cast<uint32_t*>(ClockTicksPerMsAddr);

		if (ticksPerMs == 0 || ticksPerMs == 0xFFFFFFFF)
		{
			ticksPerMs = 10000;
		}

		double speed = (double)ticksPerMs / Settings.TimeScale;

		if (speed < 1.0)
		{
			speed = 1.0;
		}
		else if (speed > (double)0x7FFFFFFF)
		{
			speed = (double)0x7FFFFFFF;
		}

		State.SlowMoTicksPerMs = (uint32_t)speed;
	}

	void SetSlowMo(bool enabled)
	{
		UpdateGameSpeed();
		State.SlowMo = enabled;
	}

	void __cdecl ToggleNoclipKey(void*)
	{
		InterlockedExchange(&Requests::ToggleNoclip, 1);
	}

	void __cdecl ToggleHoodKey(void*)
	{
		InterlockedExchange(&Requests::ToggleHood, 1);
	}

	void __cdecl ToggleCrouchKey(void*)
	{
		InterlockedExchange(&Requests::ToggleCrouch, 1);
	}

	void __cdecl ToggleTimeScaleKey(void*)
	{
		SetSlowMo(!State.SlowMo);
	}

	void __cdecl PrintPlayerTransformKey(void*)
	{
		Player::PrintTransform();
	}

	void Checkbox(const char* label, bool* value, const char* section, const char* key)
	{
		if (ImGui::Checkbox(label, value))
		{
			cp::Config::SetBool(section, key, *value);
		}
	}

	void __cdecl RenderPanel(void*)
	{
		const float column = 215.0f;

		ImGui::SeparatorText("Player");

		Checkbox("God Mode", &Settings.InfiniteHealth, "Player", "InfiniteHealth");
		ImGui::SameLine(column);
		Checkbox("Infinite Money", &Settings.InfiniteMoney, "Player", "InfiniteMoney");
		ImGui::SameLine(column * 2.0f);
		Checkbox("Infinite Smoke Bombs", &Settings.InfiniteSmokeBombs, "Player", "InfiniteSmokeBombs");

		Checkbox("Infinite Bullets", &Settings.InfiniteBullets, "Player", "InfiniteBullets");
		ImGui::SameLine(column);
		Checkbox("Infinite Sleep Darts", &Settings.InfiniteSleepDarts, "Player", "InfiniteSleepDarts");
		ImGui::SameLine(column * 2.0f);
		Checkbox("Infinite Berserk Darts", &Settings.InfiniteBerserkDarts, "Player", "InfiniteBerserkDarts");

		Checkbox("Infinite Rope Darts", &Settings.InfiniteRopeDarts, "Player", "InfiniteRopeDarts");
		ImGui::SameLine(column);
		Checkbox("Infinite Throwing Knives", &Settings.InfiniteThrowingKnives, "Player", "InfiniteThrowingKnives");
		ImGui::SameLine(column * 2.0f);
		Checkbox("Infinite Harpoons", &Settings.InfiniteHarpoons, "Player", "InfiniteHarpoons");

		Checkbox("Infinite Wood", &Settings.InfiniteWood, "Player", "InfiniteWood");
		ImGui::SameLine(column);
		Checkbox("Infinite Metal", &Settings.InfiniteMetal, "Player", "InfiniteMetal");
		ImGui::SameLine(column * 2.0f);
		Checkbox("Infinite Cloth", &Settings.InfiniteCloth, "Player", "InfiniteCloth");

		if (ImGui::Button("Toggle noclip"))
		{
			InterlockedExchange(&Requests::ToggleNoclip, 1);
		}

		cp::Gui::Tooltip("Switches between the game's ghost mode and normal play. Also on the ToggleNoclip key (F9).");

		ImGui::SameLine();

		if (ImGui::Button("Toggle hood"))
		{
			InterlockedExchange(&Requests::ToggleHood, 1);
		}

		cp::Gui::Tooltip("Makes Edward put the hood up or down.");

		ImGui::SameLine();

		if (ImGui::Button("Toggle crouch"))
		{
			InterlockedExchange(&Requests::ToggleCrouch, 1);
		}

		cp::Gui::Tooltip("Makes Edward crouch.");

		ImGui::SameLine();

		if (ImGui::Button("Print transform"))
		{
			Player::PrintTransform();
		}

		cp::Gui::Tooltip("Prints the player's transform matrix to the log.");

		ImGui::SeparatorText("Wanted level");

		if (ImGui::Button("Increase"))
		{
			InterlockedExchange(&Requests::IncreaseWantedLevel, 1);
		}

		ImGui::SameLine();

		if (ImGui::Button("Decrease"))
		{
			InterlockedExchange(&Requests::DecreaseWantedLevel, 1);
		}

		ImGui::SameLine();

		static int wantedLevel = 0;

		ImGui::SetNextItemWidth(ImGui::GetFontSize() * 8.0f);
		ImGui::InputInt("##WantedLevel", &wantedLevel);

		if (wantedLevel < 0)
		{
			wantedLevel = 0;
		}

		ImGui::SameLine();

		if (ImGui::Button("Set"))
		{
			InterlockedExchange(&Requests::SetWantedLevel, wantedLevel);
		}

		ImGui::SeparatorText("Outfit");

		static int outfitIndex = -1;
		ImGui::SetNextItemWidth(300.0f);

		if (ImGui::BeginCombo("Override outfit", outfitIndex >= 0 ? Outfits[outfitIndex].Name : ""))
		{
			for (int i = 0; i < OutfitCount; i++)
			{
				if (ImGui::Selectable(Outfits[i].Name, i == outfitIndex))
				{
					outfitIndex = i;
					InterlockedExchange(&Requests::Outfit, i);
				}
			}

			ImGui::EndCombo();
		}

		ImGui::SeparatorText("Unlocks");

		Checkbox("Unlock all cosmetics", &Settings.UnlockAllCosmetics, "Unlocks", "UnlockAllCosmetics");
		cp::Gui::Tooltip("Enable this before loading a save file.\nEnabling this after loading a save file will crash the game.");

		ImGui::SeparatorText("Time scale");

		if (ImGui::Checkbox("##SlowMo", &State.SlowMo))
		{
			SetSlowMo(State.SlowMo);
		}

		cp::Gui::Tooltip("Toggle game speed. Also on the ToggleTimeScale key (F6).");

		ImGui::SameLine();
		ImGui::SetNextItemWidth(273.0f);

		if (ImGui::DragFloat("Time Scale", &Settings.TimeScale, 0.01f, 0.0f, FLT_MAX))
		{
			UpdateGameSpeed();
		}

		if (ImGui::IsItemDeactivatedAfterEdit())
		{
			cp::Config::SetFloat("Game", "TimeScale", Settings.TimeScale);
		}

		cp::Gui::HelpMarker("Game speed while slow motion is on, 1 is normal speed.\nClick and drag to edit value.\nHold SHIFT/ALT for faster/slower edit.\nDouble-click or CTRL+click to input value.");

		ImGui::SeparatorText("Ship");

		Checkbox("Enable ship rear cannons", &Settings.EnableRearCannons, "Player", "EnableRearCannons");
		cp::Gui::Tooltip("Allows you to use rear cannons and travel speed at the same time.");
	}

	void __cdecl RenderCheatsOverlay(void*)
	{
		CLAssassin* clAssassin = reinterpret_cast<CLAssassin*>(State.CLAssassin);

		if (!clAssassin || !State.InDebugContext)
		{
			return;
		}

		DebugTask* debugTask = clAssassin->DebugTask;

		if (!debugTask || !debugTask->m_Display_CheatCodes)
		{
			return;
		}

		if (debugTask->m_DebugPageIndex < 0 || debugTask->m_DebugPageIndex >= debugTask->m_DebugShortcuts.GetSize())
		{
			return;
		}

		SmallArray<DebugShortcut*>* shortcuts = debugTask->m_DebugShortcuts.GetElement(debugTask->m_DebugPageIndex);

		if (!shortcuts)
		{
			return;
		}

		ImVec2 size = ImGui::GetIO().DisplaySize;

		ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
		ImGui::SetNextWindowSize(size);

		ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize |
			ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoBringToFrontOnFocus |
			ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing;

		if (!ImGui::Begin("##GhostModeCheatsViewport", nullptr, flags))
		{
			ImGui::End();
			return;
		}

		const ImVec4 headerColor(0.937254f, 0.0f, 0.937254f, 1.0f);
		const ImVec4 cheatColor(0.607843f, 0.756862f, 0.807843f, 1.0f);
		float margin = 0.074218f * size.x;

		ImGui::SetCursorPos(ImVec2(margin, 0.13888888f * size.y));
		ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(10.0f, 0.0f));
		ImGui::AlignTextToFramePadding();
		ImGui::TextColored(headerColor, "[More cheats available --- Page [%d/%d] --- press A and use the left stick or the D-Pad to scroll or switch pages]", debugTask->m_DebugPageIndex + 1, debugTask->m_DebugShortcuts.GetSize());

		ImGui::Columns(2, nullptr, false);

		for (int i = 0; i < shortcuts->GetSize(); i++)
		{
			DebugShortcut* shortcut = *shortcuts->GetElement(i);

			if (!shortcut)
			{
				continue;
			}

			ImVec2 pos = ImGui::GetCursorPos();
			ImGui::SetCursorPos(ImVec2(ImGui::GetColumnIndex() == 0 ? margin : size.x * 0.5f, pos.y));
			ImGui::AlignTextToFramePadding();

			// The shortcut's callback appends its current value (on/off, amounts) to the display string
			char* value = nullptr;
			Hook::CallCdeclMethod<void, GhostModeShortcutInfo, void*, char**>(reinterpret_cast<unsigned long>(shortcut->m_CallbackFunction), GhostModeShortcut_AppendToDisplayString, shortcut->m_DataPtr, &value);

			ImGui::TextColored(cheatColor, "[%s][%s][%s]: %s%s", Pad::GetPadButtonText(shortcut->m_ComboButtons[0]), Pad::GetPadButtonText(shortcut->m_ComboButtons[1]),
				Pad::GetPadButtonText(shortcut->m_ComboButtons[2]), shortcut->m_DisplayString.c_str(), value ? value : "");
			ImGui::NextColumn();
		}

		ImGui::Columns(1);

		ImVec2 pos = ImGui::GetCursorPos();
		ImGui::SetCursorPos(ImVec2(margin, pos.y));
		ImGui::AlignTextToFramePadding();
		ImGui::TextColored(headerColor, "[More cheats available --- Page [%d/%d] --- press A and use the left stick or the D-Pad to scroll or switch pages]", debugTask->m_DebugPageIndex + 1, debugTask->m_DebugShortcuts.GetSize());

		ImGui::PopStyleVar();
		ImGui::End();
	}
}

bool ModuleLoad()
{
	Settings.InfiniteHealth = cp::Config::GetBool("Player", "InfiniteHealth", false);
	Settings.InfiniteMoney = cp::Config::GetBool("Player", "InfiniteMoney", false);
	Settings.InfiniteWood = cp::Config::GetBool("Player", "InfiniteWood", false);
	Settings.InfiniteMetal = cp::Config::GetBool("Player", "InfiniteMetal", false);
	Settings.InfiniteCloth = cp::Config::GetBool("Player", "InfiniteCloth", false);
	Settings.InfiniteSmokeBombs = cp::Config::GetBool("Player", "InfiniteSmokeBombs", false);
	Settings.InfiniteBullets = cp::Config::GetBool("Player", "InfiniteBullets", false);
	Settings.InfiniteSleepDarts = cp::Config::GetBool("Player", "InfiniteSleepDarts", false);
	Settings.InfiniteBerserkDarts = cp::Config::GetBool("Player", "InfiniteBerserkDarts", false);
	Settings.InfiniteRopeDarts = cp::Config::GetBool("Player", "InfiniteRopeDarts", false);
	Settings.InfiniteHarpoons = cp::Config::GetBool("Player", "InfiniteHarpoons", false);
	Settings.InfiniteThrowingKnives = cp::Config::GetBool("Player", "InfiniteThrowingKnives", false);
	Settings.EnableRearCannons = cp::Config::GetBool("Player", "EnableRearCannons", false);
	Settings.UnlockAllCosmetics = cp::Config::GetBool("Unlocks", "UnlockAllCosmetics", false);
	Settings.TimeScale = cp::Config::GetFloat("Game", "TimeScale", 0.01f);

	if (!cp::Patch::Jump(HumanUpdateAddr, HumanUpdateSize, &HumanUpdate, { 0x8B, 0x8E, 0x08, 0x01, 0x00, 0x00 }))
	{
		return false;
	}

	if (!cp::Patch::Jump(HealthAddr, HealthSize, &Health, { 0x66, 0x89, 0x46, 0x5C, 0x85, 0xFF }))
	{
		cp::LogWarning("Infinite health not installed");
	}

	if (!cp::Patch::Jump(ResourceAddAddr, ResourceAddSize, &ResourceAdd, { 0x89, 0x4E, 0x0C, 0x5E, 0x5D }) ||
		!cp::Patch::Jump(ResourceSubAddr, ResourceSubSize, &ResourceSub, { 0x89, 0x41, 0x0C, 0xB0, 0x01 }))
	{
		cp::LogWarning("Infinite resources not (fully) installed");
	}

	if (!cp::Patch::Jump(CLAssassinUpdateAddr, CLAssassinUpdateSize, &CLAssassinUpdate, { 0x8B, 0x49, 0x5C, 0x8B, 0x11 }))
	{
		cp::LogWarning("Ghost mode cheat list not installed");
	}

	if (!cp::Patch::Jump(GameSpeedAddr, GameSpeedSize, &GameSpeed, { 0x8B, 0x15, 0x80, 0x3E, 0xDD, 0x04 }))
	{
		cp::LogWarning("Time scale not installed");
	}

	if (!cp::Patch::Jump(RearCannonsAddr, RearCannonsSize, &RearCannons, { 0x81, 0xF9, 0x00, 0x1E, 0x00, 0x00, 0x74, 0x16 }))
	{
		cp::LogWarning("Rear cannons cheat not installed");
	}

	if (!Unlocks::Install())
	{
		cp::LogWarning("Unlock all cosmetics not (fully) installed");
	}

	cp::Gui::AddKeybind("ToggleNoclip", VK_F9, ToggleNoclipKey);
	cp::Gui::AddKeybind("ToggleHood", 'H', ToggleHoodKey);
	cp::Gui::AddKeybind("ToggleCrouch", 'C', ToggleCrouchKey);
	cp::Gui::AddKeybind("ToggleTimeScale", VK_F6, ToggleTimeScaleKey);
	cp::Gui::AddKeybind("PrintPlayerTransform", VK_F2, PrintPlayerTransformKey);

	cp::Gui::AddPanel("Cheats", RenderPanel);
	cp::Gui::AddOverlay(RenderCheatsOverlay);

	return true;
}
