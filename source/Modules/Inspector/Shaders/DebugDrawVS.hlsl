// Vertex shader of the debug renderer: position and vertex color, transformed by world * view * projection
// (the same as DirectXTK's BasicEffect with vertex colors and no lighting the tweaker used)

cbuffer Parameters : register(b0)
{
	row_major float4x4 WorldViewProj;
};

struct VSInput
{
	float3 Position : SV_Position;
	float4 Color : COLOR;
};

struct VSOutput
{
	float4 Position : SV_Position;
	float4 Color : COLOR;
};

VSOutput main(VSInput input)
{
	VSOutput output;
	output.Position = mul(float4(input.Position, 1.0f), WorldViewProj);
	output.Color = input.Color;
	return output;
}
