// Frame rate unlock with a precise frame limiter, and the fixes needed to run above 60 FPS.
// Ported from AC4Tweaker's FrameLimiter.cpp, Elevator.cpp and the mouse look part of Camera.cpp.

#include <CommunityPatches/Module.h>
#include <Windows.h>
#include <mmsystem.h>
#include <cstdio>

#pragma comment(lib, "winmm.lib")

#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif

CP_MODULE("FrameRate", "1.0.0", CP_CATEGORY_FIXES, "Frame rate unlock with a precise frame limiter, and the elevator and mouse look fixes for high frame rates")

namespace
{
	constexpr uintptr_t ReadTickCallAddr = 0xA0471D;

	constexpr uintptr_t GameFrameCapJumpAddr = 0xA04745;

	constexpr uintptr_t ElevatorStepAddr = 0x19B1CB5;
	constexpr size_t ElevatorStepSize = 0x59;
	uintptr_t ElevatorStepJumpBack = ElevatorStepAddr + ElevatorStepSize;

	constexpr uintptr_t MouseCurveInputAddr = 0x7EB9DF;
	constexpr size_t MouseCurveInputSize = 0xB;
	uintptr_t MouseCurveInputJumpBack = MouseCurveInputAddr + MouseCurveInputSize;
	uintptr_t MouseCurveFunc = 0x7DA2C0;

	constexpr uintptr_t ShipMouseInputAddr = 0x196FBD4;
	constexpr size_t ShipMouseInputSize = 0xF;
	uintptr_t ShipMouseInputJumpBack = ShipMouseInputAddr + ShipMouseInputSize;

	constexpr uintptr_t IsPadInputFunc = 0xA11BB0;
	constexpr uintptr_t PadManagerAddr = 0x4DD5EDC;
	constexpr uintptr_t MouseUsedLastAddr = 0x4DD3E39;
	constexpr uintptr_t CameraClockAddr = 0x2ABE4D0;

	constexpr float BaseFrameTime = 0.033333f;

	struct Settings
	{
		float FPSLimit = 0.0f;
		bool ElevatorFix = true;
		bool MouseLookFix = true;
	} Settings;

	namespace Limiter
	{
		HANDLE Timer = nullptr;
		bool Initialized = false;
		bool Reset = true;
		double TicksPerSecond = 0.0;
		double SpinTicks = 0.0;
		volatile double FrameTicks = 0.0;
		double NextFrameTick = 0.0;

		uint64_t(__cdecl* ReadTick)() = nullptr;

		void Initialize()
		{
			LARGE_INTEGER frequency;
			QueryPerformanceFrequency(&frequency);
			TicksPerSecond = (double)frequency.QuadPart;

			Timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);

			if (Timer)
			{
				SpinTicks = TicksPerSecond * 0.001;
			}
			else
			{
				timeBeginPeriod(1);
				SpinTicks = TicksPerSecond * 0.002;
			}

			Initialized = true;
		}

		void SetLimit(float fps)
		{
			if (!Initialized)
			{
				Initialize();
			}

			FrameTicks = fps > 0.0f ? TicksPerSecond / fps : 0.0;
		}

		double ReadTicks()
		{
			LARGE_INTEGER ticks;
			QueryPerformanceCounter(&ticks);

			return (double)ticks.QuadPart;
		}

		void SleepTicks(double ticks)
		{
			if (Timer)
			{
				LARGE_INTEGER dueTime;
				dueTime.QuadPart = -(LONGLONG)(ticks * 10000000.0 / TicksPerSecond);

				if (SetWaitableTimerEx(Timer, &dueTime, 0, nullptr, nullptr, nullptr, 0))
				{
					WaitForSingleObject(Timer, INFINITE);
				}
			}
			else
			{
				Sleep((DWORD)(ticks * 1000.0 / TicksPerSecond));
			}
		}

