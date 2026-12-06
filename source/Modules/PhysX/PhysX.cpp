// PhysX (APEX) performance fixes and extra PhysX effects. Ported from AC4Tweaker's PhysX.cpp, PhysXCache.cpp and
// PhysXEffects.cpp. Mostly vibe-coded.
//
// WorldSync.cpp: the game hands the entire Havok world to the APEX turbulence manager every physics frame, the cached
// sync only hands it newly streamed in bodies, optionally spread over several frames.
// Cache.cpp: PhysX triangle meshes cooked for the turbulence manager are saved to cache\PhysXCache.bin and reused
// instead of cooking them again, which stalls the render thread.
// Effects.cpp: extra APEX smoke and fire effects for the particle systems listed in data\PhysXEffects.txt (ship
// cannons among them), configurable effect distances, and full resolution APEX smoke.

#include "PhysX.h"

CP_MODULE("PhysX", "1.0.0", CP_CATEGORY_GRAPHICS, "PhysX streaming stutter fixes, a cooking cache, extra PhysX smoke and fire effects and full resolution smoke")

namespace
{
	using namespace PhysX;

	void __cdecl RenderPanel(void*)
	{
		ImGui::SeparatorText("Streaming");

		if (ImGui::Checkbox("Cached world sync", &SyncToggles.CachedWorldSync))
		{
			cp::Config::SetBool("PhysX", "CachedWorldSync", SyncToggles.CachedWorldSync);
		}

		cp::Gui::Tooltip("Only sends newly streamed in objects to PhysX instead of the entire world every frame.");

		if (ImGui::Checkbox("Sync budget", &SyncToggles.SyncBudget))
		{
			cp::Config::SetBool("PhysX", "SyncBudget", SyncToggles.SyncBudget);
		}

		cp::Gui::Tooltip("Spreads registering newly streamed in objects with PhysX over multiple frames.\nNot needed with the cooking cache.");

		ImGui::BeginDisabled(!SyncToggles.SyncBudget);

		ImGui::SetNextItemWidth(300.0f);

		ImGui::SliderFloat("Sync budget (ms)", &SyncToggles.SyncBudgetMilliseconds, 0.1f, 8.0f);

		if (ImGui::IsItemDeactivatedAfterEdit())
		{
			cp::Config::SetFloat("PhysX", "SyncBudgetMilliseconds", SyncToggles.SyncBudgetMilliseconds);
		}

		cp::Gui::Tooltip("Time per frame spent registering newly streamed in objects with PhysX.");

		ImGui::SetNextItemWidth(300.0f);

		ImGui::SliderInt("Sync triangle budget", &SyncToggles.SyncTriangleBudget, 100, 50000);

		if (ImGui::IsItemDeactivatedAfterEdit())
		{
			cp::Config::SetInt("PhysX", "SyncTriangleBudget", SyncToggles.SyncTriangleBudget);
		}

		cp::Gui::Tooltip("Triangles of newly streamed in collision sent to PhysX per frame.\nLower removes traversal stutter, higher gives new areas particle collision sooner.");

		ImGui::EndDisabled();

		if (ImGui::Checkbox("Cooking cache", &SyncToggles.CookingCache))
		{
			cp::Config::SetBool("PhysX", "CookingCache", SyncToggles.CookingCache);
		}

		cp::Gui::Tooltip("Reuses PhysX collision meshes cooked before, saved in cache\\PhysXCache.bin.");

		if (ImGui::Checkbox("Log cooking stats", &SyncToggles.LogCookingStats))
		{
			cp::Config::SetBool("PhysX", "LogCookingStats", SyncToggles.LogCookingStats);
		}

		cp::Gui::Tooltip("Writes cooking times and cache hits to CommunityPatches.log.");

		ImGui::SeparatorText("Effects");

		if (ImGui::Checkbox("Extra PhysX effects", &EffectToggles.Enabled))
		{
			Effects::UpdateDistances();
			cp::Config::SetBool("PhysXEffects", "Enabled", EffectToggles.Enabled);
		}

		cp::Gui::Tooltip("Spawns PhysX smoke and fire for the particle systems in data\\PhysXEffects.txt, including ship cannons.\nApplies to particle systems loaded afterwards.");

		if (ImGui::Checkbox("PhysX fire at all levels", &EffectToggles.FireAtAllLevels))
		{
			cp::Config::SetBool("PhysXEffects", "FireAtAllLevels", EffectToggles.FireAtAllLevels);
		}

		cp::Gui::Tooltip("Fire and chimney smoke normally only use PhysX on the highest PhysX setting.");

		ImGui::SetNextItemWidth(300.0f);

		if (ImGui::SliderFloat("PhysX effect spawn distance", &EffectToggles.SpawnDistance, 5.0f, 150.0f))
		{
			Effects::UpdateDistances();
		}

		if (ImGui::IsItemDeactivatedAfterEdit())
		{
			cp::Config::SetFloat("PhysXEffects", "SpawnDistance", EffectToggles.SpawnDistance);
		}

		cp::Gui::Tooltip("PhysX effects are only created within this distance of the camera. The game uses 20.");

		ImGui::SetNextItemWidth(300.0f);

		if (ImGui::SliderFloat("PhysX effect fade start", &EffectToggles.FadeStartDistance, 1.0f, 150.0f))
		{
			Effects::UpdateDistances();
		}

		if (ImGui::IsItemDeactivatedAfterEdit())
		{
			cp::Config::SetFloat("PhysXEffects", "FadeStartDistance", EffectToggles.FadeStartDistance);
		}

		ImGui::SetNextItemWidth(300.0f);

		if (ImGui::SliderFloat("PhysX effect fade end", &EffectToggles.FadeEndDistance, 1.0f, 150.0f))
		{
			Effects::UpdateDistances();
		}

		if (ImGui::IsItemDeactivatedAfterEdit())
		{
			cp::Config::SetFloat("PhysXEffects", "FadeEndDistance", EffectToggles.FadeEndDistance);
		}

		cp::Gui::Tooltip("PhysX effects fade out between these distances. The game uses 6 and 15.");

		const char* smokeResolutions[] = { "Game (quarter/half)", "Half", "Full" };

		ImGui::SetNextItemWidth(300.0f);

		if (ImGui::Combo("PhysX smoke resolution", &EffectToggles.SmokeResolution, smokeResolutions, IM_ARRAYSIZE(smokeResolutions)))
		{
			cp::Config::SetInt("PhysXEffects", "SmokeResolution", EffectToggles.SmokeResolution);
		}

		cp::Gui::Tooltip("Resolution PhysX smoke and fire are drawn at.\nThe game draws distant smoke at quarter and close smoke at half resolution, which leaves blocky edges around characters.\nFull costs more GPU time in dense smoke.");

		if (ImGui::Checkbox("Log particle systems", &EffectToggles.LogParticleSystems))
		{
			cp::Config::SetBool("PhysXEffects", "LogParticleSystems", EffectToggles.LogParticleSystems);
		}

		cp::Gui::Tooltip("Logs every particle system as it loads with its id, emitter count and PhysX effect types.");
	}
}

