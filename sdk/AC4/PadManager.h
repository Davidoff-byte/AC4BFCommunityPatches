#pragma once

#include <windows.h>
#include "Global.h"
#include "HookMath.h"
#include "Log.h"

class KeyboardInput
{
public:
	struct Delta
	{
		int x;
		int y;
	};

	Delta m_MouseDelta;
	int m_ScrollDelta;
	BYTE m_MouseLeft;
	BYTE m_MouseRight;
	BYTE m_MouseMiddle;

	inline bool IsMouseLeftDown()
	{
		return (m_MouseLeft & 0x80) == 0x80;
	}

	inline bool IsMouseRightDown()
	{
		return (m_MouseRight & 0x80) == 0x80;
	}

	inline bool IsMouseMiddleDown()
	{
		return (m_MouseMiddle & 0x80) == 0x80;
	}
};

class Pad : public ManagedObject
{
public:
	enum PadButton
	{
		Button_Invalid = 0xFFFFFFFF,
		Button1 = 0x0,
		Button2 = 0x1,
		Button3 = 0x2,
		Button4 = 0x3,
		PadDown = 0x4,
		PadLeft = 0x5,
		PadUp = 0x6,
		PadRight = 0x7,
		Select = 0x8,
		Start = 0x9,
		ShoulderLeft1 = 0xA,
		ShoulderLeft2 = 0xB,
		ShoulderRight1 = 0xC,
		ShoulderRight2 = 0xD,
		StickLeft = 0xE,
		StickRight = 0xF,
		NbButtons = 0x10,
	};

	enum PadStick
	{
		Left = 0x0,
		Right = 0x1,
		NbSticks = 0x2,
	};

	char padding_0000[432];
	bool m_LastFrame[16];
	bool m_ThisFrame[16];
	uint64_t m_LastFrameTimeStamp;
	uint64_t m_ThisFrameTimeStamp;
	uint64_t m_ButtonPressTimeStamp[16];
	uint64_t m_LastFrameEngineTimeStamp;
	uint64_t m_ThisFrameEngineTimeStamp;
	uint64_t m_ButtonPressEngineTimeStamp[16];
	float m_ButtonValues[16];

	static const char* GetPadButtonText(PadButton button);

	inline void SetInputLocked(bool locked)
	{
		bool alreadyLocked = Hook::CallClassMethod<bool, Pad*, int, int>(0xA35560, this, 92483535, 0);

		if (locked)
		{
			if (!alreadyLocked)
			{
				Hook::CallClassMethod<void, Pad*, int, int>(0xA38F50, this, 92483535, 0);
			}
		}
		else
		{
				Hook::CallClassMethod<void, Pad*, int, int>(0xA37890, this, 92483535, 0);
		}
	}

	inline bool IsMouseLeftPressed()
	{
		return *((BYTE*)this + 465) || *((BYTE*)this + 460);
	}

	inline bool IsMouseRightPressed()
	{
		return *((BYTE*)this + 474) || *((BYTE*)this + 458);
	}

	inline bool IsMouseMiddlePressed()
	{
		return *((BYTE*)this + 477);
	}

	inline bool IsMouseScrollingUp()
	{
		return *((float*)this + 110) || *((float*)this + 96);
	}

	inline bool IsMouseScrollingDown()
	{
		return *((float*)this + 111) || *((float*)this + 97);
	}

	inline bool IsQPressed()
	{
		return *((BYTE*)this + 8) || *((BYTE*)this + 28);
	}

	inline bool IsEPressed()
	{
		return *((BYTE*)this + 451) || *((BYTE*)this + 467);
	}

	inline bool IsKeyboard()
	{
		int padIndex = ((int*)this)[473];
		return padIndex == 0;
	}

	inline Pad* GetParentPad()
	{
		return ((Pad**)this)[472];
	}

	inline HookMath::Vector2* GetStickLeft()
	{
		return ((HookMath::Vector2*)this + 104);
	}

	inline HookMath::Vector2* GetStickRight()
	{
		return ((HookMath::Vector2*)this + 106);
	}

	inline KeyboardInput* GetRealKeyboardInput()
	{
		return (KeyboardInput*)(((BYTE*)GetParentPad()) + 0x21FC0);
	}

	bool ButtonPressed(PadButton button, uint64_t source);
	bool ButtonJustPressed(PadButton button, uint64_t source);

	inline bool ButtonPressedNoLock(PadButton button)
	{
		switch (button)
		{
		case Button1:
			return m_ThisFrame[8];

		case Button2:
			return m_ThisFrame[9];

		case Button3:
			return m_ThisFrame[10];

		case Button4:
			return m_ThisFrame[11];

		case PadDown:
			return m_ThisFrame[12];

		case PadLeft:
			return m_ThisFrame[13];

		case PadUp:
			return m_ThisFrame[14];

		case PadRight:
			return m_ThisFrame[15];

		case Select:
			return m_ThisFrame[0];

		case Start:
			return m_ThisFrame[1];

		case ShoulderLeft1:
			return m_ThisFrame[2];

		case ShoulderLeft2:
			return m_ThisFrame[3];

		case ShoulderRight1:
			return m_ThisFrame[4];

		case ShoulderRight2:
			return m_ThisFrame[5];

		case StickLeft:
			return m_ThisFrame[6];

		case StickRight:
			return m_ThisFrame[7];
		}

		return false;
	}
};

class PadManager
{
public:
	inline static PadManager* GetInstance()
	{
		return *(PadManager**)0x04DD5EDC;
	}

	inline static Pad* GetPad()
	{
		if (!GetInstance())
		{
			return 0;
		}

		int* padInfo = ((int**)GetInstance())[3];

		if (!padInfo)
		{
			return 0;
		}

		return (Pad*)padInfo[1];
	}

	inline static Pad* GetPad(int padIndex)
	{
		PadManager* instance = GetInstance();

		if (!instance)
		{
			return nullptr;
		}

		return Hook::CallClassMethod<Pad*, PadManager*, int>(0xA0EB80, instance, padIndex);
	}

	inline static void SetInputsLocked(bool locked)
	{
		for (int i = 0; i < 9; i++)
		{
			Pad* pad = PadManager::GetPad(i);

			if (!pad)
			{
				break;
			}

			pad->SetInputLocked(locked);
		}
	}
};