#pragma once

// The GUI's look, matched to the game's own menus (Animus pause menu, Abstergo communicator): dark translucent teal
// panels with thin gold borders, white text, the selected entry on a dark to gold gradient bar with gold text, and key
// hints in dark boxes with gold borders.

#include <imgui.h>

namespace Theme
{
	// Colors sampled from the game's menus
	inline constexpr ImU32 Gold = IM_COL32(216, 207, 148, 255);
	inline constexpr ImU32 GoldBright = IM_COL32(254, 255, 193, 255);
	inline constexpr ImU32 GoldBorder = IM_COL32(174, 167, 109, 255);
	inline constexpr ImU32 TextDim = IM_COL32(168, 182, 187, 255);

	void Apply(ImGuiStyle& style);

	// Darker, borderless panel for the sidebar, like the game's menu list. End with EndMenu.
	void BeginMenu(const char* id, ImVec2 size);
	void EndMenu();

	// Sidebar entry: plain text, or the gradient bar with gold text when selected. Returns true when clicked.
	bool MenuItem(const char* label, bool selected);

	// Group title in the sidebar
	void MenuHeader(const char* label);

	// Window title in gold with a gold line under it
	void Title(const char* label);

	// "<text> [key]" like the game's button prompts, right aligned on the current line. Returns true when clicked.
	bool KeyHint(const char* text, const char* key);
}
