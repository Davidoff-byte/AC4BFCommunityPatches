// Frame profiler, ported from AC4Tweaker's FrameProfiler.cpp. Improved by Claude.

#include "Profiler.h"

#include <algorithm>
#include <cstdio>
#include <intrin.h>
#include <unordered_map>

namespace FrameProfiler
{
	namespace
	{
		constexpr uintptr_t TaskExecuteAddr = 0xA3279D;
		constexpr size_t TaskExecuteSize = 0x9;
		uintptr_t TaskExecuteJumpBack = TaskExecuteAddr + TaskExecuteSize;

		constexpr uintptr_t EndFrameWaitAddr = 0x45C203;
		constexpr size_t EndFrameWaitSize = 0x6;
		uintptr_t EndFrameWaitJumpBack = 0x45C224;

		constexpr uintptr_t EndFrameTaskPendingOffset = 0x1A50;

		constexpr uintptr_t ImmediatePassAddr = 0x88DB70;
		constexpr size_t ImmediatePassSize = 0x6;
		uintptr_t ImmediatePassJumpBack = 0x88DB9E;

		constexpr uintptr_t CommandBufferWaitAddr = 0x89035B;
		constexpr size_t CommandBufferWaitSize = 0x5;
		uintptr_t CommandBufferWaitJumpBack = CommandBufferWaitAddr + CommandBufferWaitSize;
		uintptr_t ScimitarWaitForSingleObject = 0x8175C0;

		constexpr uintptr_t ExecuteCommandListAddr = 0x8903A3;
		constexpr size_t ExecuteCommandListSize = 0x5;
		uintptr_t ExecuteCommandListJumpBack = ExecuteCommandListAddr + ExecuteCommandListSize;
		uintptr_t ExecuteCommandListFunc = 0x8C6980;

		constexpr uintptr_t RecordCommandBufferAddr = 0x89BF39;
		constexpr size_t RecordCommandBufferSize = 0x5;
		uintptr_t RecordCommandBufferJumpBack = RecordCommandBufferAddr + RecordCommandBufferSize;
		uintptr_t RecordCommandBufferFunc = 0x889180;

		constexpr uintptr_t FinishCommandListAddr = 0x89BF41;
		constexpr size_t FinishCommandListSize = 0x5;
		uintptr_t FinishCommandListJumpBack = FinishCommandListAddr + FinishCommandListSize;
		uintptr_t FinishCommandListFunc = 0x8C6940;

		constexpr uintptr_t ResetContextStateAddr = 0x8903E3;
		constexpr size_t ResetContextStateSize = 0x5;
		uintptr_t ResetContextStateJumpBack = ResetContextStateAddr + ResetContextStateSize;
		uintptr_t ResetContextStateFunc = 0x8849A0;

		constexpr uintptr_t AfterCommandListAddr = 0x8903B2;
		constexpr size_t AfterCommandListSize = 0x7;
		uintptr_t AfterCommandListJumpBack = AfterCommandListAddr + AfterCommandListSize;

		constexpr int SectionCount = 6;
		const char* SectionNames[SectionCount] =
		{
			"> wait for BuildCommandBuffer",
			"> ExecuteCommandList",
			"> BuildCommandBuffer record",
			"> FinishCommandList",
			"> reset context state",
			"> after ExecuteCommandList",
		};

		constexpr uintptr_t SleepImportAddr = 0x1E3A204;
		constexpr uintptr_t SleepExImportAddr = 0x1E3A1B0;
		constexpr uintptr_t SwitchToThreadImportAddr = 0x1E3A280;
		constexpr uintptr_t WaitForSingleObjectImportAddr = 0x1E3A208;
		constexpr uintptr_t WaitForMultipleObjectsImportAddr = 0x1E3A370;
		constexpr uintptr_t WaitForMultipleObjectsExImportAddr = 0x1E3A1AC;
		constexpr uintptr_t EnterCriticalSectionImportAddr = 0x1E3A260;

		constexpr uintptr_t AdaptiveLockFuncAddr = 0xD587F0;
		constexpr uintptr_t AdaptiveLockFuncSize = 0xA;

		enum WaitKind
		{
			WaitKind_Sleep,
			WaitKind_SleepEx,
			WaitKind_SwitchToThread,
			WaitKind_WaitForSingleObject,
			WaitKind_WaitForMultipleObjects,
			WaitKind_WaitForMultipleObjectsEx,
			WaitKind_EnterCriticalSection,
		};

