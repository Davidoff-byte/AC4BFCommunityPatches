// scimitarCommandLineOptions overrides. Ported from AC4Tweaker

#include "DebugTools.h"

#include <AC4/scimitarCommandLineOptions.h>
#include <cstddef>

namespace
{
	constexpr uintptr_t WinMainCallAddr = 0xF1996E;

	static_assert(offsetof(scimitarCommandLineOptions, m_DisplayMapMenu) == 0x1AE4);
	static_assert(offsetof(scimitarCommandLineOptions, m_EnableWhiteRoom) == 0x1B24);
	static_assert(offsetof(scimitarCommandLineOptions, m_LaunchedFromOtherExec) == 0x1B28);
	static_assert(offsetof(scimitarCommandLineOptions, m_EnableOnlineTracking) == 0x1B35);
	static_assert(offsetof(scimitarCommandLineOptions, m_EnableOnlineServices) == 0x1B37);
	static_assert(offsetof(scimitarCommandLineOptions, m_EnableOnlinePass) == 0x1B38);
	static_assert(offsetof(scimitarCommandLineOptions, m_EnableUplayLinking) == 0x1B39);

	struct Option
	{
		const char* Key;
		const char* Label;
		const char* Tooltip;
		bool scimitarCommandLineOptions::* Member;
		bool Value;
	};

	Option Options[] = {
		{ "MapMenu", "Display map menu", "Sets the game's m_DisplayMapMenu option.", &scimitarCommandLineOptions::m_DisplayMapMenu, false },
		{ "EnableOnlineServices", "Enable online services", nullptr, &scimitarCommandLineOptions::m_EnableOnlineServices, true },
		{ "EnableOnlinePass", "Enable online pass", nullptr, &scimitarCommandLineOptions::m_EnableOnlinePass, true },
		{ "EnableUplayLinking", "Enable uplay linking", "Recommended to keep enabled. Can cause crashes when disabled.", &scimitarCommandLineOptions::m_EnableUplayLinking, true },
		{ "EnableOnlineTracking", "Enable online tracking", nullptr, &scimitarCommandLineOptions::m_EnableOnlineTracking, false },
		{ "EnableWhiteRoom", "Enable whiteRoom", nullptr, &scimitarCommandLineOptions::m_EnableWhiteRoom, true },
		{ "SkipIntroVideos", "Skip intro videos", "Skips the logo videos at start-up.", &scimitarCommandLineOptions::m_LaunchedFromOtherExec, true },
	};

	int(__stdcall* GameWinMain)(HINSTANCE, HINSTANCE, char*, int) = nullptr;

	void Apply(Option& option)
	{
		bool& value = scimitarCommandLineOptions::GetInstance()->*option.Member;

		if ((*reinterpret_cast<uint8_t*>(&value) != 0) != option.Value)
		{
			*reinterpret_cast<uint8_t*>(&value) = option.Value ? 1 : 0;
		}
	}

	int __stdcall WinMainHook(HINSTANCE instance, HINSTANCE previousInstance, char* commandLine, int showCommand)
	{
		for (Option& option : Options)
		{
			Apply(option);
		}

		return GameWinMain(instance, previousInstance, commandLine, showCommand);
	}
}

namespace DebugTools::CommandLineOptions
{
	void Install()
	{
		for (Option& option : Options)
		{
			option.Value = cp::Config::GetBool("CommandLineOptions", option.Key, option.Value);
		}

		GameWinMain = cp::Patch::Call(WinMainCallAddr, &WinMainHook);

		if (!GameWinMain)
		{
			cp::LogWarning("Command line options not applied");
		}
	}

	void RenderSection()
	{
		for (Option& option : Options)
		{
			if (ImGui::Checkbox(option.Label, &option.Value))
			{
				cp::Config::SetBool("CommandLineOptions", option.Key, option.Value);
				Apply(option);
			}

			if (option.Tooltip)
			{
				cp::Gui::Tooltip(option.Tooltip);
			}
		}

		ImGui::TextDisabled("Most options are only read at start-up and need a restart.");
	}
}