		void WaitForNextFrame()
		{
			double frameTicks = FrameTicks;

			if (frameTicks <= 0.0)
			{
				Reset = true;
				return;
			}

			double now = ReadTicks();

			if (Reset)
			{
				Reset = false;
				NextFrameTick = now + frameTicks;
				return;
			}

			double remaining = NextFrameTick - now;

			if (remaining > SpinTicks)
			{
				SleepTicks(remaining - SpinTicks);
			}

			while (now < NextFrameTick)
			{
				YieldProcessor();
				now = ReadTicks();
			}

			NextFrameTick += frameTicks;

			if (NextFrameTick < now)
			{
				NextFrameTick = now + frameTicks;
			}
		}

		uint64_t __cdecl ReadTickHook()
		{
			WaitForNextFrame();

			return ReadTick();
		}
	}

	void __declspec(naked) ElevatorStep()
	{
		__asm
		{
			cmp Settings.ElevatorFix, 0
			je Original

			mulss xmm0, dword ptr [esi + 0xF4]
			push edi
			mov eax, [esi + 0xA60]
			lea edi, [eax + eax * 2]
			shl edi, 4
			add edi, [esi + 0xA30]
			cmp byte ptr [edi + 0x25], 0
			jmp ElevatorStepJumpBack

		Original:
			mulss xmm0, dword ptr ds:[0x0270D9D8]
			mulss xmm0, dword ptr ds:[0x01E3F24C]
			comiss xmm0, dword ptr ds:[0x01E3E854]
			push edi
			jbe Negative
			addss xmm0, xmm1
			jmp Round

		Negative:
			subss xmm0, xmm1

		Round:
			cvttss2si eax, xmm0
			xorps xmm0, xmm0
			cvtsi2ss xmm0, eax
			mov eax, [esi + 0xA60]
			lea edi, [eax + eax * 2]
			shl edi, 4
			add edi, [esi + 0xA30]
			mulss xmm0, xmm1
			cmp byte ptr [edi + 0x25], 0
			mulss xmm0, dword ptr ds:[0x0270D9D4]
			mulss xmm0, dword ptr [esi + 0xF4]
			jmp ElevatorStepJumpBack
		}
	}

	namespace MouseLook
	{
		float GetCameraFrameTime()
		{
			uintptr_t clock = *reinterpret_cast<uintptr_t*>(*reinterpret_cast<uintptr_t*>(CameraClockAddr) + 0x4);

			return *reinterpret_cast<float*>(clock + 0x18);
		}

		void __cdecl ScaleMouseCounts(float* counts)
		{
			float frameTime = GetCameraFrameTime();

			if (frameTime <= 0.0f)
			{
				return;
			}

			float scale = BaseFrameTime / frameTime;

			counts[0] *= scale;
			counts[1] *= scale;
		}

		namespace Window
		{
			struct Sample
			{
				float X;
				float Y;
				float FrameTime;
			};

			constexpr int MaxSamples = 256;
			Sample Samples[MaxSamples];
			int First = 0;
			int Count = 0;
			uintptr_t LastCamera = 0;

			Sample& At(int index)
			{
				return Samples[(First + index) % MaxSamples];
			}
		}

		void AverageMouseCounts(uintptr_t camera, float* counts)
		{
			float frameTime = GetCameraFrameTime();

			if (frameTime <= 0.0f)
			{
				return;
			}

			if (camera != Window::LastCamera)
			{
				Window::First = 0;
				Window::Count = 0;
				Window::LastCamera = camera;
			}

			if (Window::Count == Window::MaxSamples)
			{
				Window::First = (Window::First + 1) % Window::MaxSamples;
				Window::Count--;
			}

			Window::Sample& sample = Window::At(Window::Count);
			sample.X = counts[0];
			sample.Y = counts[1];
			sample.FrameTime = frameTime;
			Window::Count++;

			float sumFrameTime = 0.0f;

			for (int i = 0; i < Window::Count; i++)
			{
				sumFrameTime += Window::At(i).FrameTime;
			}

			while (Window::Count > 1 && sumFrameTime - Window::At(0).FrameTime >= BaseFrameTime)
			{
				sumFrameTime -= Window::At(0).FrameTime;
				Window::First = (Window::First + 1) % Window::MaxSamples;
				Window::Count--;
			}

			float sumX = 0.0f;
			float sumY = 0.0f;
			sumFrameTime = 0.0f;

			for (int i = 0; i < Window::Count; i++)
			{
				Window::Sample& s = Window::At(i);
				sumX += s.X;
				sumY += s.Y;
				sumFrameTime += s.FrameTime;
			}

			float scale = BaseFrameTime / sumFrameTime;

			counts[0] = sumX * scale;
			counts[1] = sumY * scale;
		}

		bool IsMouseInput()
		{
			void* padManager = *reinterpret_cast<void**>(PadManagerAddr);
			int isPadInput = reinterpret_cast<int(__thiscall*)(void*)>(IsPadInputFunc)(padManager);

			return isPadInput == 0 && *reinterpret_cast<uint8_t*>(MouseUsedLastAddr) != 0;
		}

		void __cdecl FixGroundCameraInput(uintptr_t camera, uint32_t isMouse, float* frameTime)
		{
			float* input = reinterpret_cast<float*>(camera + 0x2C0);

			if (isMouse & 0xFF)
			{
				AverageMouseCounts(camera, input);
			}
			else if (IsMouseInput())
			{
				*frameTime = BaseFrameTime;
			}
		}

		void __declspec(naked) CurveInput()
		{
			__asm
			{
				cmp Settings.MouseLookFix, 0
				je Original

				pushad
				lea ecx, [ebp - 0x1C]
				push ecx
				push dword ptr [ebp - 0x18]
				push esi
				call FixGroundCameraInput
				add esp, 0xC
				popad

			Original:
				mov eax, [ebp - 0x18]
				push eax
				mov ecx, esi
				call MouseCurveFunc
				jmp MouseCurveInputJumpBack
			}
		}

		void __declspec(naked) ShipInput()
		{
			__asm
			{
				cmp Settings.MouseLookFix, 0
				je Original

				pushad
				lea ecx, [ebp - 0x40]
				push ecx
				call ScaleMouseCounts
				add esp, 0x4
				popad

			Original:
				movaps xmm0, xmmword ptr ds:[0x02707610]
				mulps xmm0, xmmword ptr [ebp - 0x40]
				movaps xmmword ptr [ebp - 0x40], xmm0
				jmp ShipMouseInputJumpBack
			}
		}
	}

	void __cdecl RenderPanel(void*)
	{
		ImGui::SeparatorText("Frame rate");

		bool unlimited = Settings.FPSLimit <= 0.0f;
		char format[32];
		snprintf(format, sizeof(format), unlimited ? "Unlimited" : "%%.0f FPS");

		ImGui::SetNextItemWidth(300.0f);

		if (ImGui::SliderFloat("FPS limit", &Settings.FPSLimit, 0.0f, 360.0f, format))
		{
			Limiter::SetLimit(Settings.FPSLimit);
		}

		if (ImGui::IsItemDeactivatedAfterEdit())
		{
			cp::Config::SetFloat("FrameRate", "FPSLimit", Settings.FPSLimit);
		}

		cp::Gui::HelpMarker("0 removes the limit. Ctrl+click to type a value.\nThe game's own limit is a rough 60 FPS with uneven frame times, this limiter paces frames evenly at any rate.");

		ImGui::SeparatorText("High frame rate fixes");

		if (ImGui::Checkbox("Elevator fix", &Settings.ElevatorFix))
		{
			cp::Config::SetBool("FrameRate", "ElevatorFix", Settings.ElevatorFix);
		}

		cp::Gui::HelpMarker("Stops the Abstergo elevators from getting stuck above 120 FPS and moving too fast above 60 FPS.");

		if (ImGui::Checkbox("Mouse look fix", &Settings.MouseLookFix))
		{
			cp::Config::SetBool("FrameRate", "MouseLookFix", Settings.MouseLookFix);
		}

		cp::Gui::HelpMarker("Keeps mouse camera and ship helm sensitivity the same at any FPS (matches the game at 30 FPS).");
	}
}