		const char* WaitKindNames[] =
		{
			"Sleep",
			"SleepEx",
			"SwitchToThread",
			"WaitForSingleObject",
			"WaitForMultipleObjects",
			"WaitForMultipleObjectsEx",
			"EnterCriticalSection",
		};

		typedef VOID(WINAPI* SleepFunc)(DWORD);
		typedef DWORD(WINAPI* SleepExFunc)(DWORD, BOOL);
		typedef BOOL(WINAPI* SwitchToThreadFunc)();
		typedef DWORD(WINAPI* WaitForSingleObjectFunc)(HANDLE, DWORD);
		typedef DWORD(WINAPI* WaitForMultipleObjectsFunc)(DWORD, const HANDLE*, BOOL, DWORD);
		typedef DWORD(WINAPI* WaitForMultipleObjectsExFunc)(DWORD, const HANDLE*, BOOL, DWORD, BOOL);
		typedef VOID(WINAPI* EnterCriticalSectionFunc)(LPCRITICAL_SECTION);

		SleepFunc RealSleep = nullptr;
		SleepExFunc RealSleepEx = nullptr;
		SwitchToThreadFunc RealSwitchToThread = nullptr;
		WaitForSingleObjectFunc RealWaitForSingleObject = nullptr;
		WaitForMultipleObjectsFunc RealWaitForMultipleObjects = nullptr;
		WaitForMultipleObjectsExFunc RealWaitForMultipleObjectsEx = nullptr;
		EnterCriticalSectionFunc RealEnterCriticalSection = nullptr;

		struct WaitEntry
		{
			char Label[96] = {};
			LONGLONG Ticks = 0;
			LONGLONG MaxTicks = 0;
			int Count = 0;
		};

		constexpr uintptr_t TaskNameOffset = 0xB0;
		constexpr uintptr_t TaskAffinityOffset = 0xB4;
		constexpr int TaskExecuteVtableIndex = 7;

		struct TaskEntry
		{
			const char* Name = nullptr;
			int Affinity = 0;
			LONGLONG Ticks = 0;
			LONGLONG MaxTicks = 0;
			int Count = 0;
			char Label[24] = {};
		};

		struct ThreadEntry
		{
			LONGLONG BusyTicks = 0;
			int Affinities = 0;
		};

		struct ProfilerState
		{
			SRWLOCK Lock = SRWLOCK_INIT;
			double TicksPerMs = 0.0;
			LONGLONG WindowStart = 0;
			int Frames = 0;
			LONGLONG EndFrameWaitTicks = 0;
			LONGLONG EndFrameWaitMaxTicks = 0;
			LONGLONG PresentTicks = 0;
			LONGLONG PresentMaxTicks = 0;
			DWORD PresentThreadId = 0;
			std::unordered_map<void*, TaskEntry> Tasks;
			std::unordered_map<DWORD, ThreadEntry> Threads;
			std::unordered_map<void*, TaskEntry> PresentThreadTasks;
			std::unordered_map<unsigned long long, WaitEntry> Waits;
			bool Installed = false;
			Report LastReport;
		} Profiler;

		thread_local int TaskDepth = 0;

		thread_local LONGLONG SectionStart[SectionCount] = {};

		int GetAffinityBit(int affinity)
		{
			if (affinity == 0)
			{
				return 1;
			}

			if (affinity == 1)
			{
				return 2;
			}

			return 4;
		}

		void BuildTaskReports(std::unordered_map<void*, TaskEntry>& entries, std::vector<TaskReport>& reports, float frames, double ticksPerMs)
		{
			reports.clear();

			for (auto& pair : entries)
			{
				TaskEntry& entry = pair.second;

				if (entry.Count == 0)
				{
					continue;
				}

				TaskReport task;
				task.Name = entry.Name;
				task.Affinity = entry.Affinity;
				task.MsPerFrame = (float)(entry.Ticks / ticksPerMs) / frames;
				task.MaxMs = (float)(entry.MaxTicks / ticksPerMs);
				task.CallsPerFrame = entry.Count / frames;
				reports.push_back(task);

				entry.Ticks = 0;
				entry.MaxTicks = 0;
				entry.Count = 0;
			}

			std::sort(reports.begin(), reports.end(), [](const TaskReport& a, const TaskReport& b)
			{
				return a.MsPerFrame > b.MsPerFrame;
			});
		}

