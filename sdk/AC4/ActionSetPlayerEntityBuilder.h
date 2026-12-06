#pragma once

#include "Global.h"

class ActionSetPlayerEntityBuilder
{
public:
	int vtable;
	int unk00; //const 0x10240000?
	int unk01;
	int unk02;
	int unk03;
	int TargetEntityString;
	int Entity2String;
	WORD unk04;
	WORD unk05;
	int unk06;
	int EntityBuilderHandle;
	int WorldHandle;
	char unk07;
	char unk08;
	char unk09;
	char unk10;

	void __thiscall HandleBuilderActionSet();
};
