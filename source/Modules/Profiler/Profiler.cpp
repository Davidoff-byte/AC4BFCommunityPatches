// Debug tools: a frame profiler for the engine's tasks, render passes and waits, and the D3D11 debug layer.
// Ported from AC4Tweaker's FrameProfiler.cpp and D3DDebug.cpp. Improved by Claude.

#include "Profiler.h"

#include <d3d11.h>

CP_MODULE("Profiler", "1.0.0", CP_CATEGORY_DEVELOPER, "Debug tools: frame profiler for engine tasks, render passes and waits, and the D3D11 debug layer")

namespace
{
	LONGLONG PresentStart = 0;

	void __cdecl OnPresent(void*, void*, CP_PresentPhase phase, int32_t result)
	{
		if (phase == CP_PRESENT_BEFORE)
		{
			PresentStart = FrameProfiler::Now();
			return;
		}

		FrameProfiler::RecordPresent(FrameProfiler::Now() - PresentStart);

		D3DDebug::CheckPresentResult(result, static_cast<ID3D11Device*>(cp::GetD3D11Device()));
		D3DDebug::FlushMessages();
	}

	void RenderReport()
	{
		static FrameProfiler::Report report;
		FrameProfiler::GetReport(report);

		ImGui::Text("%d frames, %.2f ms per frame", report.Frames, report.FrameMs);
		ImGui::Text("End of frame wait for graphics: %.2f ms per frame (max %.2f)", report.EndFrameWaitMs, report.EndFrameWaitMaxMs);
		ImGui::Text("Present: %.2f ms per frame (max %.2f)", report.PresentMs, report.PresentMaxMs);

		for (const FrameProfiler::ThreadReport& thread : report.Threads)
		{
			ImGui::Text("Thread %5u%s%s%s%s: %5.1f%% busy, %.2f ms per frame", thread.ThreadId,
				(thread.Affinities & 1) ? " engine" : "", (thread.Affinities & 2) ? " graphic" : "", (thread.Affinities & 4) ? " any" : "",
				thread.Presents ? " (present)" : "", thread.BusyPercent, thread.MsPerFrame);
		}

		if (ImGui::BeginTable("##FrameProfilerTasks", 5, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY, ImVec2(0.0f, 400.0f)))
		{
			ImGui::TableSetupScrollFreeze(0, 1);
			ImGui::TableSetupColumn("Task");
			ImGui::TableSetupColumn("Affinity");
			ImGui::TableSetupColumn("ms/frame");
			ImGui::TableSetupColumn("Max ms");
			ImGui::TableSetupColumn("Calls/frame");
			ImGui::TableHeadersRow();

			for (const FrameProfiler::TaskReport& task : report.Tasks)
			{
				ImGui::TableNextRow();
				ImGui::TableNextColumn();
				ImGui::TextUnformatted(task.Name ? task.Name : "?");
				ImGui::TableNextColumn();
				ImGui::Text("%d", task.Affinity);
				ImGui::TableNextColumn();
				ImGui::Text("%.3f", task.MsPerFrame);
				ImGui::TableNextColumn();
				ImGui::Text("%.3f", task.MaxMs);
				ImGui::TableNextColumn();
				ImGui::Text("%.1f", task.CallsPerFrame);
			}

			ImGui::EndTable();
		}

		if (ImGui::TreeNode("Waits by call site"))
		{
			for (const FrameProfiler::TaskReport& wait : report.Waits)
			{
				ImGui::Text("%-64s %.3f ms per frame (max %.3f, %.1f calls)", wait.Name, wait.MsPerFrame, wait.MaxMs, wait.CallsPerFrame);
			}

			ImGui::TreePop();
		}

		if (ImGui::TreeNode("Render thread tasks"))
		{
			for (const FrameProfiler::TaskReport& task : report.PresentThreadTasks)
			{
				ImGui::Text("%-32s %.3f ms per frame (max %.3f, %.1f calls)", task.Name ? task.Name : "?", task.MsPerFrame, task.MaxMs, task.CallsPerFrame);
			}

			ImGui::TreePop();
		}
	}

	void __cdecl RenderPanel(void*)
	{
		ImGui::SeparatorText("Frame profiler");

		if (ImGui::Checkbox("Install frame profiler", &FrameProfiler::Toggles.Install))
		{
			cp::Config::SetBool("FrameProfiler", "Install", FrameProfiler::Toggles.Install);
		}

		cp::Gui::HelpMarker("Needs a restart. The hooks cost a little even while profiling is off.");

		if (!FrameProfiler::IsInstalled())
		{
			ImGui::TextWrapped("Enable the frame profiler above and restart the game to use it.");
		}
		else
		{
			ImGui::Checkbox("Profile frame", &FrameProfiler::Toggles.Enabled);

			cp::Gui::Tooltip("Times every engine task, render pass, wait and contended lock, updated once per second.");

			if (ImGui::Checkbox("Log frame profile", &FrameProfiler::Toggles.LogToFile))
			{
				cp::Config::SetBool("FrameProfiler", "LogToFile", FrameProfiler::Toggles.LogToFile);
			}

			cp::Gui::Tooltip("Also writes the profile to CommunityPatches.log once per second.");

			RenderReport();
		}

		ImGui::SeparatorText("D3D11 debug layer");

		if (ImGui::Checkbox("Debug layer", &D3DDebug::Toggles.DebugLayer))
		{
			cp::Config::SetBool("D3DDebug", "DebugLayer", D3DDebug::Toggles.DebugLayer);
		}

		cp::Gui::HelpMarker("Needs a restart. Creates the D3D11 device with the debug layer and writes its warnings and errors to CommunityPatches.log.\nNeeds the Windows optional feature \"Graphics Tools\", the game runs a lot slower with it.");
	}
}

bool ModuleLoad()
{
	FrameProfiler::Toggles.Install = cp::Config::GetBool("FrameProfiler", "Install", false);
	FrameProfiler::Toggles.LogToFile = cp::Config::GetBool("FrameProfiler", "LogToFile", false);
	D3DDebug::Toggles.DebugLayer = cp::Config::GetBool("D3DDebug", "DebugLayer", false);

	if (D3DDebug::Toggles.DebugLayer)
	{
		D3DDebug::InstallHooks();
	}

	if (FrameProfiler::Toggles.Install)
	{
		FrameProfiler::InstallHooks();
	}

	cp::Gui::AddPresentCallback(OnPresent);
	cp::Gui::AddPanel("Profiler", RenderPanel);

	return true;
}
