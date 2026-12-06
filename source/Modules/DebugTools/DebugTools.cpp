// Developer tools. Ported from AC4Tweaker's Debug.cpp, DebugMenuComponent.cpp, System.cpp, WwiseMonitor.cpp, the
// command line options of HookSettings.cpp, the file name/id hooks of FastLoadSerializer.cpp and ObjectManager.cpp,
// and the ghost mode exit key patch of its dllmain.cpp.

#include "DebugTools.h"

#include <AC4/FastLoadSerializer.h>
#include <AC4/ObjectManager.h>
#include <cstdarg>
#include <cstdio>
#include <cstring>

CP_MODULE("DebugTools", "1.0.0", CP_CATEGORY_DEVELOPER, "Console, debugger wait, game debug messages and debug menu, file loading log, command line options and a Wwise monitor")

namespace
{
	using namespace DebugTools;

	constexpr uintptr_t WindowCreatedCallAddr = 0x40661D;
	constexpr uintptr_t GameWindowAddr = 0x2ABE07C;

	int(__cdecl* WindowCreated)(HWND, int) = nullptr;

	CRITICAL_SECTION ConsoleLock;
	HANDLE ConsoleOutput = nullptr;

	HWND GetGameWindow()
	{
		return *reinterpret_cast<HWND*>(GameWindowAddr);
	}

	void WriteConsoleLine(const char* message)
	{
		EnterCriticalSection(&ConsoleLock);

		if (ConsoleOutput)
		{
			SYSTEMTIME time;
			GetLocalTime(&time);

			char line[2304];
			int length = snprintf(line, sizeof(line), "[%02u:%02u:%02u] %s\n", time.wHour, time.wMinute, time.wSecond, message);

			if (length > (int)sizeof(line) - 1)
			{
				length = (int)sizeof(line) - 1;
			}

			DWORD written = 0;
			WriteConsoleA(ConsoleOutput, line, (DWORD)length, &written, nullptr);
		}

		LeaveCriticalSection(&ConsoleLock);
	}

	void WaitForDebugger()
	{
		if (!Toggles.WaitForDebugger || IsDebuggerPresent())
		{
			return;
		}

		Print("Waiting for debugger. Press F1 to continue.");

		while (!IsDebuggerPresent())
		{
			if (GetAsyncKeyState(VK_F1) & 0x8000)
			{
				break;
			}

			Sleep(10);
		}

		Print(IsDebuggerPresent() ? "Debugger attached." : "Continuing without a debugger.");
	}

	int __cdecl WindowCreatedHook(HWND window, int arg)
	{
		int result = WindowCreated(window, arg);

		if (Toggles.UseConsole)
		{
			Console::Open();
		}

		WaitForDebugger();

		return result;
	}

	void __cdecl RenderPanel(void*)
	{
		ImGui::SeparatorText("System");

		if (ImGui::Checkbox("Enable console", &Toggles.UseConsole))
		{
			cp::Config::SetBool("System", "UseConsole", Toggles.UseConsole);

			if (Toggles.UseConsole)
			{
				Console::Open();
			}
			else
			{
				Console::Close();
			}
		}

		cp::Gui::Tooltip("Shows or hides the console. It shows this module's messages: the game's debug messages, loaded files and the Wwise list.");

		if (ImGui::Checkbox("Wait for debugger", &Toggles.WaitForDebugger))
		{
			cp::Config::SetBool("System", "WaitForDebugger", Toggles.WaitForDebugger);
		}

		cp::Gui::Tooltip("Makes the game wait at start-up until a debugger is attached.\nUse F1 to force continue while waiting.");

		ImGui::SeparatorText("Debug");

		if (ImGui::Checkbox("Print debug messages", &Toggles.PrintDebugMessages))
		{
			cp::Config::SetBool("Debug", "PrintDebugMessages", Toggles.PrintDebugMessages);
		}

		cp::Gui::Tooltip("Prints the game's original debug messages to the console and the log.\nThe game only sends them when this was on at start-up.");

		if (ImGui::Checkbox("Print file loader messages", &Toggles.PrintFileLoaderMessages))
		{
			cp::Config::SetBool("Debug", "PrintFileLoaderMessages", Toggles.PrintFileLoaderMessages);
		}

		cp::Gui::Tooltip("Prints the ID of the file that is currently being loaded to the console and the log.");

		if (ImGui::Checkbox("Display file loading status", &Toggles.DisplayFileLoadingStatus))
		{
			cp::Config::SetBool("Debug", "DisplayFileLoadingStatus", Toggles.DisplayFileLoadingStatus);
		}

		cp::Gui::Tooltip("Displays information about the currently loaded datastream and file while the game is loading.");

		if (ImGui::Checkbox("Debug menu", &Toggles.DebugMenu))
		{
			cp::Config::SetBool("Debug", "DebugMenu", Toggles.DebugMenu);
		}

		cp::Gui::Tooltip("Lets the ToggleMapMenu key (Keybinds tab) open the game's debug menu to load worlds and missions.\nRequires restart.");

		ImGui::SeparatorText("Command line options");

		CommandLineOptions::RenderSection();
	}