		void BuildWaitReports(std::unordered_map<unsigned long long, WaitEntry>& entries, std::vector<TaskReport>& reports, float frames, double ticksPerMs)
		{
			reports.clear();

			for (auto& pair : entries)
			{
				WaitEntry& entry = pair.second;

				if (entry.Count == 0)
				{
					continue;
				}

				TaskReport wait;
				wait.Name = entry.Label;
				wait.Affinity = -3;
				wait.MsPerFrame = (float)(entry.Ticks / ticksPerMs) / frames;
				wait.MaxMs = (float)(entry.MaxTicks / ticksPerMs);
				wait.CallsPerFrame = entry.Count / frames;
				reports.push_back(wait);

				entry.Ticks = 0;
				entry.MaxTicks = 0;
				entry.Count = 0;
			}

			std::sort(reports.begin(), reports.end(), [](const TaskReport& a, const TaskReport& b)
			{
				return a.MsPerFrame > b.MsPerFrame;
			});
		}

		void WriteReportToLog(const Report& report)
		{
			cp::Log("Frame profile: %d frames, %.2f ms/frame, end frame wait %.2f ms (max %.2f), present %.2f ms (max %.2f)",
				report.Frames, report.FrameMs, report.EndFrameWaitMs, report.EndFrameWaitMaxMs, report.PresentMs, report.PresentMaxMs);

			for (const ThreadReport& thread : report.Threads)
			{
				cp::Log("  thread %5u affinities %d%s: %.1f%% busy, %.2f ms/frame",
					thread.ThreadId, thread.Affinities, thread.Presents ? " (present)" : "", thread.BusyPercent, thread.MsPerFrame);
			}

			size_t count = report.Tasks.size() < 20 ? report.Tasks.size() : 20;

			for (size_t i = 0; i < report.Tasks.size(); i++)
			{
				const TaskReport& task = report.Tasks[i];

				if (i >= count && task.Affinity >= 0)
				{
					continue;
				}

				cp::Log("  %-32s affinity %3d: %.3f ms/frame (max %.3f, %.1f calls/frame)",
					task.Name ? task.Name : "?", task.Affinity, task.MsPerFrame, task.MaxMs, task.CallsPerFrame);
			}

			count = report.Waits.size() < 25 ? report.Waits.size() : 25;

			for (size_t i = 0; i < count; i++)
			{
				const TaskReport& wait = report.Waits[i];
				cp::Log("  wait: %-64s %.3f ms/frame (max %.3f, %.1f calls/frame)",
					wait.Name, wait.MsPerFrame, wait.MaxMs, wait.CallsPerFrame);
			}

			count = report.PresentThreadTasks.size() < 15 ? report.PresentThreadTasks.size() : 15;

			for (size_t i = 0; i < count; i++)
			{
				const TaskReport& task = report.PresentThreadTasks[i];
				cp::Log("  render thread: %-32s affinity %3d: %.3f ms/frame (max %.3f, %.1f calls/frame)",
					task.Name ? task.Name : "?", task.Affinity, task.MsPerFrame, task.MaxMs, task.CallsPerFrame);
			}
		}

