// Shared memory channels to RayTracingWorker.exe, see Shared/Protocol.h.
//
// Buffer contents are copied on the game thread that creates the buffer (the initial data is only valid during the
// call) and written into the geometry ring by a staging thread, so a slow worker never stalls the game. The backlog in
// this 32-bit heap is capped: once it's full new buffers are refused instead of queued, their draws are then simply not
// ray traced. Release records are always queued, after the data they release.
//
// The worker is put in a job object that kills it when the game exits, it also exits on its own when the game process
// goes away.

#include "Bridge.h"

#include <CommunityPatches/Module.h>
#include <Windows.h>

#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <string>
#include <thread>

namespace
{
	constexpr uint64_t MaxQueuedBytes = 64ull << 20;

	struct Staged
	{
		uint16_t Op;
		uint16_t Type;
		uint32_t Id;
		uint32_t Size;
		uint8_t* Data;
	};

	struct
	{
		bool Active = false;

		HANDLE GeoMapping = nullptr;
		HANDLE FrameMapping = nullptr;
		HANDLE FrameEvent = nullptr;
		HANDLE ShadowEvent = nullptr;
		HANDLE Job = nullptr;
		HANDLE Process = nullptr;

		rt::GeoRing Ring;
		rt::FrameHeader* Header = nullptr;

		std::deque<Staged> Queue;
		std::mutex QueueMutex;
		std::condition_variable QueueSignal;
		uint64_t QueuedBytes = 0;

		std::atomic<uint32_t> NextId = 1;
		std::atomic<uint32_t> Buffers = 0;
		std::atomic<uint64_t> Bytes = 0;
		std::atomic<uint32_t> Refused = 0;

		uint64_t Frame = 0;
	} State;

	void StagingThread()
	{
		for (;;)
		{
			Staged staged;

			{
				std::unique_lock lock(State.QueueMutex);
				State.QueueSignal.wait(lock, [] { return !State.Queue.empty(); });
				staged = State.Queue.front();
				State.Queue.pop_front();
				State.QueuedBytes -= staged.Size;
			}

			// The ring only fills up while the worker is behind, wait for it unless it's gone
			while (!State.Ring.TryWrite(staged.Op, staged.Type, staged.Id, staged.Data, staged.Size))
			{
				if (!Bridge::IsWorkerRunning())
				{
					break;
				}

				Sleep(1);
			}

			free(staged.Data);
		}
	}

	bool StartWorker(const Bridge::Options& options)
	{
		if (!std::filesystem::exists(options.WorkerPath))
		{
			cp::LogError("Ray tracing: %s is missing", options.WorkerPath.string().c_str());

			return false;
		}

		// <game pid> <flags> "<log>" "<dump>"
		uint32_t flags = (options.DebugLayer ? 1u : 0u) | (options.GpuValidation ? 2u : 0u);
		std::wstring commandLine = L"\"" + options.WorkerPath.wstring() + L"\" " + std::to_wstring(GetCurrentProcessId()) + L" " +
			std::to_wstring(flags) + L" \"" + options.LogPath.wstring() + L"\" \"" + options.DumpPath.wstring() + L"\"";

		State.Job = CreateJobObjectW(nullptr, nullptr);

		if (State.Job)
		{
			JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits = {};
			limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
			SetInformationJobObject(State.Job, JobObjectExtendedLimitInformation, &limits, sizeof(limits));
		}

		STARTUPINFOW startup = { sizeof(startup) };
		PROCESS_INFORMATION process = {};
		std::wstring directory = options.WorkerPath.parent_path().wstring();

		if (!CreateProcessW(options.WorkerPath.c_str(), commandLine.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW | CREATE_SUSPENDED,
			nullptr, directory.c_str(), &startup, &process))
		{
			cp::LogError("Ray tracing: starting the worker failed (%u)", (unsigned)GetLastError());

			return false;
		}

		if (State.Job)
		{
			AssignProcessToJobObject(State.Job, process.hProcess);
		}

		ResumeThread(process.hThread);
		CloseHandle(process.hThread);
		State.Process = process.hProcess;
		cp::Log("Ray tracing: worker started (pid %u)", (unsigned)process.dwProcessId);

		return true;
	}
}