	void __cdecl RenderWwisePanel(void*)
	{
		WwiseMonitor::RenderPanel();
	}

	void __cdecl RenderOverlay(void*)
	{
		GameHooks::RenderLoadingStatus();
	}
}

namespace DebugTools
{
	void Print(const char* format, ...)
	{
		char message[2048];

		va_list args;
		va_start(args, format);
		vsnprintf(message, sizeof(message), format, args);
		va_end(args);

		cp::Log("%s", message);

		if (ConsoleOutput)
		{
			WriteConsoleLine(message);
		}
	}

	namespace Console
	{
		void Open()
		{
			EnterCriticalSection(&ConsoleLock);

			if (ConsoleOutput)
			{
				LeaveCriticalSection(&ConsoleLock);
				return;
			}

			AllocConsole();

			HWND console = GetConsoleWindow();

			if (console)
			{
				RECT desktop;
				RECT window;

				if (GetWindowRect(GetDesktopWindow(), &desktop) && GetWindowRect(console, &window))
				{
					SetWindowPos(console, nullptr, desktop.right - (window.right - window.left) + 7, 0, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
				}
			}

			SetConsoleTitleA("Community Patches");

			ConsoleOutput = CreateFileW(L"CONOUT$", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);

			if (ConsoleOutput == INVALID_HANDLE_VALUE)
			{
				ConsoleOutput = nullptr;
			}

			LeaveCriticalSection(&ConsoleLock);

			Print("Init console.");

			HWND window = GetGameWindow();

			if (window)
			{
				SetForegroundWindow(window);
			}
		}

		void Close()
		{
			EnterCriticalSection(&ConsoleLock);

			if (!ConsoleOutput)
			{
				LeaveCriticalSection(&ConsoleLock);
				return;
			}

			HWND console = GetConsoleWindow();

			CloseHandle(ConsoleOutput);
			ConsoleOutput = nullptr;

			FreeConsole();

			if (console)
			{
				PostMessage(console, WM_CLOSE, 0, 0);
			}

			LeaveCriticalSection(&ConsoleLock);

			cp::Log("Free console.");
		}
	}
}

bool ModuleLoad()
{
	InitializeCriticalSection(&ConsoleLock);

	Toggles.UseConsole = cp::Config::GetBool("System", "UseConsole", false);
	Toggles.WaitForDebugger = cp::Config::GetBool("System", "WaitForDebugger", false);

	Toggles.PrintDebugMessages = cp::Config::GetBool("Debug", "PrintDebugMessages", false);
	Toggles.PrintFileLoaderMessages = cp::Config::GetBool("Debug", "PrintFileLoaderMessages", false);
	Toggles.DisplayFileLoadingStatus = cp::Config::GetBool("Debug", "DisplayFileLoadingStatus", false);
	Toggles.DebugMenu = cp::Config::GetBool("Debug", "DebugMenu", true);
	Toggles.WwiseMonitor = cp::Config::GetBool("Debug", "WwiseMonitor", true);

	WindowCreated = cp::Patch::Call(WindowCreatedCallAddr, &WindowCreatedHook);

	if (!WindowCreated)
	{
		return false;
	}

	CommandLineOptions::Install();
	GameHooks::Install();

	if (Toggles.DebugMenu)
	{
		DebugMenu::Install();
	}

	if (Toggles.WwiseMonitor)
	{
		WwiseMonitor::Install();
	}

	cp::Gui::AddPanel("Debug", RenderPanel);

	if (Toggles.WwiseMonitor)
	{
		cp::Gui::AddPanel("Wwise", RenderWwisePanel);
	}

	cp::Gui::AddOverlay(RenderOverlay);

	return true;
}