		bool UpdateWindow(LONGLONG now)
		{
			if (Profiler.WindowStart == 0)
			{
				Profiler.WindowStart = now;
				return false;
			}

			LONGLONG windowTicks = now - Profiler.WindowStart;

			if (windowTicks < (LONGLONG)(Profiler.TicksPerMs * 1000.0) || Profiler.Frames == 0)
			{
				return false;
			}

			float frames = (float)Profiler.Frames;
			double ticksPerMs = Profiler.TicksPerMs;
			Report& report = Profiler.LastReport;

			report.Frames = Profiler.Frames;
			report.FrameMs = (float)(windowTicks / ticksPerMs) / frames;
			report.EndFrameWaitMs = (float)(Profiler.EndFrameWaitTicks / ticksPerMs) / frames;
			report.EndFrameWaitMaxMs = (float)(Profiler.EndFrameWaitMaxTicks / ticksPerMs);
			report.PresentMs = (float)(Profiler.PresentTicks / ticksPerMs) / frames;
			report.PresentMaxMs = (float)(Profiler.PresentMaxTicks / ticksPerMs);

			BuildTaskReports(Profiler.Tasks, report.Tasks, frames, ticksPerMs);
			BuildTaskReports(Profiler.PresentThreadTasks, report.PresentThreadTasks, frames, ticksPerMs);
			BuildWaitReports(Profiler.Waits, report.Waits, frames, ticksPerMs);

			report.Threads.clear();

			for (auto& pair : Profiler.Threads)
			{
				ThreadEntry& entry = pair.second;

				ThreadReport thread;
				thread.ThreadId = pair.first;
				thread.Affinities = entry.Affinities;
				thread.BusyPercent = (float)(100.0 * entry.BusyTicks / windowTicks);
				thread.MsPerFrame = (float)(entry.BusyTicks / ticksPerMs) / frames;
				thread.Presents = pair.first == Profiler.PresentThreadId;
				report.Threads.push_back(thread);
			}

			std::sort(report.Threads.begin(), report.Threads.end(), [](const ThreadReport& a, const ThreadReport& b)
			{
				return a.BusyPercent > b.BusyPercent;
			});

			Profiler.Threads.clear();
			Profiler.WindowStart = now;
			Profiler.Frames = 0;
			Profiler.EndFrameWaitTicks = 0;
			Profiler.EndFrameWaitMaxTicks = 0;
			Profiler.PresentTicks = 0;
			Profiler.PresentMaxTicks = 0;

			return true;
		}

		void __stdcall ExecuteTask(uint8_t* task)
		{
			typedef void(__thiscall* ExecuteFunc)(uint8_t*);
			ExecuteFunc execute = (*reinterpret_cast<ExecuteFunc**>(task))[TaskExecuteVtableIndex];

			if (!Toggles.Enabled)
			{
				execute(task);
				return;
			}

			TaskDepth++;
			LONGLONG start = Now();

			execute(task);

			LONGLONG ticks = Now() - start;
			TaskDepth--;

			int affinity = *reinterpret_cast<int*>(task + TaskAffinityOffset);

			AcquireSRWLockExclusive(&Profiler.Lock);

			TaskEntry& entry = Profiler.Tasks[task];
			entry.Name = *reinterpret_cast<const char**>(task + TaskNameOffset);
			entry.Affinity = affinity;
			entry.Ticks += ticks;
			entry.Count++;

			if (ticks > entry.MaxTicks)
			{
				entry.MaxTicks = ticks;
			}

			DWORD threadId = GetCurrentThreadId();

			if (threadId == Profiler.PresentThreadId)
			{
				TaskEntry& renderThreadEntry = Profiler.PresentThreadTasks[task];
				renderThreadEntry.Name = entry.Name;
				renderThreadEntry.Affinity = affinity;
				renderThreadEntry.Ticks += ticks;
				renderThreadEntry.Count++;

				if (ticks > renderThreadEntry.MaxTicks)
				{
					renderThreadEntry.MaxTicks = ticks;
				}
			}

			ThreadEntry& thread = Profiler.Threads[threadId];
			thread.Affinities |= GetAffinityBit(affinity);

			if (TaskDepth == 0)
			{
				thread.BusyTicks += ticks;
			}

			ReleaseSRWLockExclusive(&Profiler.Lock);
		}

		void __stdcall BeginSection(int section)
		{
			SectionStart[section] = Now();
		}

		void __stdcall EndSection(int section)
		{
			if (!Toggles.Enabled || SectionStart[section] == 0)
			{
				return;
			}

			LONGLONG ticks = Now() - SectionStart[section];
			SectionStart[section] = 0;

			AcquireSRWLockExclusive(&Profiler.Lock);

			TaskEntry& entry = Profiler.Tasks[(void*)&SectionNames[section]];
			entry.Name = SectionNames[section];
			entry.Affinity = -1;
			entry.Ticks += ticks;
			entry.Count++;

			if (ticks > entry.MaxTicks)
			{
				entry.MaxTicks = ticks;
			}

			ReleaseSRWLockExclusive(&Profiler.Lock);
		}

