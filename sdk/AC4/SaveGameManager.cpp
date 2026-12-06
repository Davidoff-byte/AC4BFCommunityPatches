#include "SaveGameManager.h"

void SaveGameManager::ScheduleSaveGame(int arg0, int arg1, int arg2) {
	Hook::CallClassMethod<void, SaveGameManager*, int, int, int>(0x00447e70, this, arg0, arg1, arg2);
}