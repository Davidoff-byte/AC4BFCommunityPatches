// Frame rate fixes for the cloth, soft body and ball joint chain simulations.
// Ported from AC4Tweaker's Cloth.cpp.

#include <CommunityPatches/Module.h>
#include <Windows.h>
#include <algorithm>
#include <cmath>

CP_MODULE("ClothFixes", "1.0.0", CP_CATEGORY_FIXES, "Framerate independent cloth, soft body and ball joint simulation")

namespace
{
	constexpr uintptr_t InertiaAddr = 0x6C568F;
	constexpr size_t InertiaSize = 0xC;
	uintptr_t InertiaJumpBack = InertiaAddr + InertiaSize;

	constexpr uintptr_t SoftBodyDampingAddr = 0x57CFED;
	constexpr size_t SoftBodyDampingSize = 0x10;
	uintptr_t SoftBodyDampingJumpBack = SoftBodyDampingAddr + SoftBodyDampingSize;

	constexpr uintptr_t ClothDampingAddr = 0x541B77;
	constexpr size_t ClothDampingSize = 0x8;
	uintptr_t ClothDampingJumpBack = ClothDampingAddr + ClothDampingSize;

	constexpr uintptr_t ClothSpeedDampingAddr = 0x541BB5;
	constexpr size_t ClothSpeedDampingSize = 0x8;
	uintptr_t ClothSpeedDampingJumpBack = ClothSpeedDampingAddr + ClothSpeedDampingSize;

	constexpr uintptr_t BlendFallRateAddr = 0x530744;
	constexpr size_t BlendFallRateSize = 0xA;
	uintptr_t BlendFallRateJumpBack = BlendFallRateAddr + BlendFallRateSize;

	constexpr uintptr_t ClothPoseBlendAddr = 0x53B267;
	constexpr size_t ClothPoseBlendSize = 0x7;
	uintptr_t ClothPoseBlendJumpBack = ClothPoseBlendAddr + ClothPoseBlendSize;

	constexpr uintptr_t SoftBodyPoseBlendAddr = 0x57D37A;
	constexpr size_t SoftBodyPoseBlendSize = 0x8;
	uintptr_t SoftBodyPoseBlendJumpBack = SoftBodyPoseBlendAddr + SoftBodyPoseBlendSize;

	constexpr uintptr_t BallJointPredictAddr = 0x6EED2F;
	constexpr size_t BallJointPredictSize = 0xA;
	uintptr_t BallJointPredictJumpBack = BallJointPredictAddr + BallJointPredictSize;

	constexpr uintptr_t BallJointWritebackAddr = 0x6F0B0B;
	constexpr size_t BallJointWritebackSize = 0xE;
	uintptr_t BallJointWritebackJumpBack = BallJointWritebackAddr + BallJointWritebackSize;

	constexpr uintptr_t ConstraintIterationsAddr = 0x53AFED;
	constexpr size_t ConstraintIterationsSize = 0x9;
	uintptr_t ConstraintIterationsContinue = 0x53AFF6;
	uintptr_t ConstraintIterationsSkip = 0x53B20D;
	constexpr int MaxConstraintIterations = 32;

	constexpr int MaxBallJointChainLength = 64;
	thread_local float BallJointPredictedPositions[MaxBallJointChainLength][4];

	// Same constant the game uses
	constexpr float StepScale = 30.000299f;
	float One = 1.0f;

	struct Settings
	{
		bool InertiaFix = true;
		bool DampingFix = true;
		bool AnimationBlendFix = true;
		bool BallJointCollisionFix = true;
		bool OverrideConstraintIterations = false;
		int ConstraintIterations = 7;
	} Settings;

	struct HookContext
	{
		float Xmm[8][4];
		uint32_t Edi;
		uint32_t Esi;
		uint32_t Ebp;
		uint32_t Esp;
		uint32_t Ebx;
		uint32_t Edx;
		uint32_t Ecx;
		uint32_t Eax;
	};

