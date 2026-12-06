// Poses one skinned draw's mesh like the game's skinning vertex shaders (see rt::SkinnedItem): object position =
// sum over the vertex' bones of weight * Bones[index] * (position * PositionScale, 1), plus the wind (Wind.hlsli) along the
// posed normal. Writes float3 positions, the draw's BLAS is built or refitted from them.

#include "Wind.hlsli"

struct SkinVertex
{
	// Bind pose, int16 / 32767
	float3 Position;
	// 4 bone indices (R8G8B8A8_UINT) and 4 weights (R8G8B8A8_UNORM) per word, the second words are 0 for 4 bone layouts
	uint Indices0;
	uint Indices1;
	uint Weights0;
	uint Weights1;
	float3 Normal;
	float WindA;
	float WindB;
};

StructuredBuffer<SkinVertex> Vertices : register(t0);
// 42 bones of 3 rows
StructuredBuffer<float4> Bones : register(t1);
RWByteAddressBuffer Positions : register(u0);

static const uint BoneCount = 42;

float3 Transform(uint bone, float4 position)
{
	return float3(dot(position, Bones[bone * 3]), dot(position, Bones[bone * 3 + 1]), dot(position, Bones[bone * 3 + 2]));
}

[numthreads(64, 1, 1)]
void main(uint id : SV_DispatchThreadID)
{
	if (id >= VertexCount)
	{
		return;
	}

	SkinVertex vertex = Vertices[id];
	float4 position = float4(vertex.Position * PositionScale, 1.0);
	float4 normal = float4(vertex.Normal, 0.0);
	float3 result = 0.0;
	float3 posedNormal = 0.0;

	[unroll]
	for (uint i = 0; i < 8; i++)
	{
		uint shift = (i & 3) * 8;
		uint bone = ((i < 4 ? vertex.Indices0 : vertex.Indices1) >> shift) & 0xFF;
		float weight = (((i < 4 ? vertex.Weights0 : vertex.Weights1) >> shift) & 0xFF) / 255.0;

		if (weight > 0.0 && bone < BoneCount)
		{
			result += weight * Transform(bone, position);
			posedNormal += weight * Transform(bone, normal);
		}
	}

	if ((WindFactor != 0.0 || WindNoise != 0.0) && vertex.WindA > 0.0)
	{
		float length2 = dot(posedNormal, posedNormal);
		float3 unitNormal = length2 > 0.0 ? posedNormal / sqrt(length2) : float3(0.0, 0.0, 1.0);
		result += WindDisplacement(WindToWorld(result), unitNormal, vertex.WindA, vertex.WindB);
	}

	Positions.Store3(id * 12, asuint(result));
}
