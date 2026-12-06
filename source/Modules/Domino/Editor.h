#pragma once

// Script editor GUI, see Editor.cpp

namespace Editor
{
	void LoadSettings();

	// Tab in the Community Patches window: script files, the editor window toggle and the running scripts
	void __cdecl RenderPanel(void* userData);
	// The editor window, drawn while the Community Patches window is open
	void __cdecl RenderOverlay(void* userData);
}
