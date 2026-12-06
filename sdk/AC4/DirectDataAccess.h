#pragma once

#include "Global.h"

class DirectDataAccess
{
public:
	void** vtable;

	inline static DirectDataAccess* GetInstance()
	{
		return *(DirectDataAccess**)0x4DD9268;
	}

	int FindAlternateSourceForFile(int originalSourceID, uint64_t key);
	bool FileExistsInAlternateSource(int sourceID, uint64_t key);
	bool KeyExists(uint64_t key);
	bool AlternateSourceExists(char* sourceName, int bigFileDataType);
	static bool FileExists(char* name);
};