// CPU side performance fixes: task scheduler wake-ups, the multithreaded (deferred context) renderer the game ships
// switched off on PC, the global shader parameter cache lock and per frame render thread work.
// Ported from AC4Tweaker's Performance.cpp. Mostly AI reversed.

#include <CommunityPatches/Module.h>
#include <Windows.h>
#include <d3d11.h>

CP_MODULE("Performance", "1.0.0", CP_CATEGORY_PERFORMANCE, "CPU performance fixes: task scheduler wake-ups, multithreaded rendering, shader parameter cache lock and render thread work")

namespace
{
	constexpr uintptr_t BeginFrameClockAddr = 0x470035;
	constexpr size_t BeginFrameClockSize = 0x5;
	uintptr_t BeginFrameClockJumpBack = BeginFrameClockAddr + BeginFrameClockSize;
	uintptr_t UpdateSystemClock = 0xA04AB0;

	constexpr uintptr_t CommandBufferFlagAddr = 0x89EC7A;
	constexpr size_t CommandBufferFlagSize = 0x7;
	uintptr_t CommandBufferFlagJumpBack = CommandBufferFlagAddr + CommandBufferFlagSize;

	constexpr uintptr_t GraphicsMultithreadingFlagAddr = 0x4DCF0F0;

	constexpr uintptr_t DrawManagerAddr = 0x4DD0D88;
	constexpr uintptr_t RendererCommandBufferFlagOffset = 0xF98;

	constexpr uintptr_t IrradianceCheckAddr = 0x89D2D4;
	constexpr size_t IrradianceCheckSize = 0x7;
	uintptr_t IrradianceRender = 0x89D2DD;
	uintptr_t IrradianceSkip = 0x89D2E9;

	constexpr uintptr_t FlushContextAddr = 0x89043F;
	constexpr size_t FlushContextSize = 0x5;
	uintptr_t FlushContextJumpBack = FlushContextAddr + FlushContextSize;
	uintptr_t FlushContext = 0x8C69B0;

	constexpr uintptr_t ParameterCacheAddr = 0x8BE160;
	constexpr size_t ParameterCacheSize = 0x6;
	uintptr_t ParameterCacheJumpBack = ParameterCacheAddr + ParameterCacheSize;
	constexpr uintptr_t ParameterCacheEntriesOffset = 0x4C;
	constexpr uintptr_t ParameterCacheCountOffset = 0x52;
	constexpr uintptr_t ParameterCacheEntrySize = 20;

	constexpr uintptr_t WakeWorkersAddr = 0xA1B931;
	constexpr size_t WakeWorkersSize = 0x5;
	uintptr_t WakeWorkersJumpBack = WakeWorkersAddr + WakeWorkersSize;
	constexpr uintptr_t WakeAllWorkersAddr = 0xA1B450;

	constexpr uintptr_t WorkerWaitAddr = 0xA32726;
	constexpr size_t WorkerWaitSize = 0x5;
	uintptr_t WorkerWaitJumpBack = WorkerWaitAddr + WorkerWaitSize;

	constexpr uintptr_t SchedulerLockOffset = 0x3DC;
	constexpr uintptr_t SchedulerIdleWorkersOffset = 0x370;
	constexpr uintptr_t SchedulerIdleWorkerCountOffset = 0x376;
	constexpr uintptr_t SchedulerWakeCallsOffset = 0x3C4;
	constexpr uintptr_t SchedulerActiveWorkersOffset = 0x3CC;

	constexpr uintptr_t WorkerWakeEventOffset = 0x138;
	constexpr uintptr_t WorkerRestrictedOffset = 0x1E4;

	constexpr uintptr_t TaskExcludedWorkerOffset = 0x24;
	constexpr uintptr_t TaskRestrictedOffset = 0xBC;
	constexpr int TaskExecuteVtableIndex = 7;

	constexpr uintptr_t MacroTaskExecuteAddr = 0x4067C0;

	constexpr uintptr_t TurbulenceManagerContextOffset = 0x2C;
	constexpr uintptr_t RenderContextDeviceContextOffset = 0x8;

	constexpr uintptr_t TurbulenceObjectDrawAddr = 0x870720;
	constexpr size_t TurbulenceObjectDrawSize = 0x5;
	uintptr_t TurbulenceObjectDrawJumpBack = TurbulenceObjectDrawAddr + TurbulenceObjectDrawSize;
	uintptr_t TurbulenceObjectDraw = 0x857940;

