// Free camera, camera overrides and HDRI capture. Ported from AC4Tweaker's Camera.cpp and the Camera tab of its GUI.

#include <CommunityPatches/Module.h>
#include <AC4/PadManager.h>
#include <AC4/SharedData.h>
#include <Windows.h>
#include <atomic>
#include <cfloat>
#include <cmath>
#include <cstdio>

CP_MODULE("Freecam", "1.0.0", CP_CATEGORY_DEVELOPER, "Free camera, near/far/FOV overrides and HDRI capture")

namespace
{
	constexpr uintptr_t CameraCopyAddr = 0x4100EA;
	constexpr size_t CameraCopySize = 0x10;
	uintptr_t CameraCopyJumpBack = CameraCopyAddr + CameraCopySize;

	constexpr uintptr_t CameraFOVAddr = 0x410100;
	constexpr size_t CameraFOVSize = 0x8;
	uintptr_t CameraFOVJumpBack = CameraFOVAddr + CameraFOVSize;

	constexpr uintptr_t CameraNearAddr = 0x8A188C;
	constexpr size_t CameraNearSize = 0x12;
	uintptr_t CameraNearJumpBack = CameraNearAddr + CameraNearSize;

	constexpr uintptr_t CameraFarAddr = 0x8A189E;
	constexpr size_t CameraFarSize = 0x12;
	uintptr_t CameraFarJumpBack = CameraFarAddr + CameraFarSize;

	constexpr uintptr_t PadAddExclusiveLockFunc = 0xA38F50;
	constexpr uintptr_t PadRemoveExclusiveLockFunc = 0xA37890;

	constexpr int FreecamLockId = 0x46434D31;

	constexpr float TweakerStepRate = 64.0f;

	constexpr float RadToDeg = 180.0f / 3.14159265f;

	enum class Mode
	{
		None,
		Freecam,
		Hdri,
	};

	enum Request
	{
		RequestNone = 0,
		RequestToggleFreecam,
		RequestToggleHdri,
	};

	struct CameraToggles
	{
		bool OverrideNear = false;
		bool OverrideFar = false;
		bool OverrideFOV = false;
		float Near = 0.1f;
		float Far = 1200.0f;
		float FOV = 0.8075f;
	} Toggles;

	struct FreecamSettings
	{
		float Speed = 1.0f;
		float BoostSpeed = 50.0f;
		float VerticalLookSensitivity = 1.0f;
		float HorizontalLookSensitivity = 1.0f;
		float FOV = 0.8075f;
		float FOVChangeStepSize = 0.005f;
	} Settings;

	struct State
	{
		Mode Current = Mode::None;

		HookMath::Vector4 Position = {};
		HookMath::Quaternion Rotation = {};
		bool OriginalValuesSet = false;
		bool InitializeFromSource = false;

		float Heading = 0.0f;
		float Attitude = 0.0f;
		float Bank = 0.0f;

		LARGE_INTEGER LastStep = {};
		uint32_t LastStepFrame = 0;
	} State;

	struct Hdri
	{
		float Attitude = 0.0f;
		float Bank = -90.0f;
	} Hdri;

	std::atomic<int> PendingRequest = RequestNone;
	std::atomic<Mode> CurrentMode = Mode::None;
	std::atomic<uint32_t> FrameIndex = 0;
	bool InputLocked = false;
	LARGE_INTEGER Frequency = {};

	void SetInputLocked(bool locked)
	{
		for (int i = 0; i < 9; i++)
		{
			Pad* pad = PadManager::GetPad(i);

			if (!pad)
			{
				break;
			}

			Hook::CallClassMethod<void, Pad*, int, int>(locked ? PadAddExclusiveLockFunc : PadRemoveExclusiveLockFunc, pad, FreecamLockId, 0);
		}
	}

	bool IsGameInForeground()
	{
		DWORD processId = 0;
		GetWindowThreadProcessId(GetForegroundWindow(), &processId);

		return processId == GetCurrentProcessId();
	}

	bool IsKeyDown(int key)
	{
		return (GetAsyncKeyState(key) & 0x8000) != 0;
	}

