// "Entities" panel: the player entity and every entity of the current world within a distance of the player, each
// with the entity inspector (transform, fields, flags, components). Clicking the world outside the GUI selects the
// entity under the cursor with a ray cast. Ported from AC4Tweaker's gui.cpp (the Entities tab and the "Player Entity"
// section of the Player tab).

#include "InspectorModule.h"
#include "Reflection.h"
#include "GameView.h"
#include <AC4/CollisionFilterInfo.h>
#include <AC4/Scimitar/World/World.h>
#include <AC4/Scimitar/Entity/Entity.h>
#include <cstdio>

namespace
{
	// vftable of scimitar::Entity, other BaseEntity classes in the entity list are skipped
	constexpr uintptr_t EntityVftable = 0x01E4CE90;
}

void __cdecl Panels::RenderEntities(void*)
{
	ImGuiIO& io = ImGui::GetIO();
	Entity* hitEntity = nullptr;

	if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !io.WantCaptureMouse && Camera::GetView())
	{
		HookMath::Vector4 rayStart = { 0.0f, 0.0f, 0.0f, 0.0f };
		HookMath::Vector4 rayEnd = { 0.0f, 0.0f, 0.0f, 0.0f };
		HookMath::Vector4 viewDir = { 0.0f, 1.0f, 0.0f, 1.0f };

		Camera::ScreenToWorldSpace((HookMath::Vector2*)&io.MousePos, &rayStart, &viewDir);

		rayEnd = rayStart + (viewDir * 200.0f);

		hitEntity = RayCast::RayCastHitEntity(nullptr, nullptr, &rayStart, &rayEnd, CollisionQueryCollisionFilter::GetCollisionsEnabledAsMask(CollisionFilterInfo::LayerNone), false, false, false);
	}

	World* world = World::GetCurrentWorld();
	Entity* player = Player::GetPlayer();

	if (player)
	{
		if (ImGui::CollapsingHeader("Player Entity##PlayerMenu"))
		{
			Gui::ReflectEntity(player);
		}

		ImGui::Separator();
	}

	if (ImGui::Checkbox("Render gizmo for all entities##EntitiesMenu", &Settings.RenderAllEntitiesGizmo))
	{
		cp::Config::SetBool(InspectorSettings::Section, "RenderAllEntitiesGizmo", Settings.RenderAllEntitiesGizmo);
	}

	cp::Gui::HelpMarker("Needs the debug display (Debug Display tab).");

	if (ImGui::Checkbox("Render skeleton for all entities##EntitiesMenu", &Settings.RenderAllEntitiesSkeletons))
	{
		cp::Config::SetBool(InspectorSettings::Section, "RenderAllEntitiesSkeletons", Settings.RenderAllEntitiesSkeletons);
	}

	cp::Gui::HelpMarker("Needs the debug display (Debug Display tab).");

	ImGui::SetNextItemWidth(300);

	ImGui::DragFloat("Entity distance##EntitiesMenu", &Settings.DisplayEntitiesInRadius, 0.01f, 0.1f, 5000.0f);

	if (ImGui::IsItemDeactivatedAfterEdit())
	{
		cp::Config::SetFloat(InspectorSettings::Section, "EntityDistance", Settings.DisplayEntitiesInRadius);
	}

	cp::Gui::HelpMarker("Only entities within this distance of the player are listed. Click an entity in the world to jump to it.");

	ImGui::Separator();

	if (!world || !player)
	{
		return;
	}

	BigArray<Reference> entities = world->m_EntityManager.m_Entities;

	char nameBuffer[128];

	for (int i = 0; i < entities.GetSize(); i++)
	{
		Reference* ref = entities.GetElement(i);

		if (!ref || !ref->m_HandleContainer)
		{
			continue;
		}

		if (ref->m_HandleContainer->m_Object)
		{
			Entity* ent = (Entity*)ref->m_HandleContainer->m_Object;

			if (ent && ent->vftable == (int*)EntityVftable)
			{
				// Only the entities opened below (and the player with its gizmo option) keep their gizmo
				ent->m_CustomFlags.m_RenderGizmo = (ent == player && Settings.RenderPlayerGizmo) ? 1 : 0;

				if (HookMath::Modulo(ent->GetPosition() - player->GetPosition()) > Settings.DisplayEntitiesInRadius)
				{
					continue;
				}

				if (hitEntity == ent)
				{
					ImGui::SetScrollHereY();
					ImGui::SetNextItemOpen(true);
				}

				sprintf_s(nameBuffer, "Entity %016llx##EntitiesMenu", ref->m_HandleContainer->GetObjectID());

				if (ImGui::CollapsingHeader(nameBuffer))
				{
					Gui::ReflectEntity(ent);
					ent->m_CustomFlags.m_RenderGizmo = 1;
				}
			}
		}
	}
}
