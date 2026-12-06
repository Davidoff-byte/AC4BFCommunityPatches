// Entity inspector, object reflection and debug rendering. Ported from AC4Tweaker's gui.cpp (entity inspector, the
// Entities tab, the "Player Entity" section of the Player tab, RenderViewport and the System tab's "Debug Display"),
// Inspector.cpp, Scimitar\Renderer.cpp and the custom entity flags of Scimitar\Entity\Entity.h.
//
// Custom entity flags: the debug display marks entities to draw a gizmo or the skeleton for with bits in the 4 bytes at
// BaseEntity + 0xC (BaseEntity::m_CustomFlags in the SDK), which the game never uses. They are cleared when an entity
// is initialized by a few bytes added to the end of scimitar::BaseEntity::Initialize (0x6470D0), in the alignment
// padding after its ret.
//
// Panels: "Entities" (the player entity and the entities near the player), "Debug Display" (what the debug renderer
// draws) and "Inspector" (generic view of any object through the game's class descriptors). The skeletons are drawn
// as an overlay, everything else by the debug renderer under the HUD (see Renderer.cpp). The screenshot key saves the
// back buffer to Screenshots\ in the game folder.

#include "InspectorModule.h"
#include "Reflection.h"
#include "Renderer.h"
#include "GameView.h"
#include <AC4/Scimitar/World/World.h>
#include <AC4/Scimitar/Entity/Entity.h>
#include <atomic>

CP_MODULE("Inspector", "1.0.0", CP_CATEGORY_DEVELOPER, "Entity inspector, object reflection, debug rendering (navigation meshes, loading grid, collisions, lights, guidance system, skeletons, gizmos) and the screenshot key")

InspectorSettings::Values Settings;

namespace
{
	// pop esi; pop ebp; retn 8 at the end of scimitar::BaseEntity::Initialize, followed by int3 padding
	constexpr uintptr_t EntityInitializeEndAddr = 0x64710F;

	// vftable of scimitar::Entity, other BaseEntity classes in the entity list are skipped
	constexpr uintptr_t EntityVftable = 0x01E4CE90;

	std::atomic<bool> ScreenshotRequested = false;

	void __cdecl OnTakeScreenshot(void*)
	{
		ScreenshotRequested = true;
	}

	// The screenshot needs the swap chain, it is taken right before the next Present
	void __cdecl OnPresent(void*, void* swapChain, CP_PresentPhase phase, int32_t)
	{
		if (phase != CP_PRESENT_BEFORE || !ScreenshotRequested.exchange(false))
		{
			return;
		}

		Renderer::Screenshot(static_cast<IDXGISwapChain*>(swapChain));
	}

	void SetFlag(const char* key, bool value)
	{
		cp::Config::SetBool(InspectorSettings::Section, key, value);
	}

	void SaveBonesColor()
	{
		cp::Config::SetFloat(InspectorSettings::Section, "BonesColorR", Settings.BonesColor.x);
		cp::Config::SetFloat(InspectorSettings::Section, "BonesColorG", Settings.BonesColor.y);
		cp::Config::SetFloat(InspectorSettings::Section, "BonesColorB", Settings.BonesColor.z);
		cp::Config::SetFloat(InspectorSettings::Section, "BonesColorA", Settings.BonesColor.w);
	}

