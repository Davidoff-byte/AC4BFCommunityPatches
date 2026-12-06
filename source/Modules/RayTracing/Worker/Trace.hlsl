// Validation view: primary rays from the game's camera against the TLAS (inline ray query, SM 6.5). If the image
// matches the game's view, the captured geometry and transforms are right.
//
// The camera is the frustum from the game's vertex shader globals: Forward is unit length, Right and Up are scaled by
// tan(fov / 2), so a ray through NDC (x, y) is Forward + x * Right + y * Up.

RaytracingAccelerationStructure Scene : register(t0);
RWTexture2D<float4> Output : register(u0);
// 5x5 grid of probe rays of the distance view: instance index, primitive index, asuint(t), hit
RWStructuredBuffer<uint4> Probes : register(u1);

cbuffer Constants : register(b0)
{
	float4 CameraRight;
	float4 CameraUp;
	float4 CameraForward;
	float4 Eye;
	uint Width;
	uint Height;
	uint Mode;
	// 1 = flip x, 2 = flip y
	uint Flags;
	// The three modes are traced into one texture stacked vertically
	uint OffsetY;
	uint3 Padding;
};

float3 HashColor(uint value)
{
	value ^= value >> 16;
	value *= 0x7FEB352D;
	value ^= value >> 15;
	value *= 0x846CA68B;
	value ^= value >> 16;

	return float3(value & 0xFF, (value >> 8) & 0xFF, (value >> 16) & 0xFF) / 255.0 * 0.8 + 0.2;
}

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
	if (id.x >= Width || id.y >= Height)
	{
		return;
	}

	float2 uv = (float2(id.xy) + 0.5) / float2(Width, Height);
	float2 ndc = float2(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0);

	if (Flags & 1)
	{
		ndc.x = -ndc.x;
	}

	if (Flags & 2)
	{
		ndc.y = -ndc.y;
	}

	RayDesc ray;
	ray.Origin = Eye.xyz;
	ray.Direction = normalize(CameraForward.xyz + ndc.x * CameraRight.xyz + ndc.y * CameraUp.xyz);
	ray.TMin = 0.05;
	ray.TMax = 100000.0;

	RayQuery<RAY_FLAG_FORCE_OPAQUE> query;
	query.TraceRayInline(Scene, RAY_FLAG_NONE, 0xFF, ray);

	while (query.Proceed())
	{
	}

	float3 color = lerp(float3(0.45, 0.6, 0.8), float3(0.15, 0.25, 0.45), uv.y);
	// Another instance's surface right behind the first hit: two coincident meshes, which shadow each other in
	// patches. Shown in magenta in the distance view, logged with the probes.
	uint second = 0;

	if (Mode == 0 && query.CommittedStatus() == COMMITTED_TRIANGLE_HIT)
	{
		// Every surface within the window around the hit (an exact duplicate is at distance 0), each candidate visited
		float window = 0.002 * query.CommittedRayT() + 0.05;
		RayDesc around;
		around.Origin = ray.Origin + ray.Direction * (query.CommittedRayT() - window);
		around.Direction = ray.Direction;
		around.TMin = 0.0;
		around.TMax = window * 2.0;

		RayQuery<RAY_FLAG_FORCE_NON_OPAQUE> next;
		next.TraceRayInline(Scene, RAY_FLAG_NONE, 0xFF, around);

		while (next.Proceed())
		{
			if (next.CandidateType() == CANDIDATE_NON_OPAQUE_TRIANGLE && next.CandidateInstanceIndex() != query.CommittedInstanceIndex())
			{
				second = next.CandidateInstanceIndex() + 1;
				next.Abort();
			}
		}
	}

	if (query.CommittedStatus() == COMMITTED_TRIANGLE_HIT)
	{
		float t = query.CommittedRayT();
		float fade = exp(-t / 200.0);

		if (Mode == 1)
		{
			color = HashColor(query.CommittedInstanceIndex()) * (0.35 + 0.65 * fade);
		}
		else if (Mode == 2)
		{
			color = HashColor(query.CommittedInstanceIndex() * 7919u + query.CommittedPrimitiveIndex()) * (0.35 + 0.65 * fade);
		}
		else
		{
			// Backfaces tinted red, a mirrored transform shows up as a red mesh
			color = query.CommittedTriangleFrontFace() ? float3(fade, fade, fade) : float3(fade, fade * 0.4, fade * 0.4);

			if (second)
			{
				color = float3(1.0, 0.0, 1.0) * (0.4 + 0.6 * fade);
			}
		}
	}

	Output[uint2(id.x, id.y + OffsetY)] = float4(color, 1.0);

	// Probe pixels at the centers of cells 1-5 of a 7x7 grid (21% .. 79% of the view)
	uint2 cell = id.xy * 7 / uint2(Width, Height);
	uint2 probePixel = (cell * uint2(Width, Height) + uint2(Width, Height) / 2) / 7;

	if (Mode == 0 && cell.x >= 1 && cell.x <= 5 && cell.y >= 1 && cell.y <= 5 && all(id.xy == probePixel))
	{
		bool hit = query.CommittedStatus() == COMMITTED_TRIANGLE_HIT;
		// w: 1 = hit, plus (coincident instance + 1) * 2
		Probes[(cell.y - 1) * 5 + (cell.x - 1)] = hit ? uint4(query.CommittedInstanceIndex(), query.CommittedPrimitiveIndex(), asuint(query.CommittedRayT()),
			1 + second * 2) : 0;
	}
}