	HookMath::Vector3 GetLook(const HookMath::Quaternion& rotation)
	{
		HookMath::Vector3 look = { 0.0f, 1.0f, 0.0f };

		return rotation * look;
	}

	void UpdateFreecamRotation()
	{
		if (State.Attitude > 360.0f)
		{
			State.Attitude -= 360.0f;
		}

		if (State.Attitude < 0.0f)
		{
			State.Attitude += 360.0f;
		}

		if (State.Bank > 360.0f)
		{
			State.Bank -= 360.0f;
		}

		if (State.Bank < 0.0f)
		{
			State.Bank += 360.0f;
		}

		State.Rotation = HookMath::EulerAnglesToQuaternion(State.Heading, State.Attitude, State.Bank);
	}

	void SetAnglesFromRotation()
	{
		HookMath::Vector3 euler = HookMath::QuaternionToEuler(State.Rotation);
		State.Attitude = euler.y * RadToDeg;
		State.Bank = euler.z * RadToDeg;

		if (fabsf(HookMath::QuatDotProduct(State.Rotation, HookMath::EulerAnglesToQuaternion(State.Heading, State.Attitude, State.Bank))) < 0.9f)
		{
			State.Bank = State.Bank - 180.0f;
			State.Attitude = (State.Attitude + 180.0f) * -1.0f;
		}

		UpdateFreecamRotation();
	}

	void MoveBack()
	{
		HookMath::Vector3 look = GetLook(State.Rotation);

		State.Position.x -= look.x * 0.2f;
		State.Position.y -= look.y * 0.2f;
		State.Position.z -= look.z * 0.2f;
	}

	void SetMode(Mode mode)
	{
		State.Current = mode;
		CurrentMode = mode;

		if (SharedData::CameraState* cameraState = SharedData::GetCameraState())
		{
			cameraState->FreecamActive = mode != Mode::None;
		}
	}

	void StartFreecam()
	{
		State.Position = {};
		State.Rotation = {};
		State.OriginalValuesSet = false;
		State.InitializeFromSource = true;
		SetMode(Mode::Freecam);

		cp::Log("Freecam enabled");
	}

	void StopFreecam()
	{
		SetMode(Mode::None);
		cp::Config::SetFloat("FreecamSettings", "FOV", Settings.FOV);

		cp::Log("Freecam disabled");
	}

	void StartHdri()
	{
		State.Position = {};
		State.Rotation = {};
		State.OriginalValuesSet = false;
		State.InitializeFromSource = true;
		Hdri.Attitude = 0.0f;
		Hdri.Bank = -90.0f;
		SetMode(Mode::Hdri);

		cp::Log("HDRI cam enabled");
	}

	void StopHdri()
	{
		SetMode(Mode::None);

		cp::Log("HDRI cam disabled");
	}

	void HandleRequests()
	{
		int request = PendingRequest.exchange(RequestNone);

		switch (request)
		{
		case RequestToggleFreecam:
			if (State.Current == Mode::Freecam)
			{
				StopFreecam();
			}
			else if (State.Current == Mode::None)
			{
				StartFreecam();
			}

			break;

		case RequestToggleHdri:
			if (State.Current == Mode::Hdri)
			{
				StopHdri();
			}
			else if (State.Current == Mode::None)
			{
				StartHdri();
			}

			break;
		}
	}