	constexpr uintptr_t ParticlesPassCallAddr = 0x89DDEC;
	constexpr size_t ParticlesPassCallSize = 0xE;
	uintptr_t ParticlesPassJumpBack = 0x89DE58;
	uintptr_t RecordPass = 0x8983B0;
	uintptr_t ImmediatePass = 0x89CEC0;

	constexpr uintptr_t GetAppliedGraphicsOptionsAddr = 0x82A700;
	constexpr uintptr_t GraphicsOptionsPhysXOffset = 0x34;

	constexpr uintptr_t TurbulenceSunLightAddr = 0x845094;
	constexpr size_t TurbulenceSunLightSize = 0x5;
	uintptr_t TurbulenceSunLightJumpBack = TurbulenceSunLightAddr + TurbulenceSunLightSize;
	uintptr_t TurbulenceSunLight = 0x83D110;

	struct Settings
	{
		int IrradianceUpdateInterval = 5;
		bool WakeOneWorkerForMacroTasks = true;
		int WorkerSpinMicroseconds = 100;
		bool MultithreadedRendering = true;
		bool StripedParameterCacheLock = true;
		bool SkipCommandListFlush = true;
	} Settings;

	struct PerformanceState
	{
		double TicksPerMicrosecond = 0.0;
		unsigned int IrradianceRenderCount = 0;
		uint8_t IrradianceUpdateThisRender = 1;
		bool DriverThreadingKnown = false;
		bool DriverConcurrentCreates = false;
		bool DriverCommandLists = false;
		uint8_t ParticlesOnRenderThread = 0;
		bool MultithreadedRenderingInstalled = false;
		uint8_t CommandBufferFlag = 0;
	} State;

	LONGLONG Now()
	{
		LARGE_INTEGER ticks;
		QueryPerformanceCounter(&ticks);

		return ticks.QuadPart;
	}

	uint8_t* GetRenderer()
	{
		uint8_t* drawManager = *reinterpret_cast<uint8_t**>(DrawManagerAddr);

		if (!drawManager)
		{
			return nullptr;
		}

		return *reinterpret_cast<uint8_t**>(drawManager + 0x8);
	}

	void UpdateMultithreadedRendering()
	{
		State.CommandBufferFlag = (State.MultithreadedRenderingInstalled && Settings.MultithreadedRendering) ? 1 : 0;

		uint8_t* renderer = GetRenderer();

		if (renderer)
		{
			renderer[RendererCommandBufferFlagOffset] = State.CommandBufferFlag;
		}
	}

	bool IsGraphicsMultithreadingEnabled()
	{
		return *reinterpret_cast<uint8_t*>(GraphicsMultithreadingFlagAddr) != 0;
	}

	void QueryDriverThreading()
	{
		if (State.DriverThreadingKnown)
		{
			return;
		}

		ID3D11Device* device = static_cast<ID3D11Device*>(cp::GetD3D11Device());

		if (!device)
		{
			return;
		}

		D3D11_FEATURE_DATA_THREADING threading = {};

		if (SUCCEEDED(device->CheckFeatureSupport(D3D11_FEATURE_THREADING, &threading, sizeof(threading))))
		{
			State.DriverConcurrentCreates = threading.DriverConcurrentCreates != FALSE;
			State.DriverCommandLists = threading.DriverCommandLists != FALSE;
			State.DriverThreadingKnown = true;
			cp::Log("D3D11 driver concurrent creates %d, driver command lists %d", threading.DriverConcurrentCreates, threading.DriverCommandLists);
		}
	}

	void __stdcall ApplyMultithreadedRendering()
	{
		uint8_t* options = reinterpret_cast<uint8_t*(__cdecl*)()>(GetAppliedGraphicsOptionsAddr)();
		State.ParticlesOnRenderThread = (options && *reinterpret_cast<int*>(options + GraphicsOptionsPhysXOffset) != 0) ? 1 : 0;

		uint8_t* renderer = GetRenderer();

		if (!renderer)
		{
			return;
		}

		if (renderer[RendererCommandBufferFlagOffset] != State.CommandBufferFlag)
		{
			UpdateMultithreadedRendering();
		}
	}

