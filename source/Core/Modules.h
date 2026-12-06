#pragma once

#include "Config.h"
#include <filesystem>
#include <string>
#include <vector>

namespace Modules
{
	// Every DLL in the modules folder, loaded or not
	struct Entry
	{
		// File name without extension, the key in [Modules] of CommunityPatches.ini
		std::string Key;
		std::string Name;
		std::string Version;
		std::string Description;
		bool Enabled = true;
		bool Loaded = false;
	};

	// Loads every enabled module from directory. Each module's settings go to configDirectory\<Name>.ini and
	// whether it loads at all is [Modules] <file name> in coreConfig.
	void LoadAll(const std::filesystem::path& directory, const std::filesystem::path& configDirectory, const IniFile& coreConfig);

	// Only changed by LoadAll, safe to read from any thread afterwards
	const std::vector<Entry>& GetEntries();
}