bool ModuleLoad()
{
	SyncToggles.CachedWorldSync = cp::Config::GetBool("PhysX", "CachedWorldSync", true);
	SyncToggles.SyncBudget = cp::Config::GetBool("PhysX", "SyncBudget", false);
	SyncToggles.SyncBudgetMilliseconds = cp::Config::GetFloat("PhysX", "SyncBudgetMilliseconds", 1.0f);
	SyncToggles.SyncTriangleBudget = cp::Config::GetInt("PhysX", "SyncTriangleBudget", 2000);
	SyncToggles.CookingCache = cp::Config::GetBool("PhysX", "CookingCache", true);
	SyncToggles.LogCookingStats = cp::Config::GetBool("PhysX", "LogCookingStats", false);

	EffectToggles.Enabled = cp::Config::GetBool("PhysXEffects", "Enabled", true);
	EffectToggles.FireAtAllLevels = cp::Config::GetBool("PhysXEffects", "FireAtAllLevels", false);
	EffectToggles.LogParticleSystems = cp::Config::GetBool("PhysXEffects", "LogParticleSystems", false);
	// ApexParticles_x86.dll's own log, ApexParticles.txt in the game folder
	EffectToggles.ApexDebugLog = cp::Config::GetBool("PhysXEffects", "ApexDebugLog", false);
	// Limits for the extra effects, too many at once crash APEX or run the game out of memory
	EffectToggles.MaxEffectsPerSecond = cp::Config::GetInt("PhysXEffects", "MaxEffectsPerSecond", 40);
	EffectToggles.MaxActiveEffects = cp::Config::GetInt("PhysXEffects", "MaxActiveEffects", 60);
	EffectToggles.SpawnDistance = cp::Config::GetFloat("PhysXEffects", "SpawnDistance", 30.0f);
	EffectToggles.FadeStartDistance = cp::Config::GetFloat("PhysXEffects", "FadeStartDistance", 1.0f);
	EffectToggles.FadeEndDistance = cp::Config::GetFloat("PhysXEffects", "FadeEndDistance", 30.0f);
	// 0 game (quarter/half), 1 half, 2 full
	EffectToggles.SmokeResolution = cp::Config::GetInt("PhysXEffects", "SmokeResolution", SmokeResolutionFull);

	Effects::UpdateDistances();
	Effects::LoadConfig();

	WorldSync::Install();
	Effects::Install();

	cp::Gui::AddPanel("PhysX", RenderPanel);

	return true;
}
