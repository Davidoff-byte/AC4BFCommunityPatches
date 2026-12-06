#pragma once

namespace CustomClasses
{
	// Hooks Engine::RegisterClasses so classes queued by modules get registered with the game's ClassManager
	void Install();

	// Queues a ClassDescriptor (owned by the module, alive for the rest of the process) for registration. False if the
	// hook isn't installed or the game already registered its classes.
	bool Add(const char* owner, void* descriptor);
}
