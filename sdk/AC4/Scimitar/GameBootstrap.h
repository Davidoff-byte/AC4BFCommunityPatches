#pragma once

#include "../Global.h"

class LoadInfo
{
public:
	String m_FileName;
	ObjectID m_ObjectID;
	uint32_t m_FileClassID;
};

class GameBootstrap : ManagedObject
{
public:
	Reference m_AnimTrackBuiltinTracksTable;
	Handle m_InitialWorld;
	Handle m_DefaultMissionRoot;
	SmallArray<Reference> m_GlobalObjects;
	SmallArray<LoadInfo> m_LoadInfo;
	SmallArray<LoadInfo> m_MissionInfo;
	SmallArray<LoadInfo> m_DynamicLoadInfo;
	SmallArray<LoadInfo> m_DynamicMissionInfo;
	bool m_UpdatedLoadInfo;

	inline static GameBootstrap* GetInstance()
	{
		return Hook::CallStdMethod<GameBootstrap*>(0x5F8100);
	}

	uint64_t GetObjectID(char* name, uint32_t classID);
	uint64_t GetObjectID(const char* name, uint32_t classID);
};
