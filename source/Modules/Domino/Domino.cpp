// This module was made with AI
//
// Domino script hook: build scripts for the game's own Domino visual scripting system in game and run them.
//
// Domino is the scimitar engine's node based scripting (missions, AI, cinematics). A script is a
// DominoScriptDefinition with operators (DominoOperator subclasses, 121 in the exe) whose embedded DominoPort members
// are linked output to input. A DominoScriptInstance runs a definition, the DominoManager updates the active instances
// from the engine loop's DominoStep task.
//
// Catalog.cpp finds the operators and their ports and properties in the exe's class descriptors, Editor.cpp is the
// node editor, Runtime.cpp builds the edited graph into the same objects a loaded script consists of and starts it on
// the game's Domino update. Scripts are saved in CommunityPatches\data\Domino\Scripts.
//
// Supported: control flow (ports), constant values on the operators and their data (bools, numbers, vectors, enums,
// strings, entity handles, typed DominoDynamic values and the embedded objects made of them), data pins (operator
// arguments) linked between operators and script variables. Not yet: script arguments (scripts called from other
// scripts), operators with scripts inside them (loops, sub scripts) and freeing a script's objects after it ran.
//
// Every address is for the 2023-07-07 build. Reverse engineered with the PS3 build's symbols (scimitar_final.elf).

#include "Editor.h"
#include "Runtime.h"
#include <CommunityPatches/Module.h>

CP_MODULE("Domino", "0.2.0", CP_CATEGORY_DEVELOPER, "Build and run Domino scripts (the game's visual scripting) in game")

bool ModuleLoad()
{
	if (!Runtime::Install())
	{
		cp::LogError("Domino update hook not installed, scripts can't run");

		return false;
	}

	Editor::LoadSettings();

	cp::Gui::AddPanel("Domino Scripts", Editor::RenderPanel);
	cp::Gui::AddOverlay(Editor::RenderOverlay);

	return true;
}
