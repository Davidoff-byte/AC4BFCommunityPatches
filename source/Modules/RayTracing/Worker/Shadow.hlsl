// Ray traced sun visibility, a few rays per pixel of the game's main view (see ../Shared/Protocol.h, ShadowState).
//
// DepthNormal (from the game's prepass, R16G16B16A16_UINT): xy = asuint(view depth along Forward) low and high half,
// 0 for the sky, zw = octahedral normal as 16 bit unorms. The world position is Eye + (Forward + ndc.x * Right + ndc.y * Up) * depth, the same
// reconstruction as the game's lighting pass.

RaytracingAccelerationStructure Scene : register(t0);
Texture2D<uint4> DepthNormal : register(t1);
RWTexture2D<unorm float> Visibility : register(u0);
// Save view diagnostic (Flags bit 17): for a 5x5 grid of pixels, the first instance blocking a sun ray + 1, asuint(its
// distance), blocked rays, rays
RWStructuredBuffer<uint4> ShadowProbes : register(u1);

// Alpha tested instances: their InstanceID is the entry
struct AlphaBinding
{
	uint Mesh;
	uint Texture;
	float Threshold;
	// log2 of the top mip's texels per metre
	float LodBase;
	float2 UvScale;
	float2 Padding;
};

StructuredBuffer<AlphaBinding> AlphaBindings : register(t2);
// First uint = byte offset of the UVs, then 3 uint per triangle in BLAS order, then 2 floats per vertex
ByteAddressBuffer AlphaMeshes[] : register(t0, space1);
Texture2D<float4> AlphaTextures[] : register(t0, space2);
SamplerState AlphaSampler : register(s0);

cbuffer Constants : register(b0)
{
	float4 Right;
	float4 Up;
	float4 Forward;
	float4 Eye;
	// Toward the sun
	float4 Sun;
	uint Width;
	uint Height;
	// Bit 0: surfaces facing away from the sun are shadowed without tracing, bits 8-15: rays per pixel
	uint Flags;
	float NormalBias;
	float DepthBias;
	// Depth error of one depth buffer step / depth^2
	float DepthStep;
	// tan of the sun disc's angular radius, the soft shadow rays are spread over it
	float SunRadius;
	float Padding;
	// g_EarthCurvatureParams, g_EarthCurvatureUpVector (see ShadowSlot)
	float4 EarthCurvature;
	float4 EarthCurvatureUp;
};

float3 DecodeNormal(uint2 packed)
{
	float2 octahedral = float2(packed) / 65535.0 * 2.0 - 1.0;
	float3 normal = float3(octahedral, 1.0 - abs(octahedral.x) - abs(octahedral.y));

	if (normal.z < 0.0)
	{
		normal.xy = (1.0 - abs(normal.yx)) * select(normal.xy >= 0.0, 1.0, -1.0);
	}

	return normalize(normal);
}

float3 WorldPosition(int2 pixel, float depth)
{
	float2 uv = (float2(pixel) + 0.5) / float2(Width, Height);
	float2 ndc = float2(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0);

	return Eye.xyz + (Forward.xyz + ndc.x * Right.xyz + ndc.y * Up.xyz) * depth;
}

// Whether an alpha tested triangle blocks the ray at the hit, as the game's pixel shader: the texture's alpha against the
// material's threshold. footprint = the size in metres the ray stands for there, picks the mip so that far leaves don't
// alias into noise.
bool AlphaCovers(uint bindingIndex, uint primitive, float2 barycentrics, float footprint)
{
	AlphaBinding binding = AlphaBindings[bindingIndex];
	ByteAddressBuffer mesh = AlphaMeshes[NonUniformResourceIndex(binding.Mesh)];
	uint uvs = mesh.Load(0);
	uint3 indices = mesh.Load3(4 + primitive * 12);
	float2 uv0 = asfloat(mesh.Load2(uvs + indices.x * 8));
	float2 uv1 = asfloat(mesh.Load2(uvs + indices.y * 8));
	float2 uv2 = asfloat(mesh.Load2(uvs + indices.z * 8));
	float2 uv = (uv0 * (1.0 - barycentrics.x - barycentrics.y) + uv1 * barycentrics.x + uv2 * barycentrics.y) * binding.UvScale;
	float lod = max(log2(max(footprint, 1e-5)) + binding.LodBase, 0.0);

	return AlphaTextures[NonUniformResourceIndex(binding.Texture)].SampleLevel(AlphaSampler, uv, lod).a >= binding.Threshold;
}

