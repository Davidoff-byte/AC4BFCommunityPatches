#include "GameBootstrap.h"

uint64_t GameBootstrap::GetObjectID(char* name, uint32_t classID)
{
	return Hook::CallClassMethod<uint64_t, GameBootstrap*, char*, uint32_t>(0x5F8120, this, name, classID);
}

uint64_t GameBootstrap::GetObjectID(const char* name, uint32_t classID)
{
	return Hook::CallClassMethod<uint64_t, GameBootstrap*, const char*, uint32_t>(0x5F8120, this, name, classID);
}