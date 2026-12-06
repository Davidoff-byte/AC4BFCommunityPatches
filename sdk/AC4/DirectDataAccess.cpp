#include "DirectDataAccess.h"

int DirectDataAccess::FindAlternateSourceForFile(int originalSourceID, uint64_t key)
{
	return Hook::CallClassMethod<int, DirectDataAccess*, int, uint64_t>(0xA07C30, this, originalSourceID, key);
}

bool DirectDataAccess::FileExistsInAlternateSource(int sourceID, uint64_t key)
{
	return Hook::CallClassMethod<int, DirectDataAccess*, int, uint64_t>(0xA05060, this, sourceID, key);
}

bool DirectDataAccess::KeyExists(uint64_t key)
{
	return Hook::CallClassMethod<int, DirectDataAccess*, uint64_t>(0xA03CF0, this, key);
}

bool DirectDataAccess::AlternateSourceExists(char* sourceName, int bigFileDataType)
{
	return Hook::CallClassMethod<bool, DirectDataAccess*, char*, int>(0xA06350, this, sourceName, bigFileDataType);
}

bool DirectDataAccess::FileExists(char* name)
{
	return Hook::CallStdMethod<int, char*>(0xA02AF0, name);
}