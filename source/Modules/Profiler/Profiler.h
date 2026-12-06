#pragma once

#include <CommunityPatches/Module.h>
#include <Windows.h>
#include <vector>

struct ID3D11Device;

namespace FrameProfiler
{
	struct TaskReport
	{
		const char* Name = nullptr;
		int Affinity = 0;
		float MsPerFrame = 0.0f;
		float MaxMs = 0.0f;
		float CallsPerFrame = 0.0f;
	};

	struct ThreadReport
	{
		DWORD ThreadId = 0;
		int Affinities = 0;
		float BusyPercent = 0.0f;
		float MsPerFrame = 0.0f;
		bool Presents = false;
	};

	struct Report
	{
		int Frames = 0;
		float FrameMs = 0.0f;
		float EndFrameWaitMs = 0.0f;
		float EndFrameWaitMaxMs = 0.0f;
		float PresentMs = 0.0f;
		float PresentMaxMs = 0.0f;
		std::vector<TaskReport> Tasks;
		std::vector<TaskReport> PresentThreadTasks;
		std::vector<TaskReport> Waits;
		std::vector<ThreadReport> Threads;
	};

	struct Settings
	{
		bool Install = false;
		bool LogToFile = false;
		bool Enabled = false;
	};

	inline Settings Toggles;

	void InstallHooks();
	bool IsInstalled();
	LONGLONG __stdcall Now();
	void RecordPresent(LONGLONG ticks);
	void GetReport(Report& report);
}

namespace D3DDebug
{
	struct Settings
	{
		bool DebugLayer = false;
	};

	inline Settings Toggles;

	void InstallHooks();
	void FlushMessages();
	void CheckPresentResult(HRESULT result, ID3D11Device* device);
}