	void __stdcall UpdateIrradianceDecision()
	{
		int interval = Settings.IrradianceUpdateInterval;

		if (interval <= 0)
		{
			State.IrradianceUpdateThisRender = 0;
			return;
		}

		State.IrradianceUpdateThisRender = (State.IrradianceRenderCount % (unsigned int)interval) == 0 ? 1 : 0;
		State.IrradianceRenderCount++;
	}

	struct alignas(64) CacheStripe
	{
		SRWLOCK Lock = SRWLOCK_INIT;
	};

	constexpr int CacheStripeCount = 256;
	CacheStripe CacheStripes[CacheStripeCount];

	thread_local int ParameterCacheMissDepth = 0;

	void __declspec(naked) ParameterCacheOriginal()
	{
		__asm
		{
			push ebp
			mov ebp, esp
			sub esp, 0xC
			jmp ParameterCacheJumpBack
		}
	}

	typedef void*(__fastcall* ParameterCacheFunc)(uint8_t*, void*, int, int, int, unsigned int, int);

	void* FindParameterCacheEntry(uint8_t* object, int source, bool byKey, int key)
	{
		uint8_t* entries = *reinterpret_cast<uint8_t**>(object + ParameterCacheEntriesOffset);
		unsigned int count = *reinterpret_cast<uint16_t*>(object + ParameterCacheCountOffset);

		for (unsigned int i = 0; i < count; i++)
		{
			uint8_t* entry = entries + i * ParameterCacheEntrySize;

			if (byKey)
			{
				if (entry[0] == 1 && *reinterpret_cast<int*>(entry + 4) == key)
				{
					return *reinterpret_cast<void**>(entry + 12);
				}
			}
			else
			{
				if (entry[0] == 0 && *reinterpret_cast<int*>(entry + 8) == source)
				{
					return *reinterpret_cast<void**>(entry + 12);
				}
			}
		}

		return nullptr;
	}

	void* __fastcall ParameterCacheHook(uint8_t* object, void* unused, int source, int byKey, int key, unsigned int count, int context)
	{
		ParameterCacheFunc original = reinterpret_cast<ParameterCacheFunc>(&ParameterCacheOriginal);
		bool lookupByKey = (byKey & 0xFF) != 0;

		if (!Settings.StripedParameterCacheLock || ParameterCacheMissDepth > 0)
		{
			return original(object, unused, source, byKey, key, count, context);
		}

		if ((!source && !lookupByKey) || !count)
		{
			return nullptr;
		}

		SRWLOCK* stripe = &CacheStripes[(reinterpret_cast<uintptr_t>(object) >> 6) % CacheStripeCount].Lock;

		AcquireSRWLockShared(stripe);
		void* data = FindParameterCacheEntry(object, source, lookupByKey, key);
		ReleaseSRWLockShared(stripe);

		if (data)
		{
			return data;
		}

		AcquireSRWLockExclusive(stripe);
		ParameterCacheMissDepth++;
		data = original(object, unused, source, byKey, key, count, context);
		ParameterCacheMissDepth--;
		ReleaseSRWLockExclusive(stripe);

		return data;
	}

	void __stdcall WakeWorkersForTask(uint8_t* scheduler, uint8_t* task)
	{
		auto wakeAll = reinterpret_cast<void(__thiscall*)(uint8_t*)>(WakeAllWorkersAddr);

		if (!Settings.WakeOneWorkerForMacroTasks || (*reinterpret_cast<uintptr_t**>(task))[TaskExecuteVtableIndex] != MacroTaskExecuteAddr)
		{
			wakeAll(scheduler);
			return;
		}

		LPCRITICAL_SECTION lock = *reinterpret_cast<LPCRITICAL_SECTION*>(scheduler + SchedulerLockOffset);
		uint8_t* excludedWorker = *reinterpret_cast<uint8_t**>(task + TaskExcludedWorkerOffset);
		bool restricted = *reinterpret_cast<int*>(task + TaskRestrictedOffset) == 1;
		uint8_t* worker = nullptr;
		bool anyIdle = false;

		EnterCriticalSection(lock);

		uint8_t** idleWorkers = *reinterpret_cast<uint8_t***>(scheduler + SchedulerIdleWorkersOffset);
		int idleCount = *reinterpret_cast<uint16_t*>(scheduler + SchedulerIdleWorkerCountOffset);
		anyIdle = idleCount != 0;

		for (int i = idleCount - 1; i >= 0; i--)
		{
			uint8_t* candidate = idleWorkers[i];

			if (candidate == excludedWorker || (restricted && candidate[WorkerRestrictedOffset]))
			{
				continue;
			}

			worker = candidate;

			for (int j = i; j < idleCount - 1; j++)
			{
				idleWorkers[j] = idleWorkers[j + 1];
			}

			*reinterpret_cast<uint16_t*>(scheduler + SchedulerIdleWorkerCountOffset) = (uint16_t)(idleCount - 1);
			(*reinterpret_cast<uint32_t*>(scheduler + SchedulerWakeCallsOffset))++;
			(*reinterpret_cast<uint32_t*>(scheduler + SchedulerActiveWorkersOffset))++;
			break;
		}

		LeaveCriticalSection(lock);

		if (worker)
		{
			SetEvent(*reinterpret_cast<HANDLE*>(worker + WorkerWakeEventOffset));
		}
		else if (anyIdle)
		{
			wakeAll(scheduler);
		}
	}