		void __stdcall RunImmediatePass(uint8_t* passList, int index, int context)
		{
			typedef void(__thiscall* RenderFunc)(uint8_t*, int, int, int, int);
			typedef void(__thiscall* FinishFunc)(uint8_t*, int, int);

			uint8_t* pass = (*reinterpret_cast<uint8_t***>(passList + 0x8))[index];
			int renderer = *reinterpret_cast<int*>(passList + 0x4);
			void** vtable = *reinterpret_cast<void***>(pass);

			LONGLONG start = Toggles.Enabled ? Now() : 0;

			reinterpret_cast<RenderFunc>(vtable[3])(pass, renderer, context, 0, 1);
			reinterpret_cast<FinishFunc>(vtable[4])(pass, renderer, context);

			if (!Toggles.Enabled || start == 0)
			{
				return;
			}

			LONGLONG ticks = Now() - start;

			AcquireSRWLockExclusive(&Profiler.Lock);

			TaskEntry& entry = Profiler.Tasks[pass];

			if (entry.Name == nullptr)
			{
				sprintf_s(entry.Label, "> pass %08X", (unsigned int)(uintptr_t)pass);
				entry.Name = entry.Label;
				entry.Affinity = -2;
			}

			entry.Ticks += ticks;
			entry.Count++;

			if (ticks > entry.MaxTicks)
			{
				entry.MaxTicks = ticks;
			}

			ReleaseSRWLockExclusive(&Profiler.Lock);
		}

		uintptr_t ReadCallerReturnAddress(uintptr_t gameEbp)
		{
			__try
			{
				return *reinterpret_cast<uintptr_t*>(gameEbp + 4);
			}
			__except (EXCEPTION_EXECUTE_HANDLER)
			{
				return 0;
			}
		}

		void RecordWaitSites(int kind, uintptr_t site, uintptr_t callerSite, uintptr_t param, LONGLONG ticks)
		{
			bool renderThread = GetCurrentThreadId() == Profiler.PresentThreadId;
			unsigned long long key = ((unsigned long long)site << 32) ^ callerSite ^ ((unsigned long long)kind << 56) ^ (renderThread ? (1ull << 63) : 0);

			AcquireSRWLockExclusive(&Profiler.Lock);

			WaitEntry& entry = Profiler.Waits[key];

			if (entry.Label[0] == 0)
			{
				if (kind == WaitKind_EnterCriticalSection)
				{
					sprintf_s(entry.Label, "%s(%08X) %08X < %08X%s", WaitKindNames[kind], param, site, callerSite, renderThread ? " [render]" : "");
				}
				else if (kind == WaitKind_SwitchToThread)
				{
					sprintf_s(entry.Label, "%s %08X < %08X%s", WaitKindNames[kind], site, callerSite, renderThread ? " [render]" : "");
				}
				else
				{
					sprintf_s(entry.Label, "%s(%d) %08X < %08X%s", WaitKindNames[kind], (int)param, site, callerSite, renderThread ? " [render]" : "");
				}
			}

			entry.Ticks += ticks;
			entry.Count++;

			if (ticks > entry.MaxTicks)
			{
				entry.MaxTicks = ticks;
			}

			ReleaseSRWLockExclusive(&Profiler.Lock);
		}

		void RecordWait(int kind, uintptr_t site, uintptr_t gameEbp, uintptr_t param, LONGLONG ticks)
		{
			RecordWaitSites(kind, site, ReadCallerReturnAddress(gameEbp), param, ticks);
		}

		uintptr_t ReadStackValue(uintptr_t address)
		{
			__try
			{
				return *reinterpret_cast<uintptr_t*>(address);
			}
			__except (EXCEPTION_EXECUTE_HANDLER)
			{
				return 0;
			}
		}

		VOID WINAPI EnterCriticalSectionHook(LPCRITICAL_SECTION criticalSection)
		{
			uintptr_t frameEbp;
			__asm
			{
				mov frameEbp, ebp
			}

			if (!Toggles.Enabled)
			{
				RealEnterCriticalSection(criticalSection);
				return;
			}

			if (TryEnterCriticalSection(criticalSection))
			{
				return;
			}

			uintptr_t site = reinterpret_cast<uintptr_t>(_ReturnAddress());
			uintptr_t gameEbp = ReadStackValue(frameEbp);

			if (site >= AdaptiveLockFuncAddr && site < AdaptiveLockFuncAddr + AdaptiveLockFuncSize)
			{
				site = ReadStackValue(frameEbp + 12);
			}

			uintptr_t callerSite = ReadCallerReturnAddress(gameEbp);

			LONGLONG start = Now();
			RealEnterCriticalSection(criticalSection);
			RecordWaitSites(WaitKind_EnterCriticalSection, site, callerSite, reinterpret_cast<uintptr_t>(criticalSection), Now() - start);
		}

