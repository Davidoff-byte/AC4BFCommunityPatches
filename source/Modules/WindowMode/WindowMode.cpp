// Windowed and borderless window modes, ported from AC4Tweaker's [CommandLineOptions] Fullscreen/Borderless.

#include <CommunityPatches/Module.h>
#include <Windows.h>

CP_MODULE("WindowMode", "1.0.0", CP_CATEGORY_FIXES, "Windowed and borderless window modes")

namespace
{
	enum class Mode
	{
		Fullscreen,
		Windowed,
		Borderless,
	};

	bool* const FullScreenOption = reinterpret_cast<bool*>(0x2AC07D3);

	constexpr uintptr_t CreateWindowCallAddr = 0x406610;

	constexpr uintptr_t WindowedStyleAddr = 0x4065A0;

	Mode WindowMode = Mode::Borderless;

	HWND(__cdecl* CreateGameWindow)() = nullptr;

	HWND __cdecl CreateGameWindowHook()
	{
		*FullScreenOption = WindowMode == Mode::Fullscreen;

		return CreateGameWindow();
	}

	Mode ParseMode(const std::string& value)
	{
		if (_stricmp(value.c_str(), "Fullscreen") == 0)
		{
			return Mode::Fullscreen;
		}

		if (_stricmp(value.c_str(), "Windowed") == 0)
		{
			return Mode::Windowed;
		}

		if (_stricmp(value.c_str(), "Borderless") != 0)
		{
			cp::LogWarning("Unknown Mode \"%s\", using Borderless", value.c_str());
		}

		return Mode::Borderless;
	}
}

bool ModuleLoad()
{
	WindowMode = ParseMode(cp::Config::GetString("WindowMode", "Mode", "Borderless"));

	if (WindowMode == Mode::Fullscreen)
	{
		cp::Log("Fullscreen, nothing to patch");

		return true;
	}

	CreateGameWindow = cp::Patch::Call(CreateWindowCallAddr, &CreateGameWindowHook);

	if (!CreateGameWindow)
	{
		return false;
	}

	if (WindowMode == Mode::Borderless)
	{
		if (!cp::Patch::Bytes(WindowedStyleAddr, { 0x81, 0xC6, 0x00, 0x00, 0xCA, 0x00 }, { 0x81, 0xC6, 0x00, 0x00, 0x00, 0x80 }))
		{
			cp::LogWarning("Window style patch failed, the window will have a border");
		}
	}

	cp::Log(WindowMode == Mode::Borderless ? "Borderless window" : "Windowed");

	return true;
}