	typedef void(__cdecl* FixFunc)(HookContext* context);

	float GetLODInstanceDeltaTime(uint32_t lodInstance)
	{
		uint32_t context = *reinterpret_cast<uint32_t*>(lodInstance + 0x54);

		return *reinterpret_cast<float*>(context + 0xB8);
	}

	float GetExactDamping(float scaledRate, float steps)
	{
		if (steps <= 0.0f)
		{
			return scaledRate;
		}

		float rate = scaledRate / steps;

		if (rate <= 0.0f || rate >= 1.0f)
		{
			return scaledRate;
		}

		return 1.0f - powf(1.0f - rate, steps);
	}

	float GetExactLerp(float rate, float steps)
	{
		if (steps <= 0.0f || rate <= 0.0f || rate >= 1.0f)
		{
			return rate;
		}

		return 1.0f - powf(1.0f - rate, steps);
	}

	void __cdecl FixSoftBodyDamping(HookContext* context)
	{
		float steps = context->Xmm[0][0];

		context->Xmm[3][0] = GetExactDamping(context->Xmm[3][0], steps);
		context->Xmm[6][0] = GetExactDamping(context->Xmm[6][0], steps);
	}

	void __cdecl FixClothDamping(HookContext* context)
	{
		float steps = context->Xmm[0][0];

		context->Xmm[1][0] = GetExactDamping(context->Xmm[1][0], steps);
	}

	void __cdecl FixClothSpeedDamping(HookContext* context)
	{
		float steps = *reinterpret_cast<float*>(context->Ebp - 0x4);

		context->Xmm[0][0] = GetExactDamping(context->Xmm[0][0], steps);
	}

	void __cdecl FixClothPoseBlend(HookContext* context)
	{
		float steps = GetLODInstanceDeltaTime(context->Esi) * StepScale;
		float rate = GetExactLerp(context->Xmm[3][0], steps);

		for (int i = 0; i < 4; i++)
		{
			context->Xmm[3][i] = rate;
		}
	}

	void __cdecl FixSoftBodyPoseBlend(HookContext* context)
	{
		float steps = GetLODInstanceDeltaTime(context->Ecx) * StepScale;

		context->Xmm[2][0] = GetExactLerp(context->Xmm[2][0], steps);
	}

	void __cdecl StoreBallJointPrediction(HookContext* context)
	{
		uint32_t index = context->Ecx / 0x10;

		if (index >= MaxBallJointChainLength)
		{
			return;
		}

		for (int i = 0; i < 4; i++)
		{
			BallJointPredictedPositions[index][i] = context->Xmm[3][i];
		}
	}

	void __cdecl FixBallJointWriteback(HookContext* context)
	{
		uint32_t index = (context->Ecx - 0x10) / 0x10;

		if (index >= MaxBallJointChainLength)
		{
			return;
		}

		float steps = *reinterpret_cast<float*>(context->Ebp - 0x100) * StepScale;

		if (steps <= 0.0f || steps >= 1.0f)
		{
			return;
		}

		float* origin = reinterpret_cast<float*>(context->Ebp - 0x80);
		float* finalPosition = context->Xmm[3];
		float* previousPosition = context->Xmm[1];
		float predictedDisplacement[3];
		float correction[3];
		float displacement[3];

		for (int i = 0; i < 3; i++)
		{
			float predictedPosition = BallJointPredictedPositions[index][i] + origin[i];

			predictedDisplacement[i] = predictedPosition - previousPosition[i];
			correction[i] = finalPosition[i] - predictedPosition;
			displacement[i] = finalPosition[i] - previousPosition[i];
		}

		float predictedLength = sqrtf(predictedDisplacement[0] * predictedDisplacement[0] + predictedDisplacement[1] * predictedDisplacement[1] + predictedDisplacement[2] * predictedDisplacement[2]);
		float correctionLength = sqrtf(correction[0] * correction[0] + correction[1] * correction[1] + correction[2] * correction[2]);
		float displacementLength = sqrtf(displacement[0] * displacement[0] + displacement[1] * displacement[1] + displacement[2] * displacement[2]);
		float limit = predictedLength + correctionLength * steps;

		if (displacementLength <= limit)
		{
			return;
		}

		float scale = limit / displacementLength;

		for (int i = 0; i < 3; i++)
		{
			previousPosition[i] = finalPosition[i] - displacement[i] * scale;
		}
	}