	void UpdateFreecam(float deltaTime)
	{
		if (cp::Gui::IsOpen() || !IsGameInForeground())
		{
			return;
		}

		Pad* pad = PadManager::GetPad();

		if (!pad)
		{
			return;
		}

		bool keyboard = pad->IsKeyboard();
		float steps = deltaTime * TweakerStepRate;

		if (keyboard)
		{
			if (pad->IsMouseScrollingUp())
			{
				Settings.FOV += Settings.FOVChangeStepSize;
			}

			if (pad->IsMouseScrollingDown())
			{
				Settings.FOV -= Settings.FOVChangeStepSize;
			}
		}
		else
		{
			if (pad->ButtonPressedNoLock(Pad::PadUp))
			{
				Settings.FOV += Settings.FOVChangeStepSize / 5.0f * steps;
			}

			if (pad->ButtonPressedNoLock(Pad::PadDown))
			{
				Settings.FOV -= Settings.FOVChangeStepSize / 5.0f * steps;
			}
		}

		HookMath::Vector2* delta = pad->GetStickRight();
		float lookScale = keyboard ? 1.0f / 20.0f : steps / 5.0f;

		State.Attitude -= delta->x * lookScale * Settings.HorizontalLookSensitivity;
		State.Bank += delta->y * lookScale * Settings.VerticalLookSensitivity;

		UpdateFreecamRotation();

		bool boost = keyboard ? IsKeyDown(VK_LSHIFT) || IsKeyDown(VK_RSHIFT) : pad->ButtonPressedNoLock(Pad::ShoulderRight1);
		float speed = (boost ? Settings.BoostSpeed : Settings.Speed) / 100.0f * steps;

		bool up = keyboard ? IsKeyDown('Q') : pad->ButtonPressedNoLock(Pad::ShoulderRight2);
		bool down = keyboard ? IsKeyDown('E') : pad->ButtonPressedNoLock(Pad::ShoulderLeft2);
		float upDirection = (up ? 1.0f : 0.0f) - (down ? 1.0f : 0.0f);

		HookMath::Vector2* stickLeft = pad->GetStickLeft();

		HookMath::Vector3 forward = GetLook(State.Rotation);
		State.Position = State.Position + forward * (stickLeft->y * speed);

		HookMath::Vector3 right = { 1.0f, 0.0f, 0.0f };
		right = State.Rotation * right;
		State.Position = State.Position + right * (stickLeft->x * speed);

		State.Position.z += upDirection * speed;
	}

	void UpdateHdri()
	{
		Hdri.Bank += 2.0f / 360.0f;

		State.Attitude = Hdri.Attitude;
		State.Bank = Hdri.Bank;
		State.Rotation = HookMath::EulerAnglesToQuaternion(State.Heading, State.Attitude, State.Bank);

		Hdri.Attitude += 0.1f;

		if (Hdri.Attitude >= 360.0f)
		{
			Hdri.Attitude = 0.0f;

			if (Hdri.Bank > 90.0f)
			{
				StopHdri();
			}
		}
	}

	void Step()
	{
		LARGE_INTEGER now;
		QueryPerformanceCounter(&now);

		float deltaTime = State.LastStep.QuadPart ? (float)(now.QuadPart - State.LastStep.QuadPart) / (float)Frequency.QuadPart : 0.0f;
		State.LastStep = now;

		if (deltaTime > 0.1f)
		{
			deltaTime = 0.1f;
		}

		switch (State.Current)
		{
		case Mode::Freecam:
			UpdateFreecam(deltaTime);
			break;

		case Mode::Hdri:
			UpdateHdri();
			break;

		default:
			break;
		}
	}

	void __cdecl OnCameraUpdate(uint8_t* camera, uint8_t* source)
	{
		auto cameraPosition = reinterpret_cast<HookMath::Vector4*>(camera + 0x10);
		auto cameraRotation = reinterpret_cast<HookMath::Quaternion*>(camera + 0x20);
		auto sourcePosition = reinterpret_cast<HookMath::Vector4*>(source + 0x10);
		auto sourceRotation = reinterpret_cast<HookMath::Quaternion*>(source + 0x20);

		HandleRequests();

		if (State.Current != Mode::None)
		{
			if (!State.OriginalValuesSet)
			{
				State.Position = *sourcePosition;
				State.Rotation = *sourceRotation;
				State.OriginalValuesSet = true;

				if (State.InitializeFromSource)
				{
					State.InitializeFromSource = false;

					if (State.Current == Mode::Hdri)
					{
						State.Attitude = 0.0f;
						State.Bank = 0.0f;
						State.Rotation = HookMath::EulerAnglesToQuaternion(State.Heading, State.Attitude, State.Bank);
					}
					else
					{
						SetAnglesFromRotation();
					}

					MoveBack();
				}
			}

			uint32_t frame = FrameIndex;

			if (frame != State.LastStepFrame)
			{
				State.LastStepFrame = frame;
				Step();
			}
			else if (!State.LastStep.QuadPart)
			{
				QueryPerformanceCounter(&State.LastStep);
			}
		}
		else
		{
			State.LastStep.QuadPart = 0;
		}

		if (State.Current == Mode::None)
		{
			*cameraPosition = *sourcePosition;
			*cameraRotation = *sourceRotation;
		}
		else
		{
			*cameraPosition = State.Position;
			*cameraRotation = State.Rotation;
		}
	}

