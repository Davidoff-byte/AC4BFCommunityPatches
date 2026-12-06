#pragma once

// Layouts of the data modules share through the core (cp::GetSharedData). Static data, including the SDK's, is a
// separate copy in every module DLL, so anything one module records for another goes through a named shared block.

#include <CommunityPatches/Module.h>

#include <cstdint>

namespace SharedData
{
	// The id of the object ObjectManager::PreRegisterObject registered last and the name the FastLoadSerializer read
	// last, on the loading thread. Recorded by DebugTools, read by CrashHandler for the crash report.
	struct LastLoadedFile
	{
		uint64_t ID;
		char Name[1024];
	};

	// nullptr only if another module created the block with a different, smaller layout
	inline LastLoadedFile* GetLastLoadedFile()
	{
		return cp::GetSharedData<LastLoadedFile>("LastLoadedFile");
	}

	// Which module controls the camera. Freecam sets FreecamActive while the free camera or the HDRI capture runs, the
	// first person camera stays off meanwhile.
	struct CameraState
	{
		volatile long FreecamActive;
	};

	inline CameraState* GetCameraState()
	{
		return cp::GetSharedData<CameraState>("CameraState");
	}
}
