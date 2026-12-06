#pragma once

// Builds script graphs into the game's Domino objects and runs them, on the game's Domino update. See Runtime.cpp.

#include "Graph.h"
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace Runtime
{
	struct NodeStatus
	{
		// DominoOperatorData::State, -1 while the node has no data (not reached yet)
		int32_t State = -1;
		uint32_t ExecutionCount = 0;
	};

	struct RunStatus
	{
		int ID = 0;
		std::string Name;
		bool Started = false;
		// Stopped by the user, or failed to build (Error)
		bool Stopped = false;
		std::string Error;
		// DominoScriptInstance::State (0 idle, 1 executing, 2 error), -1 before the first update
		int32_t InstanceState = -1;
		bool IsActive = false;
		std::map<int, NodeStatus> Nodes;
		// Variable name -> current value (dynamic value text)
		std::map<std::string, std::string> Variables;
		// The script's data (its arguments) -> current value, Out data is what the script wrote
		std::map<std::string, std::string> Data;
	};

	// Retargets the Domino update task to the module, call from ModuleLoad
	bool Install();
	// Whether the Domino update has run at least once (the engine loop is running)
	bool IsRunning();

	// Queues the script to be built and started on the next Domino update, returns the run's id
	int Run(const Graph::Script& script);
	void Stop(int runID);
	void StopAll();
	// Removes stopped runs from the list
	void ClearStopped();
	std::vector<RunStatus> GetRuns();

	// Default values of a class: an object constructed on the game thread on request, nullptr until it exists
	const void* GetPrototype(uint32_t classID);

	// Operator classes read from the scripts the game loaded so far
	uint32_t GetLearnedOperatorCount();
}
