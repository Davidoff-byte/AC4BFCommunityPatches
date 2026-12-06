#pragma once

// Shared between the PhysX module's files

#include <CommunityPatches/Module.h>
#include <Windows.h>

namespace PhysX
{
	// scimitar::g_AppliedGraphicsOptions, +0x34 is the PhysX level (0 off, 3 High)
	constexpr uintptr_t AppliedGraphicsOptionsAddr = 0x2ACC190;

	inline int GetPhysXLevel()
	{
		return *reinterpret_cast<int*>(AppliedGraphicsOptionsAddr + 0x34);
	}

	// Resolution APEX smoke and fire are drawn at
	enum SmokeResolutionMode
	{
		// far half quarter, near half half resolution
		SmokeResolutionGame = 0,
		SmokeResolutionHalf = 1,
		SmokeResolutionFull = 2,
	};

	// [PhysX]
	struct SyncSettings
	{
		bool CachedWorldSync = true;
		bool SyncBudget = false;
		float SyncBudgetMilliseconds = 1.0f;
		int SyncTriangleBudget = 2000;
		bool CookingCache = true;
		bool LogCookingStats = false;
	};

	// [PhysXEffects]
	struct EffectSettings
	{
		bool Enabled = true;
		bool FireAtAllLevels = false;
		bool LogParticleSystems = false;
		bool ApexDebugLog = false;
		int MaxEffectsPerSecond = 40;
		int MaxActiveEffects = 60;
		float SpawnDistance = 30.0f;
		float FadeStartDistance = 1.0f;
		float FadeEndDistance = 30.0f;
		int SmokeResolution = SmokeResolutionFull;
	};

	inline SyncSettings SyncToggles;
	inline EffectSettings EffectToggles;

	namespace WorldSync
	{
		void Install();
	}

	namespace Cache
	{
		// Installs the cooking cache once ApexParticles_x86.dll is loaded, called every physics frame
		void EnsureInstalled();
		void LogStats();
	}

	namespace Effects
	{
		void Install();
		void LoadConfig();
		void UpdateDistances();
	}
}
