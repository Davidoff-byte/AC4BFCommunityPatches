// Sways one static draw's mesh in the wind (see Wind.hlsli). Writes float3 object space positions, the draw's BLAS is built
// or refitted from them.

#include "Wind.hlsli"

struct WindVertex
{
	float3 Position;
	float3 Normal;
	float A;
	float B;
};

StructuredBuffer<WindVertex> Vertices : register(t0);
RWByteAddressBuffer Positions : register(u0);

[numthreads(64, 1, 1)]
void main(uint id : SV_DispatchThreadID)
{
	if (id >= VertexCount)
	{
		return;
	}

	WindVertex vertex = Vertices[id];
	float3 result = vertex.Position + WindDisplacement(WindToWorld(vertex.Position), vertex.Normal, vertex.A, vertex.B);
	Positions.Store3(id * 12, asuint(result));
}