	void __cdecl OnCameraFOV(uint8_t* camera)
	{
		float* fov = reinterpret_cast<float*>(camera + 0x34);

		switch (State.Current)
		{
		case Mode::Freecam:
			*fov = Settings.FOV;
			break;

		case Mode::Hdri:
			*fov = Toggles.FOV;
			break;

		default:
			if (Toggles.OverrideFOV)
			{
				*fov = Toggles.FOV;
			}

			break;
		}
	}

	void __declspec(naked) CameraCopy()
	{
		__asm
		{
			pushad
			pushfd
			sub esp, 0x80
			movups [esp], xmm0
			movups [esp + 0x10], xmm1
			movups [esp + 0x20], xmm2
			movups [esp + 0x30], xmm3
			movups [esp + 0x40], xmm4
			movups [esp + 0x50], xmm5
			movups [esp + 0x60], xmm6
			movups [esp + 0x70], xmm7

			push edi
			push esi
			call OnCameraUpdate
			add esp, 0x8

			movups xmm0, [esp]
			movups xmm1, [esp + 0x10]
			movups xmm2, [esp + 0x20]
			movups xmm3, [esp + 0x30]
			movups xmm4, [esp + 0x40]
			movups xmm5, [esp + 0x50]
			movups xmm6, [esp + 0x60]
			movups xmm7, [esp + 0x70]
			add esp, 0x80
			popfd
			popad
			jmp CameraCopyJumpBack
		}
	}

	void __declspec(naked) CameraFOV()
	{
		__asm
		{
			fstp dword ptr [esi + 0x34]

			pushad
			sub esp, 0x80
			movups [esp], xmm0
			movups [esp + 0x10], xmm1
			movups [esp + 0x20], xmm2
			movups [esp + 0x30], xmm3
			movups [esp + 0x40], xmm4
			movups [esp + 0x50], xmm5
			movups [esp + 0x60], xmm6
			movups [esp + 0x70], xmm7

			push esi
			call OnCameraFOV
			add esp, 0x4

			movups xmm0, [esp]
			movups xmm1, [esp + 0x10]
			movups xmm2, [esp + 0x20]
			movups xmm3, [esp + 0x30]
			movups xmm4, [esp + 0x40]
			movups xmm5, [esp + 0x50]
			movups xmm6, [esp + 0x60]
			movups xmm7, [esp + 0x70]
			add esp, 0x80
			popad

			mov ecx, 0x02ABE550
			jmp CameraFOVJumpBack
		}
	}

	void __declspec(naked) CameraNear()
	{
		__asm
		{
			cmp Toggles.OverrideNear, 0
			je Original

			fld dword ptr [Toggles.Near]
			fstp dword ptr [edi + 0x44]
			jmp CameraNearJumpBack

		Original:
			cmp byte ptr [eax + 0x16F], 0
			je Done
			fld dword ptr [eax + 0x174]
			fstp dword ptr [edi + 0x44]

		Done:
			jmp CameraNearJumpBack
		}
	}

	void __declspec(naked) CameraFar()
	{
		__asm
		{
			cmp Toggles.OverrideFar, 0
			je Original

			fld dword ptr [Toggles.Far]
			fstp dword ptr [edi + 0x48]
			jmp CameraFarJumpBack

		Original:
			cmp byte ptr [eax + 0x170], 0
			je Done
			fld dword ptr [eax + 0x178]
			fstp dword ptr [edi + 0x48]

		Done:
			jmp CameraFarJumpBack
		}
	}

	bool IsInputLockingMode(Mode mode)
	{
		return mode == Mode::Freecam || mode == Mode::Hdri;
	}