	void LoadSettings()
	{
		const char* section = InspectorSettings::Section;

		Settings.EnableDebugDisplay = cp::Config::GetBool(section, "EnableDebugDisplay", false);
		Settings.DisplayNavMeshes = cp::Config::GetBool(section, "DisplayNavMeshes", false);
		Settings.DisplayLoadingGrid = cp::Config::GetBool(section, "DisplayLoadingGrid", false);
		Settings.DisplayCollisions = cp::Config::GetBool(section, "DisplayCollisions", false);
		Settings.DisplayLights = cp::Config::GetBool(section, "DisplayLights", false);
		Settings.DisplayLightsInFront = cp::Config::GetBool(section, "DisplayLightsInFront", false);
		Settings.DisplayGuidanceSystem = cp::Config::GetBool(section, "DisplayGuidanceSystem", false);
		Settings.DisplayGuidanceSystemInFront = cp::Config::GetBool(section, "DisplayGuidanceSystemInFront", false);
		Settings.RenderPlayerGizmo = cp::Config::GetBool(section, "RenderPlayerGizmo", false);
		Settings.RenderPlayerSkeleton = cp::Config::GetBool(section, "RenderPlayerSkeleton", false);
		Settings.RenderAllEntitiesGizmo = cp::Config::GetBool(section, "RenderAllEntitiesGizmo", false);
		Settings.RenderAllEntitiesSkeletons = cp::Config::GetBool(section, "RenderAllEntitiesSkeletons", false);
		// Entities farther than this from the player aren't listed in the Entities panel
		Settings.DisplayEntitiesInRadius = cp::Config::GetFloat(section, "EntityDistance", 10.0f);
		Settings.GizmoOpacity = cp::Config::GetFloat(section, "GizmoOpacity", 1.0f);
		Settings.BonesColor.x = cp::Config::GetFloat(section, "BonesColorR", 1.0f);
		Settings.BonesColor.y = cp::Config::GetFloat(section, "BonesColorG", 0.0f);
		Settings.BonesColor.z = cp::Config::GetFloat(section, "BonesColorB", 0.0f);
		Settings.BonesColor.w = cp::Config::GetFloat(section, "BonesColorA", 1.0f);
	}
}

void __cdecl Panels::RenderDebugDisplay(void*)
{
	if (ImGui::Checkbox("Enable debug display##SystemMenu", &Settings.EnableDebugDisplay))
	{
		SetFlag("EnableDebugDisplay", Settings.EnableDebugDisplay);
	}

	cp::Gui::Tooltip("Enables rendering debug elements such as gizmos or bones.\nCan cause FPS to drop considerably.");

	ImGui::BeginDisabled(!Settings.EnableDebugDisplay);

	if (ImGui::Checkbox("Display navigation meshes##SystemMenu", &Settings.DisplayNavMeshes))
	{
		SetFlag("DisplayNavMeshes", Settings.DisplayNavMeshes);
	}

	cp::Gui::Tooltip("Enables rendering of navigation meshes.");

	if (ImGui::Checkbox("Display loading grid##SystemMenu", &Settings.DisplayLoadingGrid))
	{
		SetFlag("DisplayLoadingGrid", Settings.DisplayLoadingGrid);
	}

	cp::Gui::Tooltip("Enables rendering of the cell loading grid.");

	if (ImGui::Checkbox("Display collisions##SystemMenu", &Settings.DisplayCollisions))
	{
		SetFlag("DisplayCollisions", Settings.DisplayCollisions);
	}

	cp::Gui::Tooltip("Enables rendering of all collision meshes.");

	if (ImGui::Checkbox("Display lights##SystemMenu", &Settings.DisplayLights))
	{
		SetFlag("DisplayLights", Settings.DisplayLights);
	}

	cp::Gui::Tooltip("Enables visualisation of light objects.");
	ImGui::SameLine();

	if (ImGui::Checkbox("In Front##Lights##SystemMenu", &Settings.DisplayLightsInFront))
	{
		SetFlag("DisplayLightsInFront", Settings.DisplayLightsInFront);
	}

	cp::Gui::Tooltip("Makes lights render over other objects.");

	if (ImGui::Checkbox("Display guidance##SystemMenu", &Settings.DisplayGuidanceSystem))
	{
		SetFlag("DisplayGuidanceSystem", Settings.DisplayGuidanceSystem);
	}

	cp::Gui::Tooltip("Enables visualisation of the guidance system objects.");
	ImGui::SameLine();

	if (ImGui::Checkbox("In Front##GuidanceSystem##SystemMenu", &Settings.DisplayGuidanceSystemInFront))
	{
		SetFlag("DisplayGuidanceSystemInFront", Settings.DisplayGuidanceSystemInFront);
	}

	cp::Gui::Tooltip("Makes the guidance system object render over other objects.");

	ImGui::SeparatorText("Player");

	if (ImGui::Checkbox("Display gizmo##PlayerMenu", &Settings.RenderPlayerGizmo))
	{
		SetFlag("RenderPlayerGizmo", Settings.RenderPlayerGizmo);

		if (Entity* player = Player::GetPlayer())
		{
			player->m_CustomFlags.m_RenderGizmo = Settings.RenderPlayerGizmo ? 1 : 0;
		}
	}

	ImGui::SetNextItemWidth(300);
	ImGui::SliderFloat("Gizmo opacity##PlayerMenu", &Settings.GizmoOpacity, 0.0f, 1.0f, "%.3f", ImGuiSliderFlags_AlwaysClamp);

	if (ImGui::IsItemDeactivatedAfterEdit())
	{
		cp::Config::SetFloat(InspectorSettings::Section, "GizmoOpacity", Settings.GizmoOpacity);
	}

	cp::Gui::HelpMarker("Click and drag to edit value.\nCTRL+click to input value.");

	if (ImGui::Checkbox("Display bones##PlayerMenu", &Settings.RenderPlayerSkeleton))
	{
		SetFlag("RenderPlayerSkeleton", Settings.RenderPlayerSkeleton);

		if (Entity* player = Player::GetPlayer())
		{
			player->m_CustomFlags.m_RenderSkeleton = Settings.RenderPlayerSkeleton ? 1 : 0;
		}
	}

	if (ImGui::ColorEdit4("Bones color##PlayerMenu", &Settings.BonesColor.x))
	{
		SaveBonesColor();
	}

	ImGui::EndDisabled();
}