namespace Bridge
{
	bool Start(const Options& options)
	{
		uint32_t pid = GetCurrentProcessId();
		wchar_t name[128];

		rt::MakeName(name, std::size(name), rt::GeoMappingName, pid);
		State.GeoMapping = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, rt::GeoMappingSize, name);
		void* geo = State.GeoMapping ? MapViewOfFile(State.GeoMapping, FILE_MAP_ALL_ACCESS, 0, 0, rt::GeoMappingSize) : nullptr;

		rt::MakeName(name, std::size(name), rt::FrameMappingName, pid);
		State.FrameMapping = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, rt::FrameMappingSize, name);
		void* frame = State.FrameMapping ? MapViewOfFile(State.FrameMapping, FILE_MAP_ALL_ACCESS, 0, 0, rt::FrameMappingSize) : nullptr;

		rt::MakeName(name, std::size(name), rt::FrameEventName, pid);
		State.FrameEvent = CreateEventW(nullptr, FALSE, FALSE, name);
		// Before the worker starts, it opens it once at startup
		rt::MakeName(name, std::size(name), rt::ShadowEventName, pid);
		State.ShadowEvent = CreateEventW(nullptr, FALSE, FALSE, name);

		if (!geo || !frame || !State.FrameEvent)
		{
			cp::LogError("Ray tracing: creating the shared memory failed (%u)", (unsigned)GetLastError());

			return false;
		}

		State.Ring.Attach(geo);
		State.Ring.Header->Capacity = rt::GeoCapacity;

		State.Header = static_cast<rt::FrameHeader*>(frame);
		State.Header->Magic = rt::FrameMagic;
		State.Header->Version = rt::ProtocolVersion;

		if (!StartWorker(options))
		{
			return false;
		}

		std::thread(StagingThread).detach();
		State.Active = true;

		return true;
	}

	bool IsActive()
	{
		return State.Active;
	}

	bool IsWorkerRunning()
	{
		return State.Process && WaitForSingleObject(State.Process, 0) == WAIT_TIMEOUT;
	}

	uint32_t AddGeometry(uint16_t type, const void* data, uint32_t size)
	{
		if (!State.Active || !data || !size || size > rt::GeoCapacity / 2)
		{
			return 0;
		}

		{
			std::lock_guard lock(State.QueueMutex);

			if (State.QueuedBytes + size > MaxQueuedBytes)
			{
				State.Refused++;

				return 0;
			}

			State.QueuedBytes += size;
		}

		uint8_t* copy = static_cast<uint8_t*>(malloc(size));

		if (!copy)
		{
			std::lock_guard lock(State.QueueMutex);
			State.QueuedBytes -= size;
			State.Refused++;

			return 0;
		}

		memcpy(copy, data, size);
		uint32_t id = State.NextId++;

		{
			std::lock_guard lock(State.QueueMutex);
			State.Queue.push_back({ rt::GeoData, type, id, size, copy });
		}

		State.QueueSignal.notify_one();
		State.Buffers++;
		State.Bytes += size;

		return id;
	}

	void ReleaseGeometry(uint32_t id)
	{
		if (!State.Active || !id)
		{
			return;
		}

		{
			std::lock_guard lock(State.QueueMutex);
			State.Queue.push_back({ rt::GeoRelease, 0, id, 0, nullptr });
		}

		State.QueueSignal.notify_one();
		State.Buffers--;
	}

	uint32_t ReserveId()
	{
		return State.Active ? State.NextId++ : 0;
	}

	bool AddTexture(uint32_t id, const void* data, uint32_t size)
	{
		if (!State.Active)
		{
			return true;
		}

		{
			std::lock_guard lock(State.QueueMutex);

			if (State.QueuedBytes + size > MaxQueuedBytes)
			{
				return false;
			}

			State.QueuedBytes += size;
		}

		uint8_t* copy = static_cast<uint8_t*>(malloc(size));

		if (!copy)
		{
			std::lock_guard lock(State.QueueMutex);
			State.QueuedBytes -= size;

			return false;
		}

		memcpy(copy, data, size);

		{
			std::lock_guard lock(State.QueueMutex);
			State.Queue.push_back({ rt::GeoData, rt::GeoTexture, id, size, copy });
		}

		State.QueueSignal.notify_one();

		return true;
	}

	void ReleaseTexture(uint32_t id)
	{
		if (!State.Active || !id)
		{
			return;
		}

		{
			std::lock_guard lock(State.QueueMutex);
			State.Queue.push_back({ rt::GeoRelease, 0, id, 0, nullptr });
		}

		State.QueueSignal.notify_one();
	}

	HANDLE GetShadowEvent()
	{
		return State.ShadowEvent;
	}

	bool PushFrame(const std::vector<rt::DrawItem>& items, const std::vector<rt::SkinnedItem>& skinned, const std::vector<rt::DynamicItem>& dynamicItems,
		const std::vector<float>& dynamicPositions, const Capture::Camera* camera, const rt::WorkerSettings& settings, uint64_t shadowFrame)
	{
		rt::FrameHeader* header = State.Header;

		if (!State.Active || header->Consumed != header->Frame)
		{
			return false;
		}

		uint32_t count = (uint32_t)(items.size() < rt::MaxDrawItems ? items.size() : rt::MaxDrawItems);

		if (count)
		{
			memcpy(reinterpret_cast<uint8_t*>(header) + rt::DrawListOffset, items.data(), count * sizeof(rt::DrawItem));
		}

		header->ItemCount = count;
		uint32_t skinnedCount = (uint32_t)(skinned.size() < rt::MaxSkinnedItems ? skinned.size() : rt::MaxSkinnedItems);

		if (skinnedCount)
		{
			memcpy(reinterpret_cast<uint8_t*>(header) + rt::SkinnedListOffset, skinned.data(), skinnedCount * sizeof(rt::SkinnedItem));
		}

		header->SkinnedCount = skinnedCount;

		// TakeFrame keeps them within the limits
		uint8_t* mapped = reinterpret_cast<uint8_t*>(header);
		uint32_t dynamicCount = (uint32_t)dynamicItems.size();
		uint32_t dynamicBytes = (uint32_t)(dynamicPositions.size() * sizeof(float));

		if (dynamicCount)
		{
			memcpy(mapped + rt::DynamicListOffset, dynamicItems.data(), dynamicCount * sizeof(rt::DynamicItem));
			memcpy(mapped + rt::DynamicDataOffset, dynamicPositions.data(), dynamicBytes);
		}

		header->DynamicCount = dynamicCount;
		header->DynamicBytes = dynamicBytes;
		header->ShadowFrame = shadowFrame;
		header->CameraValid = camera != nullptr;

		if (camera)
		{
			memcpy(header->CameraRight, camera->Right, sizeof(header->CameraRight));
			memcpy(header->CameraUp, camera->Up, sizeof(header->CameraUp));
			memcpy(header->CameraForward, camera->Forward, sizeof(header->CameraForward));
			memcpy(header->Eye, camera->Eye, sizeof(header->Eye));
		}

		header->Settings = settings;
		float wind[2];
		Capture::GetWind(wind);
		header->WindTime = wind[0];
		header->WindWeather = wind[1];
		MemoryBarrier();
		header->Frame = ++State.Frame;
		SetEvent(State.FrameEvent);

		return true;
	}

	void RequestDump()
	{
		if (State.Header)
		{
			State.Header->DumpRequest++;
		}
	}

	const rt::FrameHeader* GetHeader()
	{
		return State.Header;
	}

	rt::FrameHeader* GetMutableHeader()
	{
		return State.Active ? State.Header : nullptr;
	}

	StreamStats GetStreamStats()
	{
		StreamStats stats = { State.Buffers, State.Bytes, State.Refused, 0 };
		std::lock_guard lock(State.QueueMutex);
		stats.QueuedBytes = State.QueuedBytes;

		return stats;
	}
}