	void __declspec(naked) RunFix()
	{
		__asm
		{
			pushad
			sub esp, 0x80
			movups xmmword ptr [esp + 0x00], xmm0
			movups xmmword ptr [esp + 0x10], xmm1
			movups xmmword ptr [esp + 0x20], xmm2
			movups xmmword ptr [esp + 0x30], xmm3
			movups xmmword ptr [esp + 0x40], xmm4
			movups xmmword ptr [esp + 0x50], xmm5
			movups xmmword ptr [esp + 0x60], xmm6
			movups xmmword ptr [esp + 0x70], xmm7
			mov eax, [esp + 0x80 + 0x20 + 0x4]
			push esp
			call eax
			add esp, 0x4
			movups xmm0, xmmword ptr [esp + 0x00]
			movups xmm1, xmmword ptr [esp + 0x10]
			movups xmm2, xmmword ptr [esp + 0x20]
			movups xmm3, xmmword ptr [esp + 0x30]
			movups xmm4, xmmword ptr [esp + 0x40]
			movups xmm5, xmmword ptr [esp + 0x50]
			movups xmm6, xmmword ptr [esp + 0x60]
			movups xmm7, xmmword ptr [esp + 0x70]
			add esp, 0x80
			popad
			ret 0x4
		}
	}

	void __declspec(naked) InertiaStub()
	{
		__asm
		{
			movss xmm0, dword ptr ds:[0x01E619F8]
			divss xmm0, xmm2
			cmp Settings.InertiaFix, 0
			je Skip
			minss xmm0, One

		Skip:
			jmp InertiaJumpBack
		}
	}

	void __declspec(naked) SoftBodyDampingStub()
	{
		__asm
		{
			mulss xmm0, dword ptr ds:[0x01E4E758]
			mulss xmm3, xmm0
			mulss xmm6, xmm0
			cmp Settings.DampingFix, 0
			je Skip
			push offset FixSoftBodyDamping
			call RunFix

		Skip:
			jmp SoftBodyDampingJumpBack
		}
	}

	void __declspec(naked) ClothDampingStub()
	{
		__asm
		{
			cmp Settings.DampingFix, 0
			je Skip
			push offset FixClothDamping
			call RunFix

		Skip:
			movss dword ptr [ebp - 0x4C], xmm1
			mov [ebp - 0x24], edx
			jmp ClothDampingJumpBack
		}
	}

	void __declspec(naked) ClothSpeedDampingStub()
	{
		__asm
		{
			mulss xmm0, dword ptr [ebp - 0x4]
			cmp Settings.DampingFix, 0
			je Skip
			push offset FixClothSpeedDamping
			call RunFix

		Skip:
			mov ecx, [ebp - 0x44]
			jmp ClothSpeedDampingJumpBack
		}
	}

	void __declspec(naked) BlendFallRateStub()
	{
		__asm
		{
			movss xmm0, dword ptr [edi + 0x54]
			cmp Settings.AnimationBlendFix, 0
			je Skip
			mulss xmm0, dword ptr [ebp + 0x8]
			mulss xmm0, dword ptr ds:[0x01E4E758]

		Skip:
			movss dword ptr [ebp - 0x8], xmm0
			jmp BlendFallRateJumpBack
		}
	}

	void __declspec(naked) ClothPoseBlendStub()
	{
		__asm
		{
			maxps xmm3, xmm0
			cmp Settings.AnimationBlendFix, 0
			je Skip
			push offset FixClothPoseBlend
			call RunFix

		Skip:
			movaps xmm0, xmmword ptr [edi + edx]
			jmp ClothPoseBlendJumpBack
		}
	}

