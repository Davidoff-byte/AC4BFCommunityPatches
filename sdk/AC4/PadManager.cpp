#include "PadManager.h"

const char* Pad::GetPadButtonText(Pad::PadButton button)
{
	switch (button)
	{
		case Pad::PadButton::Button_Invalid:
			return "-";

		case Pad::PadButton::Button1:
			return "A";

		case Pad::PadButton::Button2:
			return "X";

		case Pad::PadButton::Button3:
			return "Y";

		case Pad::PadButton::Button4:
			return "B";

		case Pad::PadButton::PadDown:
			return "D-Pad-Down";

		case Pad::PadButton::PadUp:
			return "D-Pad-Up";

		case Pad::PadButton::PadLeft:
			return "D-Pad-Left";

		case Pad::PadButton::PadRight:
			return "D-Pad-Right";

		case Pad::PadButton::Select:
			return "Select";

		case Pad::PadButton::Start:
			return "Start";

		case Pad::PadButton::ShoulderLeft1:
			return "LT";

		case Pad::PadButton::ShoulderLeft2:
			return "LB";

		case Pad::PadButton::ShoulderRight1:
			return "RT";

		case Pad::PadButton::ShoulderRight2:
			return "RB";

		case Pad::PadButton::StickLeft:
			return "StickLeft";

		case Pad::PadButton::StickRight:
			return "StickRight";
	}

	return "-";
}

bool Pad::ButtonPressed(PadButton button, uint64_t source)
{
	return Hook::CallClassMethod<bool, Pad*, PadButton, uint64_t>(0xA38DF0, this, button, source);
}

bool Pad::ButtonJustPressed(PadButton button, uint64_t source)
{
	return Hook::CallClassMethod<bool, Pad*, PadButton, uint64_t>(0xA38E50, this, button, source);
}