	void __stdcall WaitForWorkerWake(HANDLE* wakeEvent)
	{
		int spinMicroseconds = Settings.WorkerSpinMicroseconds;

		if (spinMicroseconds > 0)
		{
			LONGLONG spinEnd = Now() + (LONGLONG)(State.TicksPerMicrosecond * spinMicroseconds);

			do
			{
				for (int i = 0; i < 64; i++)
				{
					YieldProcessor();
				}

				if (WaitForSingleObject(*wakeEvent, 0) == WAIT_OBJECT_0)
				{
					return;
				}
			}
			while (Now() < spinEnd);
		}

		WaitForSingleObject(*wakeEvent, INFINITE);
	}

	struct TurbulenceDrawState
	{
		CRITICAL_SECTION Lock;
		uint8_t* Manager = nullptr;
		uint32_t SavedContext = 0;
		int Depth = 0;
	} TurbulenceDraw;

	void __stdcall LockTurbulenceManager()
	{
		EnterCriticalSection(&TurbulenceDraw.Lock);
	}

	void __stdcall UnlockTurbulenceManager()
	{
		LeaveCriticalSection(&TurbulenceDraw.Lock);
	}

	void __stdcall BeginTurbulenceObjectDraw(uint8_t* manager, uint8_t* drawParameters)
	{
		EnterCriticalSection(&TurbulenceDraw.Lock);

		if (TurbulenceDraw.Depth++ > 0)
		{
			return;
		}

		uint8_t* renderContext = *reinterpret_cast<uint8_t**>(drawParameters + 0x4);
		uint32_t deviceContext = renderContext ? *reinterpret_cast<uint32_t*>(renderContext + RenderContextDeviceContextOffset) : 0;

		TurbulenceDraw.Manager = manager;
		TurbulenceDraw.SavedContext = *reinterpret_cast<uint32_t*>(manager + TurbulenceManagerContextOffset);

		if (deviceContext)
		{
			*reinterpret_cast<uint32_t*>(manager + TurbulenceManagerContextOffset) = deviceContext;
		}
	}

	void __stdcall EndTurbulenceObjectDraw()
	{
		if (--TurbulenceDraw.Depth == 0)
		{
			*reinterpret_cast<uint32_t*>(TurbulenceDraw.Manager + TurbulenceManagerContextOffset) = TurbulenceDraw.SavedContext;
		}

		LeaveCriticalSection(&TurbulenceDraw.Lock);
	}

	void __declspec(naked) TurbulenceObjectDrawStub()
	{
		__asm
		{
			pushad
			push edi
			push ecx
			call BeginTurbulenceObjectDraw
			popad
			call TurbulenceObjectDraw
			pushad
			call EndTurbulenceObjectDraw
			popad
			jmp TurbulenceObjectDrawJumpBack
		}
	}

	void __declspec(naked) ParticlesPassStub()
	{
		__asm
		{
			cmp State.ParticlesOnRenderThread, 0
			jz RecordOnWorker
			push 0x027D6730
			mov ecx, esi
			call ImmediatePass
			jmp ParticlesPassJumpBack

		RecordOnWorker:
			push 0
			push 0x027D6730
			mov ecx, esi
			call RecordPass
			jmp ParticlesPassJumpBack
		}
	}

