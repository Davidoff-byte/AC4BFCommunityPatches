#pragma once

#include <CommunityPatches/API.h>

namespace Gui
{
	// Redirects the game's IDXGISwapChain::Present call to draw the GUI. Settings come from [GUI] in
	// CommunityPatches.ini.
	void Install();

	// owner is the module name, it has to outlive the GUI
	// category is the sidebar group (CP_CATEGORY_...), the module's
	void AddPanel(const char* owner, const char* category, const char* title, CP_RenderFunc render, void* userData);
	void AddOverlay(const char* owner, CP_RenderFunc render, void* userData);
	void AddKeybind(const char* owner, const char* name, int defaultKey, CP_KeybindFunc callback, void* userData);
	void AddPresentCallback(const char* owner, CP_PresentFunc callback, void* userData);
	// Removes every panel, overlay, keybind and present callback of a module that failed to load
	void RemoveOwner(const char* owner);

	bool IsOpen();

	// The game's ID3D11Device, nullptr until the first frame is presented
	void* GetDevice();
}