	void __cdecl OnPresent(void*, void*, CP_PresentPhase phase, int32_t)
	{
		if (phase != CP_PRESENT_BEFORE)
		{
			return;
		}

		FrameIndex++;

		if (cp::Gui::IsOpen())
		{
			return;
		}

		bool locked = IsInputLockingMode(CurrentMode);

		if (locked != InputLocked)
		{
			SetInputLocked(locked);
			InputLocked = locked;
		}
	}

	void __cdecl ToggleFreecamKey(void*)
	{
		PendingRequest = RequestToggleFreecam;
	}

	const char* DragHelp = "Click and drag to edit value.\nHold SHIFT/ALT for faster/slower edit.\nDouble-click or CTRL+click to input value.";

	void DragSetting(const char* label, float* value, float speed, float min, float max, const char* section, const char* key, const char* tooltip = nullptr)
	{
		ImGui::SetNextItemWidth(300.0f);
		ImGui::DragFloat(label, value, speed, min, max);

		if (ImGui::IsItemDeactivatedAfterEdit())
		{
			cp::Config::SetFloat(section, key, *value);
		}

		if (tooltip)
		{
			cp::Gui::Tooltip(tooltip);
		}

		cp::Gui::HelpMarker(DragHelp);
	}

	void OverrideSetting(const char* label, bool* enabled, float* value, const char* enabledKey, const char* valueKey, const char* tooltip, const char* valueTooltip = nullptr)
	{
		ImGui::PushID(label);

		if (ImGui::Checkbox("##Override", enabled))
		{
			cp::Config::SetBool("CameraToggles", enabledKey, *enabled);
		}

		cp::Gui::Tooltip(tooltip);
		ImGui::SameLine();
		ImGui::PopID();

		ImGui::SetNextItemWidth(273.0f);
		ImGui::DragFloat(label, value, 0.01f);

		if (ImGui::IsItemDeactivatedAfterEdit())
		{
			cp::Config::SetFloat("CameraToggles", valueKey, *value);
		}

		if (valueTooltip)
		{
			cp::Gui::Tooltip(valueTooltip);
		}

		cp::Gui::HelpMarker(DragHelp);
	}

	const char* GetModeName(Mode mode)
	{
		switch (mode)
		{
		case Mode::Freecam:
			return "Freecam";

		case Mode::Hdri:
			return "HDRI capture";

		default:
			return "Game camera";
		}
	}

	void __cdecl RenderPanel(void*)
	{
		Mode mode = CurrentMode;

		ImGui::SeparatorText("Camera overrides");

		OverrideSetting("Near", &Toggles.OverrideNear, &Toggles.Near, "OverrideNear", "Near", "Override near.");
		OverrideSetting("Far", &Toggles.OverrideFar, &Toggles.Far, "OverrideFar", "Far", "Override far.");
		OverrideSetting("FOV", &Toggles.OverrideFOV, &Toggles.FOV, "OverrideFOV", "FOV", "Override FOV.", "Measured in radians.");

		ImGui::SeparatorText("Freecam");

		ImGui::Text("Active: %s", GetModeName(mode));

		if (ImGui::Button(mode == Mode::Freecam ? "Disable freecam" : "Enable freecam"))
		{
			PendingRequest = RequestToggleFreecam;
		}

		cp::Gui::Tooltip("Toggles freecam on or off (also with the Freecam.ToggleFreecam key, F5 by default).\nMove with WASD or the left stick, look with the mouse or the right stick, Q/E or the bumpers for up/down, hold Shift or the right trigger to boost.");

		if (ImGui::CollapsingHeader("Freecam Settings"))
		{
			DragSetting("Speed", &Settings.Speed, 0.01f, 0.0f, FLT_MAX, "FreecamSettings", "Speed");
			DragSetting("Boost speed", &Settings.BoostSpeed, 0.01f, 0.0f, FLT_MAX, "FreecamSettings", "BoostSpeed");
			DragSetting("Vertical look sensitivity", &Settings.VerticalLookSensitivity, 0.01f, 0.0f, 0.0f, "FreecamSettings", "VerticalLookSensitivity");
			DragSetting("Horizontal look sensitivity", &Settings.HorizontalLookSensitivity, 0.01f, 0.0f, 0.0f, "FreecamSettings", "HorizontalLookSensitivity");
			DragSetting("FOV##Freecam", &Settings.FOV, 0.01f, 0.0f, 0.0f, "FreecamSettings", "FOV", "Can be changed by scrolling up or down while the freecam is active.\nMeasured in radians.");
			DragSetting("FOV change step size", &Settings.FOVChangeStepSize, 0.001f, 0.0f, 0.0f, "FreecamSettings", "FOVChangeStepSize", "Changes how much scrolling affects the freecam FOV.");
		}

		ImGui::SeparatorText("HDRI");

		if (ImGui::Button(mode == Mode::Hdri ? "Stop HDRI capture" : "Capture HDRI"))
		{
			PendingRequest = RequestToggleHdri;
		}

		cp::Gui::Tooltip("Sweeps the camera through every direction from the current position, 0.1 degrees per frame, for recording an HDRI. Close the window after starting it.");
	}
}

