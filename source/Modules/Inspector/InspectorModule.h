#pragma once

// Shared state of the Inspector module, see Inspector.cpp

#include <CommunityPatches/Module.h>

namespace InspectorSettings
{
	constexpr const char* Section = "Inspector";

	// The display flags of AC4Tweaker's vars.hpp, saved in config\Inspector.ini
	struct Values
	{
		bool EnableDebugDisplay = false;
		bool DisplayNavMeshes = false;
		bool DisplayLoadingGrid = false;
		bool DisplayCollisions = false;
		bool DisplayLights = false;
		bool DisplayLightsInFront = false;
		bool DisplayGuidanceSystem = false;
		bool DisplayGuidanceSystemInFront = false;
		bool RenderPlayerGizmo = false;
		bool RenderPlayerSkeleton = false;
		bool RenderAllEntitiesGizmo = false;
		bool RenderAllEntitiesSkeletons = false;
		float DisplayEntitiesInRadius = 10.0f;
		float GizmoOpacity = 1.0f;
		ImVec4 BonesColor = { 1.0f, 0.0f, 0.0f, 1.0f };
	};
}

extern InspectorSettings::Values Settings;

namespace Panels
{
	void __cdecl RenderEntities(void*);
	void __cdecl RenderDebugDisplay(void*);
	void __cdecl RenderInspector(void*);
	void __cdecl RenderViewport(void*);
}