	void __declspec(naked) SoftBodyPoseBlendStub()
	{
		__asm
		{
			mulss xmm2, dword ptr [ebp - 0x38]
			cmp Settings.AnimationBlendFix, 0
			je Skip
			push offset FixSoftBodyPoseBlend
			call RunFix

		Skip:
			movaps xmm0, xmm2
			jmp SoftBodyPoseBlendJumpBack
		}
	}

	void __declspec(naked) BallJointPredictStub()
	{
		__asm
		{
			movaps xmmword ptr [ecx + edx], xmm3
			cmp Settings.BallJointCollisionFix, 0
			je Skip
			push offset StoreBallJointPrediction
			call RunFix

		Skip:
			mov eax, [ebp - 0xC60]
			jmp BallJointPredictJumpBack
		}
	}

	void __declspec(naked) BallJointWritebackStub()
	{
		__asm
		{
			cmp Settings.BallJointCollisionFix, 0
			je Skip
			push offset FixBallJointWriteback
			call RunFix

		Skip:
			movaps xmmword ptr [edx + 0x90], xmm3
			movaps xmmword ptr [edx + 0xA0], xmm1
			jmp BallJointWritebackJumpBack
		}
	}

	void __declspec(naked) ConstraintIterationsStub()
	{
		__asm
		{
			movzx eax, cl
			cmp Settings.OverrideConstraintIterations, 0
			je Done
			mov eax, Settings.ConstraintIterations

		Done:
			test eax, eax
			jz Skip
			jmp ConstraintIterationsContinue

		Skip:
			jmp ConstraintIterationsSkip
		}
	}

	bool Install(const char* name, uintptr_t address, size_t size, const void* stub, std::initializer_list<uint8_t> expected)
	{
		if (!cp::Patch::Jump(address, size, stub, expected))
		{
			cp::LogWarning("%s hook not installed", name);

			return false;
		}

		return true;
	}

	void __cdecl RenderPanel(void*)
	{
		ImGui::SeparatorText("Cloth physics");

		if (ImGui::Checkbox("Inertia fix", &Settings.InertiaFix))
		{
			cp::Config::SetBool("Cloth", "InertiaFix", Settings.InertiaFix);
		}

		cp::Gui::Tooltip("Stops cloth from being dragged harder when moving at high FPS.");

		if (ImGui::Checkbox("Damping fix", &Settings.DampingFix))
		{
			cp::Config::SetBool("Cloth", "DampingFix", Settings.DampingFix);
		}

		cp::Gui::Tooltip("Makes cloth damping framerate independent.");

		if (ImGui::Checkbox("Animation blend fix", &Settings.AnimationBlendFix))
		{
			cp::Config::SetBool("Cloth", "AnimationBlendFix", Settings.AnimationBlendFix);
		}

		cp::Gui::Tooltip("Makes the blend towards the animated pose framerate independent.");

		if (ImGui::Checkbox("Ball joint collision fix", &Settings.BallJointCollisionFix))
		{
			cp::Config::SetBool("Cloth", "BallJointCollisionFix", Settings.BallJointCollisionFix);
		}

		cp::Gui::Tooltip("Stops ball joints from shooting out after collisions or outfit changes at high FPS.");

		ImGui::SeparatorText("Constraint iterations");

		if (ImGui::Checkbox("##OverrideConstraintIterations", &Settings.OverrideConstraintIterations))
		{
			cp::Config::SetBool("Cloth", "OverrideConstraintIterations", Settings.OverrideConstraintIterations);
		}

		cp::Gui::Tooltip("Override the iteration count of every cloth.");
		ImGui::SameLine();
		ImGui::BeginDisabled(!Settings.OverrideConstraintIterations);
		ImGui::SetNextItemWidth(300.0f);

		if (ImGui::SliderInt("Constraint iterations", &Settings.ConstraintIterations, 1, MaxConstraintIterations))
		{
			cp::Config::SetInt("Cloth", "ConstraintIterations", Settings.ConstraintIterations);
		}

		ImGui::EndDisabled();
		cp::Gui::HelpMarker("How often per step the game enforces the cloth's constraints, the cloth's own count is 7 at most.\nMore iterations make cloth stretch less and hold its shape better, at a CPU cost per cloth.");
	}
}