// Skeletons of the player, of the entities with "Display bones" ticked in the inspector, or of every entity, drawn
// over the game every frame
void __cdecl Panels::RenderViewport(void*)
{
	if (!Settings.EnableDebugDisplay)
	{
		return;
	}

	Camera::CameraView* view = Camera::GetView();

	if (!view)
	{
		return;
	}

	ImDrawList* draw_list = ImGui::GetBackgroundDrawList();

	if (Settings.RenderPlayerGizmo)
	{
		Entity* player = Player::GetPlayer();

		if (player)
		{
			player->m_CustomFlags.m_RenderGizmo = 1;
		}
	}

	if (Settings.RenderPlayerSkeleton)
	{
		Entity* player = Player::GetPlayer();

		if (player)
		{
			player->m_CustomFlags.m_RenderSkeleton = 1;
		}
	}

	World* world = World::GetCurrentWorld();

	if (world)
	{
		BigArray<Reference> entities = world->m_EntityManager.m_Entities;

		for (int i = 0; i < entities.GetSize(); i++)
		{
			Reference* ref = entities.GetElement(i);

			if (!ref->IsValid())
			{
				continue;
			}

			if (ref->m_HandleContainer->m_Object)
			{
				Entity* ent = (Entity*)ref->m_HandleContainer->m_Object;

				if (ent && ent->vftable == (int*)EntityVftable)
				{
					if (ent->m_CustomFlags.m_RenderSkeleton || Settings.RenderAllEntitiesSkeletons)
					{
						Gui::RenderSkeleton(ent, draw_list);
					}
				}
			}
		}
	}
}

bool ModuleLoad()
{
	LoadSettings();

	// BaseEntity::Initialize: mov dword ptr [esi + 0xC], 0 (clears the custom flags), then the original epilogue moved
	// into the int3 padding after it. The debug display reads these flags for every entity, so without the patch
	// the module doesn't load.
	if (!cp::Patch::Bytes(EntityInitializeEndAddr,
		{ 0x5E, 0x5D, 0xC2, 0x08, 0x00, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC },
		{ 0xC7, 0x46, 0x0C, 0x00, 0x00, 0x00, 0x00, 0x5E, 0x5D, 0xC2, 0x08, 0x00, 0xCC, 0xCC, 0xCC, 0xCC }))
	{
		cp::LogError("Couldn't patch BaseEntity::Initialize for the custom entity flags");

		return false;
	}

	if (!FireHook::Install())
	{
		cp::LogWarning("Debug renderer not installed, navigation meshes, collisions, lights, guidance and gizmos won't be drawn");
	}

	cp::Gui::AddPanel("Entities", Panels::RenderEntities);
	cp::Gui::AddPanel("Debug Display", Panels::RenderDebugDisplay);
	cp::Gui::AddPanel("Inspector", Panels::RenderInspector);
	cp::Gui::AddOverlay(Panels::RenderViewport);
	cp::Gui::AddPresentCallback(OnPresent);
	cp::Gui::AddKeybind("TakeScreenshot", VK_F12, OnTakeScreenshot);

	return true;
}
