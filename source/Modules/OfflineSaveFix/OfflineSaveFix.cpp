// Stops an online related object from being written to save files, which tends to crash the game when there is no
// online connection. Ported from AC4Tweaker.

#include <CommunityPatches/Module.h>

CP_MODULE("OfflineSaveFix", "1.0.0", CP_CATEGORY_FIXES, "Keeps an online related object out of save files, which crashes the game without an online connection")

namespace
{
	constexpr uintptr_t LookupAddr = 0x7AAC83;
}

bool ModuleLoad()
{
	if (!cp::Patch::Bytes(LookupAddr,
		{ 0x8B, 0x45, 0x08, 0x50, 0xE8, 0x04, 0xD3, 0xD5, 0xFF, 0x8B, 0xC8, 0xE8, 0xED, 0x8C, 0xD6, 0xFF },
		{ 0xB8, 0x01, 0x00, 0x00, 0x00, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90 }))
	{
		return false;
	}

	cp::Log("Installed");

	return true;
}
