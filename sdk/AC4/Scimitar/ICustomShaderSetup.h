#pragma once

#include "..\Global.h"

class ICustomShaderSetup : public Object
{
public:

};

class TimeOscillatorData : public ICustomShaderSetup
{
public:
	enum WaveType
	{
		Sine = 0x0,
		Square = 0x1,
		Triangle = 0x2,
		SawTooth = 0x3,
		PerlinNoise = 0x4,
		ValueNoise = 0x5,
	};

	WaveType m_Type;
	float m_Frequency;
	float m_Amplitude;
	float m_TimeBias;
	float m_Bias;
	uint32_t m_CurrentFrame;
	float m_Time;
	float m_Value;
};