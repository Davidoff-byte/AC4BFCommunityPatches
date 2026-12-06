#pragma once

#include "Capture.h"
#include "Shared/Protocol.h"

#include <cstdint>
#include <filesystem>
#include <vector>

// The module's side of the shared memory channels and the worker process
namespace Bridge
{
	struct Options
	{
		std::filesystem::path WorkerPath;
		std::filesystem::path LogPath;
		std::filesystem::path DumpPath;
		bool DebugLayer;
		bool GpuValidation;
	};

	struct StreamStats
	{
		uint32_t Buffers;
		uint64_t Bytes;
		// Buffers not streamed because the backlog was full
		uint32_t Refused;
		uint64_t QueuedBytes;
	};

	// Creates the channels and the staging thread, then starts the worker
	bool Start(const Options& options);
	bool IsActive();
	bool IsWorkerRunning();

	// Copies the buffer contents and queues them for the worker. Returns the geometry id, 0 if not streamed.
	uint32_t AddGeometry(uint16_t type, const void* data, uint32_t size);
	void ReleaseGeometry(uint32_t id);
	// An id for a texture whose data comes later
	uint32_t ReserveId();
	// data = rt::TextureHeader and the mips. False if the backlog is full, try again later.
	bool AddTexture(uint32_t id, const void* data, uint32_t size);
	void ReleaseTexture(uint32_t id);

	// Set whenever a shadow slot is published, wakes the worker's trace thread
	HANDLE GetShadowEvent();

	// False if the worker hasn't consumed the previous frame yet, the frame is dropped then
	// shadowFrame: the shadow frame the draws belong to (same frame mode), 0 if none
	bool PushFrame(const std::vector<rt::DrawItem>& items, const std::vector<rt::SkinnedItem>& skinned, const std::vector<rt::DynamicItem>& dynamicItems,
		const std::vector<float>& dynamicPositions, const Capture::Camera* camera, const rt::WorkerSettings& settings, uint64_t shadowFrame);
	void RequestDump();

	// Worker status and stats, nullptr before Start
	const rt::FrameHeader* GetHeader();
	// The same, for the shadow state the module writes (Shadows.cpp)
	rt::FrameHeader* GetMutableHeader();
	StreamStats GetStreamStats();
}
