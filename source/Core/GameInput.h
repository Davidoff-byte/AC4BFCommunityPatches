#pragma once

// The game's own mouse input, used for the GUI cursor. The game reads the mouse through DirectInput and keeps the
// Windows cursor hidden, so the GUI moves its own cursor by the game's mouse deltas.
// Offsets from AC4Tweaker's PadManager.h.

#include <Windows.h>
#include <cstdint>

namespace GameInput
{
	struct KeyboardInput
	{
		int MouseDeltaX;
		int MouseDeltaY;
		int ScrollDelta;
		BYTE MouseLeft;
		BYTE MouseRight;
		BYTE MouseMiddle;
	};

	// Lock id the tweaker used for its own pad locks
	constexpr int InputLockId = 92483535;

	inline void* GetPadManager()
	{
		return *reinterpret_cast<void**>(0x04DD5EDC);
	}

	// PadManager::GetPad(index), nullptr past the last pad
	inline void* GetPad(int index)
	{
		void* padManager = GetPadManager();

		return padManager ? reinterpret_cast<void*(__thiscall*)(void*, int)>(0xA0EB80)(padManager, index) : nullptr;
	}

	// Mouse state of the active pad's device, nullptr until the game has created its pads
	inline KeyboardInput* GetKeyboardInput()
	{
		auto padManager = static_cast<uintptr_t*>(GetPadManager());

		if (!padManager || !padManager[3])
		{
			return nullptr;
		}

		auto pad = reinterpret_cast<uintptr_t*>(reinterpret_cast<uintptr_t*>(padManager[3])[1]);

		if (!pad || !pad[472])
		{
			return nullptr;
		}

		return reinterpret_cast<KeyboardInput*>(pad[472] + 0x21FC0);
	}

	// Pad::IsLocked / Lock / Unlock with the lock id
	inline void SetInputLocked(bool locked)
	{
		for (int i = 0; i < 9; i++)
		{
			void* pad = GetPad(i);

			if (!pad)
			{
				break;
			}

			if (!locked)
			{
				reinterpret_cast<void(__thiscall*)(void*, int, int)>(0xA37890)(pad, InputLockId, 0);
			}
			else if (!reinterpret_cast<bool(__thiscall*)(void*, int, int)>(0xA35560)(pad, InputLockId, 0))
			{
				reinterpret_cast<void(__thiscall*)(void*, int, int)>(0xA38F50)(pad, InputLockId, 0);
			}
		}
	}
}
