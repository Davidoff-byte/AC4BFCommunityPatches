#include "scimitarCommandLineOptions.h"

void scimitarCommandLineOptions::SetCommandLineOptions()
{
	//this->m_DisplayMapMenu = true;
	//this->m_E3 = true;
	//this->m_comicon = true;
	this->m_OverrideCrowdMaxNpc = 512;
	this->m_EnableOnlineServices = false;
	this->m_EnableOnlinePass = false;
	this->m_EnableUplayLinking = false;
	this->m_EnableOnlineTracking = false;
	this->m_FullScreen = false;
	this->m_NoTriggerGhost = false;
	this->m_LaunchedFromOtherExec = true;
	this->m_StartTool = true;
	//this->m_TextDisplay = true; //Crashes the game
	this->m_ShowFPS = true;
	this->m_GodMode = true;
	this->m_ConsoleOut = true;
	this->m_ExportFastload = true;
	this->m_EnableWhiteRoom = true;
}