bool ModuleLoad()
{
	Settings.InertiaFix = cp::Config::GetBool("Cloth", "InertiaFix", true);
	Settings.DampingFix = cp::Config::GetBool("Cloth", "DampingFix", true);
	Settings.AnimationBlendFix = cp::Config::GetBool("Cloth", "AnimationBlendFix", true);
	Settings.BallJointCollisionFix = cp::Config::GetBool("Cloth", "BallJointCollisionFix", true);
	Settings.OverrideConstraintIterations = cp::Config::GetBool("Cloth", "OverrideConstraintIterations", false);
	Settings.ConstraintIterations = std::clamp(cp::Config::GetInt("Cloth", "ConstraintIterations", 7), 1, MaxConstraintIterations);

	Install("Inertia", InertiaAddr, InertiaSize, &InertiaStub, {
		0xF3, 0x0F, 0x10, 0x05, 0xF8, 0x19, 0xE6, 0x01, 0xF3, 0x0F, 0x5E, 0xC2 });

	Install("Soft body damping", SoftBodyDampingAddr, SoftBodyDampingSize, &SoftBodyDampingStub, {
		0xF3, 0x0F, 0x59, 0x05, 0x58, 0xE7, 0xE4, 0x01, 0xF3, 0x0F, 0x59, 0xD8, 0xF3, 0x0F, 0x59, 0xF0 });

	Install("Cloth damping", ClothDampingAddr, ClothDampingSize, &ClothDampingStub, {
		0xF3, 0x0F, 0x11, 0x4D, 0xB4, 0x89, 0x55, 0xDC });

	Install("Cloth speed damping", ClothSpeedDampingAddr, ClothSpeedDampingSize, &ClothSpeedDampingStub, {
		0xF3, 0x0F, 0x59, 0x45, 0xFC, 0x8B, 0x4D, 0xBC });

	Install("Cloth blend fall rate", BlendFallRateAddr, BlendFallRateSize, &BlendFallRateStub, {
		0xF3, 0x0F, 0x10, 0x47, 0x54, 0xF3, 0x0F, 0x11, 0x45, 0xF8 });

	Install("Cloth pose blend", ClothPoseBlendAddr, ClothPoseBlendSize, &ClothPoseBlendStub, {
		0x0F, 0x5F, 0xD8, 0x0F, 0x28, 0x04, 0x17 });

	Install("Soft body pose blend", SoftBodyPoseBlendAddr, SoftBodyPoseBlendSize, &SoftBodyPoseBlendStub, {
		0xF3, 0x0F, 0x59, 0x55, 0xC8, 0x0F, 0x28, 0xC2 });

	if (Install("Ball joint prediction", BallJointPredictAddr, BallJointPredictSize, &BallJointPredictStub, {
		0x0F, 0x29, 0x1C, 0x11, 0x8B, 0x85, 0xA0, 0xF3, 0xFF, 0xFF }))
	{
		Install("Ball joint writeback", BallJointWritebackAddr, BallJointWritebackSize, &BallJointWritebackStub, {
			0x0F, 0x29, 0x9A, 0x90, 0x00, 0x00, 0x00, 0x0F, 0x29, 0x8A, 0xA0, 0x00, 0x00, 0x00 });
	}

	Install("Constraint iterations", ConstraintIterationsAddr, ConstraintIterationsSize, &ConstraintIterationsStub, {
		0x0F, 0xB6, 0xC1, 0x0F, 0x84, 0x17, 0x02, 0x00, 0x00 });

	cp::Gui::AddPanel("Cloth", RenderPanel);

	return true;
}