		VOID WINAPI SleepHook(DWORD milliseconds)
		{
			uintptr_t gameEbp;
			__asm
			{
				mov eax, [ebp]
				mov gameEbp, eax
			}

			if (!Toggles.Enabled)
			{
				RealSleep(milliseconds);
				return;
			}

			uintptr_t site = reinterpret_cast<uintptr_t>(_ReturnAddress());
			LONGLONG start = Now();
			RealSleep(milliseconds);
			RecordWait(WaitKind_Sleep, site, gameEbp, milliseconds, Now() - start);
		}

		DWORD WINAPI SleepExHook(DWORD milliseconds, BOOL alertable)
		{
			uintptr_t gameEbp;
			__asm
			{
				mov eax, [ebp]
				mov gameEbp, eax
			}

			if (!Toggles.Enabled)
			{
				return RealSleepEx(milliseconds, alertable);
			}

			uintptr_t site = reinterpret_cast<uintptr_t>(_ReturnAddress());
			LONGLONG start = Now();
			DWORD result = RealSleepEx(milliseconds, alertable);
			RecordWait(WaitKind_SleepEx, site, gameEbp, milliseconds, Now() - start);

			return result;
		}

		BOOL WINAPI SwitchToThreadHook()
		{
			uintptr_t gameEbp;
			__asm
			{
				mov eax, [ebp]
				mov gameEbp, eax
			}

			if (!Toggles.Enabled)
			{
				return RealSwitchToThread();
			}

			uintptr_t site = reinterpret_cast<uintptr_t>(_ReturnAddress());
			LONGLONG start = Now();
			BOOL result = RealSwitchToThread();
			RecordWait(WaitKind_SwitchToThread, site, gameEbp, 0, Now() - start);

			return result;
		}

		DWORD WINAPI WaitForSingleObjectHook(HANDLE handle, DWORD milliseconds)
		{
			uintptr_t gameEbp;
			__asm
			{
				mov eax, [ebp]
				mov gameEbp, eax
			}

			if (!Toggles.Enabled)
			{
				return RealWaitForSingleObject(handle, milliseconds);
			}

			uintptr_t site = reinterpret_cast<uintptr_t>(_ReturnAddress());
			LONGLONG start = Now();
			DWORD result = RealWaitForSingleObject(handle, milliseconds);
			RecordWait(WaitKind_WaitForSingleObject, site, gameEbp, milliseconds, Now() - start);

			return result;
		}

		DWORD WINAPI WaitForMultipleObjectsHook(DWORD count, const HANDLE* handles, BOOL waitAll, DWORD milliseconds)
		{
			uintptr_t gameEbp;
			__asm
			{
				mov eax, [ebp]
				mov gameEbp, eax
			}

			if (!Toggles.Enabled)
			{
				return RealWaitForMultipleObjects(count, handles, waitAll, milliseconds);
			}

			uintptr_t site = reinterpret_cast<uintptr_t>(_ReturnAddress());
			LONGLONG start = Now();
			DWORD result = RealWaitForMultipleObjects(count, handles, waitAll, milliseconds);
			RecordWait(WaitKind_WaitForMultipleObjects, site, gameEbp, milliseconds, Now() - start);

			return result;
		}

		DWORD WINAPI WaitForMultipleObjectsExHook(DWORD count, const HANDLE* handles, BOOL waitAll, DWORD milliseconds, BOOL alertable)
		{
			uintptr_t gameEbp;
			__asm
			{
				mov eax, [ebp]
				mov gameEbp, eax
			}

			if (!Toggles.Enabled)
			{
				return RealWaitForMultipleObjectsEx(count, handles, waitAll, milliseconds, alertable);
			}

			uintptr_t site = reinterpret_cast<uintptr_t>(_ReturnAddress());
			LONGLONG start = Now();
			DWORD result = RealWaitForMultipleObjectsEx(count, handles, waitAll, milliseconds, alertable);
			RecordWait(WaitKind_WaitForMultipleObjectsEx, site, gameEbp, milliseconds, Now() - start);

			return result;
		}