// Fixed per pixel, the sample pattern doesn't change from frame to frame
float Hash(uint2 pixel)
{
	uint value = pixel.x * 1973u + pixel.y * 9277u;
	value ^= value >> 16;
	value *= 0x7FEB352Du;
	value ^= value >> 15;
	value *= 0x846CA68Bu;
	value ^= value >> 16;

	return value / 4294967296.0;
}

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
	if (id.x >= Width || id.y >= Height)
	{
		return;
	}

	uint4 input = DepthNormal[id.xy];
	float depth = asfloat(input.x | (input.y << 16));

	if (!(depth > 0.0))
	{
		Visibility[id.xy] = 1.0;

		return;
	}

	// Metres per pixel at one metre from the eye
	float pixelSize = 2.0 * length(Right.xyz) / Width;
	float3 world = WorldPosition(int2(id.xy), depth);
	float3 normal = DecodeNormal(input.zw);

	// The vertex shaders bent this point by saturate(|p - eye| * .y - .z)^2 * Up (p unbent, its distance is close
	// enough to the bent one's), the scene isn't bent
	float bend = saturate(length(world - Eye.xyz) * EarthCurvature.y - EarthCurvature.z);
	world -= bend * bend * EarthCurvatureUp.xyz;

	// Save view diagnostic: does the traced scene have the surface the game rendered? A ray from the eye to the
	// rendered point, 0 = the scene has something in front, 0.5 = its surface is there, 0.75 = behind, 1 = nothing
	if (Flags & 0x10000)
	{
		float3 toPoint = world - Eye.xyz;
		float distance = length(toPoint);
		float tolerance = 0.02 * distance + 0.05;

		RayDesc primary;
		primary.Origin = Eye.xyz;
		primary.Direction = toPoint / distance;
		primary.TMin = 0.05;
		primary.TMax = distance * 1.5 + 10.0;

		RayQuery<RAY_FLAG_NONE> query;
		query.TraceRayInline(Scene, RAY_FLAG_NONE, 0xFF, primary);

		while (query.Proceed())
		{
			if (query.CandidateType() == CANDIDATE_NON_OPAQUE_TRIANGLE && AlphaCovers(query.CandidateInstanceID(), query.CandidatePrimitiveIndex(),
				query.CandidateTriangleBarycentrics(), query.CandidateTriangleRayT() * pixelSize))
			{
				query.CommitNonOpaqueTriangleHit();
			}
		}

		float t = query.CommittedRayT();
		Visibility[id.xy] = query.CommittedStatus() != COMMITTED_TRIANGLE_HIT ? 1.0 : t < distance - tolerance ? 0.0 : t > distance + tolerance ? 0.75 : 0.5;

		return;
	}

	if ((Flags & 1) && dot(normal, Sun.xyz) <= 0.0)
	{
		Visibility[id.xy] = 0.0;

		return;
	}

	// The 24 bit depth puts far points up to a step behind the surface (0.6 m at 1 km), so the start is pulled back
	// toward the camera by two steps, on top of the user biases
	float3 toEye = normalize(Eye.xyz - world);
	float quantization = 2.0 * depth * depth * DepthStep;

	RayDesc ray;
	ray.Origin = world + toEye * quantization + normal * (NormalBias + depth * DepthBias);
	ray.TMin = 0.01;
	ray.TMax = 5000.0;

	// Soft shadows: the rays are spread over the sun's disc (a Vogel spiral, rotated per pixel), the visibility is the
	// lit fraction. One hard ray per pixel aliased on detailed geometry, shimmering with every sub-pixel camera move.
	uint rays = max((Flags >> 8) & 0xFF, 1);
	float3 tangent = normalize(abs(Sun.z) < 0.9 ? cross(Sun.xyz, float3(0.0, 0.0, 1.0)) : cross(Sun.xyz, float3(1.0, 0.0, 0.0)));
	float3 bitangent = cross(Sun.xyz, tangent);
	float rotation = Hash(id.xy) * 6.2831853;
	uint lit = 0;
	uint2 cell = id.xy * 7 / uint2(Width, Height);
	uint2 probePixel = (cell * uint2(Width, Height) + uint2(Width, Height) / 2) / 7;
	bool probe = (Flags & 0x20000) && all(cell >= 1) && all(cell <= 5) && all(id.xy == probePixel);
	uint firstBlocker = 0;
	float firstDistance = 0.0;

	for (uint i = 0; i < rays; i++)
	{
		float radius = rays > 1 ? sqrt((i + 0.5) / rays) * SunRadius : 0.0;
		float angle = i * 2.3999632 + rotation;
		ray.Direction = normalize(Sun.xyz + (cos(angle) * tangent + sin(angle) * bitangent) * radius);

		RayQuery<RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH | RAY_FLAG_SKIP_CLOSEST_HIT_SHADER> query;
		query.TraceRayInline(Scene, RAY_FLAG_NONE, 0xFF, ray);

		while (query.Proceed())
		{
			// The ray stands for the receiving pixel's size only. The sun's disc is covered by the spread rays, widening
			// the footprint with it as well picked mips with texels of 10 cm and more: pixelated leaf shadows.
			if (query.CandidateType() == CANDIDATE_NON_OPAQUE_TRIANGLE && AlphaCovers(query.CandidateInstanceID(), query.CandidatePrimitiveIndex(),
				query.CandidateTriangleBarycentrics(), depth * pixelSize))
			{
				query.CommitNonOpaqueTriangleHit();
			}
		}

		bool blocked = query.CommittedStatus() == COMMITTED_TRIANGLE_HIT;
		lit += blocked ? 0 : 1;

		if (blocked && !firstBlocker)
		{
			firstBlocker = query.CommittedInstanceIndex() + 1;
			firstDistance = query.CommittedRayT();
		}
	}

	if (probe)
	{
		ShadowProbes[(cell.y - 1) * 5 + (cell.x - 1)] = uint4(firstBlocker, asuint(firstDistance), rays - lit, rays);
	}

	Visibility[id.xy] = (float)lit / rays;
}
