#pragma once

#include "Config.h"
#include <filesystem>

namespace Core
{
	// CommunityPatches folder in the game directory
	const std::filesystem::path& GetDirectory();

	// CommunityPatches.ini
	const IniFile& GetConfig();
}