	void __declspec(naked) TurbulenceSunLightStub()
	{
		__asm
		{
			pushad
			call LockTurbulenceManager
			popad
			call TurbulenceSunLight
			pushad
			call UnlockTurbulenceManager
			popad
			jmp TurbulenceSunLightJumpBack
		}
	}

	void __declspec(naked) BeginFrameClockStub()
	{
		__asm
		{
			call UpdateSystemClock
			pushad
			call ApplyMultithreadedRendering
			popad
			jmp BeginFrameClockJumpBack
		}
	}

	void __declspec(naked) CommandBufferFlagStub()
	{
		__asm
		{
			push eax
			mov al, State.CommandBufferFlag
			mov byte ptr [esi + 0xF98], al
			pop eax
			jmp CommandBufferFlagJumpBack
		}
	}

	void __declspec(naked) IrradianceCheckStub()
	{
		__asm
		{
			cmp byte ptr [esi + 0xA3], 0
			jz SkipIrradiance
			pushad
			call UpdateIrradianceDecision
			popad
			cmp State.IrradianceUpdateThisRender, 0
			jz SkipIrradiance
			jmp IrradianceRender

		SkipIrradiance:
			jmp IrradianceSkip
		}
	}

	void __declspec(naked) FlushContextStub()
	{
		__asm
		{
			cmp Settings.SkipCommandListFlush, 0
			jnz SkipFlush
			call FlushContext

		SkipFlush:
			jmp FlushContextJumpBack
		}
	}

	void __declspec(naked) WakeWorkersStub()
	{
		__asm
		{
			pushad
			push ebx
			push edi
			call WakeWorkersForTask
			popad
			jmp WakeWorkersJumpBack
		}
	}

	void __declspec(naked) WorkerWaitStub()
	{
		__asm
		{
			pushad
			push ecx
			call WaitForWorkerWake
			popad
			jmp WorkerWaitJumpBack
		}
	}

	void __cdecl RenderPanel(void*)
	{
		ImGui::SeparatorText("Rendering");

		ImGui::BeginDisabled(!State.MultithreadedRenderingInstalled);

		if (ImGui::Checkbox("Multithreaded rendering", &Settings.MultithreadedRendering))
		{
			UpdateMultithreadedRendering();
			cp::Config::SetBool("Performance", "MultithreadedRendering", Settings.MultithreadedRendering);
		}

		ImGui::EndDisabled();

		cp::Gui::Tooltip("Records the render passes on the worker threads with D3D11 deferred contexts.\nThe path is in the game but was switched off on PC.");

		if (ImGui::Checkbox("Skip command list flush", &Settings.SkipCommandListFlush))
		{
			cp::Config::SetBool("Performance", "SkipCommandListFlush", Settings.SkipCommandListFlush);
		}

		cp::Gui::Tooltip("The render thread flushes the D3D11 context after every batch of command lists.\nPresent submits the work anyway.");

		if (ImGui::Checkbox("Per object parameter cache lock", &Settings.StripedParameterCacheLock))
		{
			cp::Config::SetBool("Performance", "StripedParameterCacheLock", Settings.StripedParameterCacheLock);
		}

		cp::Gui::Tooltip("Shader parameter lookups while recording draws all go through one global lock.\nThis looks up existing entries under a per object lock instead.");

		ImGui::SetNextItemWidth(200.0f);
		ImGui::SliderInt("Irradiance update interval", &Settings.IrradianceUpdateInterval, 0, 8);

		if (ImGui::IsItemDeactivatedAfterEdit())
		{
			cp::Config::SetInt("Performance", "IrradianceUpdateInterval", Settings.IrradianceUpdateInterval);
		}

		cp::Gui::Tooltip("Runs the irradiance update pass every Nth frame, 1 is every frame (game default), 0 never.\n0 makes ground and other meshes go missing.");

		ImGui::SeparatorText("Task scheduler");

		if (ImGui::Checkbox("Wake one worker for macro tasks", &Settings.WakeOneWorkerForMacroTasks))
		{
			cp::Config::SetBool("Performance", "WakeOneWorkerForMacroTasks", Settings.WakeOneWorkerForMacroTasks);
		}

		cp::Gui::Tooltip("The game wakes every idle worker for every task it pushes, only one of them can run a macro task.");

		ImGui::SetNextItemWidth(200.0f);
		ImGui::SliderInt("Worker spin before sleep (us)", &Settings.WorkerSpinMicroseconds, 0, 1000);

		if (ImGui::IsItemDeactivatedAfterEdit())
		{
			cp::Config::SetInt("Performance", "WorkerSpinMicroseconds", Settings.WorkerSpinMicroseconds);
		}

		cp::Gui::Tooltip("Idle workers keep polling for new tasks this long before sleeping in the kernel, 0 is the game default.");
	}
}