bool ModuleLoad()
{
	QueryPerformanceFrequency(&Frequency);

	Toggles.OverrideNear = cp::Config::GetBool("CameraToggles", "OverrideNear", false);
	Toggles.OverrideFar = cp::Config::GetBool("CameraToggles", "OverrideFar", false);
	Toggles.OverrideFOV = cp::Config::GetBool("CameraToggles", "OverrideFOV", false);
	Toggles.Near = cp::Config::GetFloat("CameraToggles", "Near", 0.1f);
	Toggles.Far = cp::Config::GetFloat("CameraToggles", "Far", 1200.0f);
	Toggles.FOV = cp::Config::GetFloat("CameraToggles", "FOV", 0.8075f);

	Settings.Speed = cp::Config::GetFloat("FreecamSettings", "Speed", 1.0f);
	Settings.BoostSpeed = cp::Config::GetFloat("FreecamSettings", "BoostSpeed", 50.0f);
	Settings.VerticalLookSensitivity = cp::Config::GetFloat("FreecamSettings", "VerticalLookSensitivity", 1.0f);
	Settings.HorizontalLookSensitivity = cp::Config::GetFloat("FreecamSettings", "HorizontalLookSensitivity", 1.0f);
	Settings.FOV = cp::Config::GetFloat("FreecamSettings", "FOV", 0.8075f);
	Settings.FOVChangeStepSize = cp::Config::GetFloat("FreecamSettings", "FOVChangeStepSize", 0.005f);

	if (!cp::Patch::Jump(CameraCopyAddr, CameraCopySize, &CameraCopy, {
		0x0F, 0x28, 0x47, 0x10, 0x0F, 0x29, 0x46, 0x10, 0x0F, 0x28, 0x47, 0x20, 0x0F, 0x29, 0x46, 0x20 }))
	{
		return false;
	}

	if (!cp::Patch::Jump(CameraFOVAddr, CameraFOVSize, &CameraFOV, { 0xB9, 0x50, 0xE5, 0xAB, 0x02, 0xD9, 0x5E, 0x34 }))
	{
		cp::LogWarning("Camera FOV hook not installed, the freecam and FOV override keep the game's FOV");
	}

	if (!cp::Patch::Jump(CameraNearAddr, CameraNearSize, &CameraNear, {
		0x80, 0xB8, 0x6F, 0x01, 0x00, 0x00, 0x00, 0x74, 0x09, 0xD9, 0x80, 0x74, 0x01, 0x00, 0x00, 0xD9, 0x5F, 0x44 }))
	{
		cp::LogWarning("Near plane override not installed");
	}

	if (!cp::Patch::Jump(CameraFarAddr, CameraFarSize, &CameraFar, {
		0x80, 0xB8, 0x70, 0x01, 0x00, 0x00, 0x00, 0x74, 0x09, 0xD9, 0x80, 0x78, 0x01, 0x00, 0x00, 0xD9, 0x5F, 0x48 }))
	{
		cp::LogWarning("Far plane override not installed");
	}

	cp::Gui::AddPresentCallback(OnPresent);
	cp::Gui::AddKeybind("ToggleFreecam", VK_F5, ToggleFreecamKey);
	cp::Gui::AddPanel("Camera", RenderPanel);

	return true;
}