		template <typename T>
		bool PatchImport(uintptr_t importAddr, T hook, T& original)
		{
			T current = *reinterpret_cast<T*>(importAddr);

			if (!cp::Api->PatchBytes(cp::Self, importAddr, &current, &hook, sizeof(T)))
			{
				return false;
			}

			original = current;

			return true;
		}

		void __stdcall WaitForEndFrame(uint8_t* engineLoop)
		{
			volatile LONG* pending = reinterpret_cast<volatile LONG*>(engineLoop + EndFrameTaskPendingOffset);
			LONGLONG start = Now();

			while (*pending != 0)
			{
				Sleep(1);
			}

			if (!Toggles.Enabled)
			{
				return;
			}

			LONGLONG now = Now();
			LONGLONG ticks = now - start;
			bool logReport = false;
			Report report;

			AcquireSRWLockExclusive(&Profiler.Lock);

			Profiler.Frames++;
			Profiler.EndFrameWaitTicks += ticks;

			if (ticks > Profiler.EndFrameWaitMaxTicks)
			{
				Profiler.EndFrameWaitMaxTicks = ticks;
			}

			if (UpdateWindow(now) && Toggles.LogToFile)
			{
				logReport = true;
				report = Profiler.LastReport;
			}

			ReleaseSRWLockExclusive(&Profiler.Lock);

			if (logReport)
			{
				WriteReportToLog(report);
			}
		}

		void __declspec(naked) TaskExecuteStub()
		{
			__asm
			{
				pushad
				push esi
				call ExecuteTask
				popad
				jmp TaskExecuteJumpBack
			}
		}

		void __declspec(naked) CommandBufferWaitStub()
		{
			__asm
			{
				pushad
				push 0
				call BeginSection
				popad
				call ScimitarWaitForSingleObject
				pushad
				push 0
				call EndSection
				popad
				jmp CommandBufferWaitJumpBack
			}
		}

		void __declspec(naked) ExecuteCommandListStub()
		{
			__asm
			{
				pushad
				push 1
				call BeginSection
				popad
				call ExecuteCommandListFunc
				pushad
				push 1
				call EndSection
				popad
				jmp ExecuteCommandListJumpBack
			}
		}

		void __declspec(naked) RecordCommandBufferStub()
		{
			__asm
			{
				pushad
				push 2
				call BeginSection
				popad
				call RecordCommandBufferFunc
				pushad
				push 2
				call EndSection
				popad
				jmp RecordCommandBufferJumpBack
			}
		}

		void __declspec(naked) FinishCommandListStub()
		{
			__asm
			{
				pushad
				push 3
				call BeginSection
				popad
				call FinishCommandListFunc
				pushad
				push 3
				call EndSection
				popad
				jmp FinishCommandListJumpBack
			}
		}

		void __declspec(naked) ResetContextStateStub()
		{
			__asm
			{
				pushad
				push 4
				call BeginSection
				popad
				call ResetContextStateFunc
				pushad
				push 4
				call EndSection
				popad
				jmp ResetContextStateJumpBack
			}
		}

		void __declspec(naked) AfterCommandListStub()
		{
			__asm
			{
				push eax
				mov eax, [esi + 0xC]
				push eax
				pushad
				push 5
				call BeginSection
				popad
				call edx
				pushad
				push 5
				call EndSection
				popad
				jmp AfterCommandListJumpBack
			}
		}

		void __declspec(naked) ImmediatePassStub()
		{
			__asm
			{
				pushad
				push dword ptr [ebp - 4]
				push ebx
				push edi
				call RunImmediatePass
				popad
				jmp ImmediatePassJumpBack
			}
		}

		void __declspec(naked) EndFrameWaitStub()
		{
			__asm
			{
				pushad
				push esi
				call WaitForEndFrame
				popad
				jmp EndFrameWaitJumpBack
			}
		}
	}