bool ModuleLoad()
{
	Settings.IrradianceUpdateInterval = cp::Config::GetInt("Performance", "IrradianceUpdateInterval", 5);
	Settings.WakeOneWorkerForMacroTasks = cp::Config::GetBool("Performance", "WakeOneWorkerForMacroTasks", true);
	Settings.WorkerSpinMicroseconds = cp::Config::GetInt("Performance", "WorkerSpinMicroseconds", 100);
	Settings.MultithreadedRendering = cp::Config::GetBool("Performance", "MultithreadedRendering", true);
	Settings.StripedParameterCacheLock = cp::Config::GetBool("Performance", "StripedParameterCacheLock", true);
	Settings.SkipCommandListFlush = cp::Config::GetBool("Performance", "SkipCommandListFlush", true);

	LARGE_INTEGER frequency;
	QueryPerformanceFrequency(&frequency);
	State.TicksPerMicrosecond = frequency.QuadPart / 1000000.0;

	InitializeCriticalSection(&TurbulenceDraw.Lock);

	if (!cp::Patch::Jump(WakeWorkersAddr, WakeWorkersSize, &WakeWorkersStub, { 0xE8, 0x1A, 0xFB, 0xFF, 0xFF }))
	{
		cp::LogWarning("Wake one worker for macro tasks not installed");
	}

	if (!cp::Patch::Jump(WorkerWaitAddr, WorkerWaitSize, &WorkerWaitStub, { 0xE8, 0x95, 0x4E, 0xDE, 0xFF }))
	{
		cp::LogWarning("Worker spin before sleep not installed");
	}

	if (!cp::Patch::Jump(ParameterCacheAddr, ParameterCacheSize, &ParameterCacheHook, { 0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x0C }))
	{
		cp::LogWarning("Per object parameter cache lock not installed");
	}

	if (!cp::Patch::Jump(FlushContextAddr, FlushContextSize, &FlushContextStub, { 0xE8, 0x6C, 0x65, 0x03, 0x00 }))
	{
		cp::LogWarning("Skip command list flush not installed");
	}

	if (!cp::Patch::Jump(IrradianceCheckAddr, IrradianceCheckSize, &IrradianceCheckStub, { 0x80, 0xBE, 0xA3, 0x00, 0x00, 0x00, 0x00 }))
	{
		cp::LogWarning("Irradiance update interval not installed");
	}

	bool multithreadedRendering = cp::Patch::Jump(TurbulenceObjectDrawAddr, TurbulenceObjectDrawSize, &TurbulenceObjectDrawStub, { 0xE8, 0x1B, 0x72, 0xFE, 0xFF });
	multithreadedRendering = cp::Patch::Jump(TurbulenceSunLightAddr, TurbulenceSunLightSize, &TurbulenceSunLightStub, { 0xE8, 0x77, 0x80, 0xFF, 0xFF }) && multithreadedRendering;
	multithreadedRendering = cp::Patch::Jump(ParticlesPassCallAddr, ParticlesPassCallSize, &ParticlesPassStub, {
		0x6A, 0x00, 0x68, 0x30, 0x67, 0x7D, 0x02, 0x8B, 0xCE, 0xE8, 0xB6, 0xA5, 0xFF, 0xFF }) && multithreadedRendering;

	if (multithreadedRendering)
	{
		multithreadedRendering = cp::Patch::Jump(CommandBufferFlagAddr, CommandBufferFlagSize, &CommandBufferFlagStub, { 0xC6, 0x86, 0x98, 0x0F, 0x00, 0x00, 0x00 })
			&& cp::Patch::Jump(BeginFrameClockAddr, BeginFrameClockSize, &BeginFrameClockStub, { 0xE8, 0x76, 0x4A, 0x59, 0x00 });
	}

	if (!multithreadedRendering)
	{
		cp::LogWarning("Multithreaded rendering not installed");
	}

	State.MultithreadedRenderingInstalled = multithreadedRendering;
	UpdateMultithreadedRendering();

	cp::Gui::AddPanel("Performance", RenderPanel);

	return true;
}