bool ModuleLoad()
{
	Settings.FPSLimit = cp::Config::GetFloat("FrameRate", "FPSLimit", 0.0f);
	Settings.ElevatorFix = cp::Config::GetBool("FrameRate", "ElevatorFix", true);
	Settings.MouseLookFix = cp::Config::GetBool("FrameRate", "MouseLookFix", true);

	Limiter::ReadTick = cp::Patch::Call(ReadTickCallAddr, &Limiter::ReadTickHook);

	if (!Limiter::ReadTick)
	{
		return false;
	}

	Limiter::SetLimit(Settings.FPSLimit);

	if (!cp::Patch::Bytes(GameFrameCapJumpAddr, { 0x77 }, { 0xEB }))
	{
		cp::LogWarning("Couldn't remove the game's frame cap, the frame rate stays limited to about 60 FPS");
	}

	if (!cp::Patch::Jump(ElevatorStepAddr, ElevatorStepSize, &ElevatorStep, {
		0xF3, 0x0F, 0x59, 0x05, 0xD8, 0xD9, 0x70, 0x02, 0xF3, 0x0F, 0x59, 0x05, 0x4C, 0xF2, 0xE3, 0x01,
		0x0F, 0x2F, 0x05, 0x54, 0xE8, 0xE3, 0x01, 0x57, 0x76, 0x06, 0xF3, 0x0F, 0x58, 0xC1, 0xEB, 0x04,
		0xF3, 0x0F, 0x5C, 0xC1, 0xF3, 0x0F, 0x2C, 0xC0, 0x0F, 0x57, 0xC0, 0xF3, 0x0F, 0x2A, 0xC0, 0x8B,
		0x86, 0x60, 0x0A, 0x00, 0x00, 0x8D, 0x3C, 0x40, 0xC1, 0xE7, 0x04, 0x03, 0xBE, 0x30, 0x0A, 0x00,
		0x00, 0xF3, 0x0F, 0x59, 0xC1, 0x80, 0x7F, 0x25, 0x00, 0xF3, 0x0F, 0x59, 0x05, 0xD4, 0xD9, 0x70,
		0x02, 0xF3, 0x0F, 0x59, 0x86, 0xF4, 0x00, 0x00, 0x00 }))
	{
		cp::LogWarning("Elevator fix not installed, elevators can get stuck above 120 FPS");
	}

	if (!cp::Patch::Jump(MouseCurveInputAddr, MouseCurveInputSize, &MouseLook::CurveInput, {
		0x8B, 0x45, 0xE8, 0x50, 0x8B, 0xCE, 0xE8, 0xD6, 0xE8, 0xFE, 0xFF }))
	{
		cp::LogWarning("Mouse look fix not installed for the ground camera, its mouse sensitivity depends on the frame rate");
	}

	if (!cp::Patch::Jump(ShipMouseInputAddr, ShipMouseInputSize, &MouseLook::ShipInput, {
		0x0F, 0x28, 0x05, 0x10, 0x76, 0x70, 0x02, 0x0F, 0x59, 0x45, 0xC0, 0x0F, 0x29, 0x45, 0xC0 }))
	{
		cp::LogWarning("Mouse look fix not installed for the ship helm, its mouse sensitivity depends on the frame rate");
	}

	cp::Gui::AddPanel("Frame Rate", RenderPanel);

	if (Settings.FPSLimit > 0.0f)
	{
		cp::Log("Frame rate limited to %.0f FPS", Settings.FPSLimit);
	}
	else
	{
		cp::Log("Frame rate unlimited");
	}

	return true;
}
