#pragma once

#include <CommunityPatches/Module.h>
#include <Windows.h>
#include <cstdint>

namespace DebugTools
{
	struct Settings
	{
		bool UseConsole = false;
		bool WaitForDebugger = false;
		bool PrintDebugMessages = false;
		bool PrintFileLoaderMessages = false;
		bool DisplayFileLoadingStatus = false;
		bool DebugMenu = true;
		bool WwiseMonitor = true;
	};

	inline Settings Toggles;

	void Print(const char* format, ...);

	namespace Console
	{
		void Open();
		void Close();
	}

	namespace CommandLineOptions
	{
		void Install();
		void RenderSection();
	}

	namespace DebugMenu
	{
		void Install();
	}

	namespace GameHooks
	{
		void Install();
		void RenderLoadingStatus();
	}

	namespace WwiseMonitor
	{
		void Install();
		void RenderPanel();
	}
}