	void InstallHooks()
	{
		LARGE_INTEGER frequency;
		QueryPerformanceFrequency(&frequency);
		Profiler.TicksPerMs = frequency.QuadPart / 1000.0;

		bool installed = cp::Patch::Jump(TaskExecuteAddr, TaskExecuteSize, &TaskExecuteStub, {
			0x8B, 0x16, 0x8B, 0x42, 0x1C, 0x8B, 0xCE, 0xFF, 0xD0 });
		installed = cp::Patch::Jump(EndFrameWaitAddr, EndFrameWaitSize, &EndFrameWaitStub, {
			0x8B, 0x86, 0x50, 0x1A, 0x00, 0x00 }) && installed;

		if (!installed)
		{
			cp::LogError("Frame profiler: task or end of frame hook refused, the profiler is unavailable");
		}

		bool sections = cp::Patch::Jump(CommandBufferWaitAddr, CommandBufferWaitSize, &CommandBufferWaitStub, { 0xE8, 0x60, 0x72, 0xF8, 0xFF });
		sections = cp::Patch::Jump(ExecuteCommandListAddr, ExecuteCommandListSize, &ExecuteCommandListStub, { 0xE8, 0xD8, 0x65, 0x03, 0x00 }) && sections;
		sections = cp::Patch::Jump(ImmediatePassAddr, ImmediatePassSize, &ImmediatePassStub, { 0x8B, 0x57, 0x08, 0x8B, 0x0C, 0x9A }) && sections;
		sections = cp::Patch::Jump(ResetContextStateAddr, ResetContextStateSize, &ResetContextStateStub, { 0xE8, 0xB8, 0x45, 0xFF, 0xFF }) && sections;
		sections = cp::Patch::Jump(AfterCommandListAddr, AfterCommandListSize, &AfterCommandListStub, { 0x50, 0x8B, 0x46, 0x0C, 0x50, 0xFF, 0xD2 }) && sections;
		sections = cp::Patch::Jump(RecordCommandBufferAddr, RecordCommandBufferSize, &RecordCommandBufferStub, { 0xE8, 0x42, 0xD2, 0xFE, 0xFF }) && sections;
		sections = cp::Patch::Jump(FinishCommandListAddr, FinishCommandListSize, &FinishCommandListStub, { 0xE8, 0xFA, 0xA9, 0x02, 0x00 }) && sections;

		if (!sections)
		{
			cp::LogWarning("Frame profiler: some render pass or command list hooks were refused, those sections are not timed");
		}

		bool waits = PatchImport<SleepFunc>(SleepImportAddr, SleepHook, RealSleep);
		waits = PatchImport<SleepExFunc>(SleepExImportAddr, SleepExHook, RealSleepEx) && waits;
		waits = PatchImport<SwitchToThreadFunc>(SwitchToThreadImportAddr, SwitchToThreadHook, RealSwitchToThread) && waits;
		waits = PatchImport<WaitForSingleObjectFunc>(WaitForSingleObjectImportAddr, WaitForSingleObjectHook, RealWaitForSingleObject) && waits;
		waits = PatchImport<WaitForMultipleObjectsFunc>(WaitForMultipleObjectsImportAddr, WaitForMultipleObjectsHook, RealWaitForMultipleObjects) && waits;
		waits = PatchImport<WaitForMultipleObjectsExFunc>(WaitForMultipleObjectsExImportAddr, WaitForMultipleObjectsExHook, RealWaitForMultipleObjectsEx) && waits;
		waits = PatchImport<EnterCriticalSectionFunc>(EnterCriticalSectionImportAddr, EnterCriticalSectionHook, RealEnterCriticalSection) && waits;

		if (!waits)
		{
			cp::LogWarning("Frame profiler: some wait function imports were refused, those waits are not timed");
		}

		Profiler.Installed = installed;

		if (installed)
		{
			cp::Log("Frame profiler installed");
		}
	}

	bool IsInstalled()
	{
		return Profiler.Installed;
	}

	LONGLONG __stdcall Now()
	{
		LARGE_INTEGER ticks;
		QueryPerformanceCounter(&ticks);

		return ticks.QuadPart;
	}

	void RecordPresent(LONGLONG ticks)
	{
		if (!Toggles.Enabled)
		{
			return;
		}

		AcquireSRWLockExclusive(&Profiler.Lock);

		Profiler.PresentTicks += ticks;
		Profiler.PresentThreadId = GetCurrentThreadId();

		if (ticks > Profiler.PresentMaxTicks)
		{
			Profiler.PresentMaxTicks = ticks;
		}

		ReleaseSRWLockExclusive(&Profiler.Lock);
	}

	void GetReport(Report& report)
	{
		AcquireSRWLockShared(&Profiler.Lock);
		report = Profiler.LastReport;
		ReleaseSRWLockShared(&Profiler.Lock);
	}
}
