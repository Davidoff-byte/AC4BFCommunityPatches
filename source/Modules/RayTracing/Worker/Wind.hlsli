// The game's wind, as its vertex shaders compute it (verified by running their bytecode on random inputs: the static
// layouts, the packed normal one and the skinned one all match). Added to the object space position. The shaders also bend
// plants away from the player (NGInteractionXY/Z, up to a few centimetres right next to them), which is left out.

// Shared by Skin.hlsl and Wind.hlsl, the worker's SkinConstants
cbuffer Constants : register(b0)
{
	uint VertexCount;
	float PositionScale;
	// windFactor, NGWindNoise of the draw, both 0 = no wind
	float WindFactor;
	float WindNoise;
	// g_CurrentTime.x, g_WeatherInfo.w
	float WindTime;
	float WindWeather;
	float2 ConstantsPadding;
	// g_GlobalWindVS, set per object
	float4 GlobalWind;
	// g_World rows
	float4 World[3];
};

float3 WindTriangle(float3 x)
{
	return frac(x) * 2.0 - 1.0;
}

float2 WindTriangle(float2 x)
{
	return frac(x) * 2.0 - 1.0;
}

float3 WindSmooth(float3 x)
{
	return x * x * (3.0 - 2.0 * abs(x));
}

float2 WindSmooth(float2 x)
{
	return x * x * (3.0 - 2.0 * abs(x));
}

// worldPosition without the sway, a and b = the vertex' weights
float3 WindDisplacement(float3 worldPosition, float3 normal, float a, float b)
{
	float amount = saturate(0.1 * GlobalWind.w);

	// Fine: leaves shiver along their normal, and a slow drift
	float2 fine = WindSmooth(WindTriangle(WindTriangle((worldPosition.xy + WindTime) * float2(0.07, 0.03)) * 16.0 + 0.5)) - 0.5;
	float wave = (fine.x + fine.y) * 0.1;
	float3 drift = WindTriangle((worldPosition + WindTime) * float3(0.008, 0.005, 0.003)) * amount * 0.1;
	drift = (WindSmooth(WindTriangle(drift * 0.4 + 0.5)) - 0.5) * amount;
	float3 result = ((normal * wave + GlobalWind.xyz * GlobalWind.w * 0.025) * amount + drift * float3(0.05, 0.06, 0.01)) * WindNoise;

	// Coarse: the whole plant bends with the wind
	float strength = WindWeather * GlobalWind.w + 2.0;
	float2 phase = WindTriangle((worldPosition.xy * b + WindTime) * float2(0.315, 0.125)) * strength * 2.5;
	float2 bend = WindSmooth(WindTriangle(phase * 0.07 + 0.5)) + float2(-0.5, 0.5);
	result += strength * WindFactor * GlobalWind.xyz * bend.y;
	result.z += WindFactor * bend.x;

	return result * a;
}

float3 WindToWorld(float3 position)
{
	float4 p = float4(position, 1.0);

	return float3(dot(p, World[0]), dot(p, World[1]), dot(p, World[2]));
}
