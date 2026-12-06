// Game side of the ray traced sun shadows (see ShadowMask.cpp and Shadows.cpp), drawn right after the game's
// lighting buffer pass, which wrote o0.xyz = ambient * AO and o0.w = min(cascade shadow * cloud shadow, particle shadow).
//
// PrepassPS: the game's depth (t0, R24) and normals (t1, n * 0.5 + 0.5) to the worker's input, R16G16B16A16_UINT (two
// channel 32 bit formats can't be shared): xy = asuint(view depth along Forward) low and high half, 0 for the sky,
// zw = octahedral normal as 16 bit unorms.
// CompositePS: rewrites o0.w with the worker's visibility in place of the cascade term, reprojected from the camera
// it was traced with. The cloud and particle shadows are the game's own, its textures and ShadowConstscb (b1) are
// still bound from the lighting pass.

cbuffer PrepassConstants : register(b0)
{
	// g_ReverseProjectionParams.zw: view depth = |w / (depth + z)|
	float2 ReverseProjection;
	float2 PrepassPadding;
};

Texture2D<float4> GameDepth : register(t0);
Texture2D<float4> GameNormals : register(t1);

cbuffer CompositeConstants : register(b0)
{
	// Current camera and the one the visibility was traced with, ray through NDC (x, y) = Forward + x * Right + y * Up
	float4 Right;
	float4 Up;
	float4 Forward;
	float4 Eye;
	float4 TracedRight;
	float4 TracedUp;
	float4 TracedForward;
	float4 TracedEye;
	float2 Size;
	// Bit 0: 0 = replace the cascade term, 1 = output visibility only (blended with MIN into the game's alpha)
	// Bit 1: rejected reprojections are shadowed instead of keeping the game's shadow (debugging)
	uint Mode;
	// Bit 0: the game's lighting pass uses the cloud shadow (t6), bit 1: the particle shadow (t7, not with PhysX off)
	uint Inputs;
	// g_ReverseProjectionParams.zw of the current frame
	float2 CompositeReverseProjection;
	float2 CompositePadding2;
};

// The newest traced frame's visibility and prepass output (the module's own copies, see Shadows.cpp)
Texture2D<float> Visibility : register(t0);
// The game's depth of this frame
Texture2D<float4> SceneDepth : register(t1);
// To reject reprojections onto what the traced frame saw at another depth
Texture2D<uint4> TracedDepthNormal : register(t2);
Texture2D<float4> CloudShadowTexture : register(t6);
Texture2D<float4> ParticleShadowTexture : register(t7);
SamplerState CloudShadowSampler : register(s6);
SamplerState ParticleShadowSampler : register(s7);

cbuffer ShadowConstscb : register(b1)
{
	float4 CloudUVScaleOffset;
	float4 CloudShadowsParams;
};

float4 FullscreenVS(uint id : SV_VertexID) : SV_Position
{
	float2 uv = float2((id << 1) & 2, id & 2);

	return float4(uv * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);
}

uint4 PrepassPS(float4 position : SV_Position) : SV_Target
{
	int3 pixel = int3(position.xy, 0);
	float depth = GameDepth.Load(pixel).x;
	// The game's constants give the negated depth (its view rays point backwards, e.g. z = -1.00008, w = 0.1)
	float viewDepth = depth >= 1.0 ? 0.0 : abs(ReverseProjection.y / (depth + ReverseProjection.x));

	float3 normal = GameNormals.Load(pixel).xyz * 2.0 - 1.0;
	normal /= max(abs(normal.x) + abs(normal.y) + abs(normal.z), 1e-6);
	float2 octahedral = normal.z >= 0.0 ? normal.xy : (1.0 - abs(normal.yx)) * (normal.xy >= 0.0 ? 1.0 : -1.0);
	uint2 packed = (uint2)round(saturate(octahedral * 0.5 + 0.5) * 65535.0);

	uint depthBits = asuint(viewDepth > 0.0 && viewDepth < 1e6 ? viewDepth : 0.0);

	return uint4(depthBits & 0xFFFF, depthBits >> 16, packed);
}

// Only alpha is written (blend state write mask), the value goes in .w
float4 CompositePS(float4 position : SV_Position) : SV_Target
{
	int2 pixel = int2(position.xy);
	float sceneDepth = SceneDepth.Load(int3(pixel, 0)).x;
	float viewDepth = sceneDepth >= 1.0 ? 0.0 : abs(CompositeReverseProjection.y / (sceneDepth + CompositeReverseProjection.x));

	if (!(viewDepth > 0.0 && viewDepth < 1e6))
	{
		return 1.0;
	}

	float2 uv = position.xy / Size;
	float2 ndc = float2(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0);
	float3 world = Eye.xyz + (Forward.xyz + ndc.x * Right.xyz + ndc.y * Up.xyz) * viewDepth;

	// Where this point was in the traced frame. Off screen there, or hidden behind something else (disoccluded around
	// a moving character), the pixel keeps the game's own shadow: of the 3x3 pixels around the reprojected one, the
	// one whose traced depth matches best is used, if any matches.
	float3 offset = world - TracedEye.xyz;
	float tracedDepth = dot(offset, TracedForward.xyz);

	if (tracedDepth <= 0.01)
	{
		if (Mode & 2)
		{
			return 0.0;
		}

		discard;
	}

	float2 tracedNdc = float2(dot(offset, TracedRight.xyz) / dot(TracedRight.xyz, TracedRight.xyz),
		dot(offset, TracedUp.xyz) / dot(TracedUp.xyz, TracedUp.xyz)) / tracedDepth;
	float2 tracedUv = float2(tracedNdc.x * 0.5 + 0.5, 0.5 - tracedNdc.y * 0.5);
	int2 center = int2(floor(tracedUv * Size));
	float tolerance = 0.05 * tracedDepth + 0.1;
	int2 tracedPixel = int2(-1, -1);

	// The exact pixel whenever it matches, the neighbours only for the pixels it doesn't (picking the best match
	// everywhere moved edges by a pixel from frame to frame)
	if (all(center >= 0) && all(center < int2(Size)))
	{
		uint4 traced = TracedDepthNormal.Load(int3(center, 0));
		tracedPixel = abs(asfloat(traced.x | (traced.y << 16)) - tracedDepth) < tolerance ? center : int2(-1, -1);
	}

	if (tracedPixel.x < 0)
	{
		float bestError = tolerance;

		[unroll]
		for (int y = -1; y <= 1; y++)
		{
			[unroll]
			for (int x = -1; x <= 1; x++)
			{
				int2 candidate = center + int2(x, y);

				if (all(candidate >= 0) && all(candidate < int2(Size)))
				{
					uint4 traced = TracedDepthNormal.Load(int3(candidate, 0));
					float error = abs(asfloat(traced.x | (traced.y << 16)) - tracedDepth);

					if (error < bestError)
					{
						bestError = error;
						tracedPixel = candidate;
					}
				}
			}
		}
	}

	if (tracedPixel.x < 0)
	{
		if (Mode & 2)
		{
			return 0.0;
		}

		discard;
	}

	// Averaged with the neighbours on the same surface (traced depth within the tolerance), the soft shadow rays'
	// noise and the remaining aliasing blend out, edges between objects stay
	float visibility = 0.0;
	float weight = 0.0;

	[unroll]
	for (int dy = -1; dy <= 1; dy++)
	{
		[unroll]
		for (int dx = -1; dx <= 1; dx++)
		{
			int2 neighbour = tracedPixel + int2(dx, dy);

			if (all(neighbour >= 0) && all(neighbour < int2(Size)))
			{
				uint4 traced = TracedDepthNormal.Load(int3(neighbour, 0));

				if (abs(asfloat(traced.x | (traced.y << 16)) - tracedDepth) < tolerance)
				{
					visibility += Visibility.Load(int3(neighbour, 0));
					weight += 1.0;
				}
			}
		}
	}

	visibility = weight > 0.0 ? visibility / weight : Visibility.Load(int3(tracedPixel, 0));

	if (Mode & 1)
	{
		return float4(0.0, 0.0, 0.0, visibility);
	}

	float cloud = 1.0;
	float particle = 1.0;

	if (Inputs & 1)
	{
		cloud = CloudShadowTexture.SampleLevel(CloudShadowSampler, world.xy * CloudUVScaleOffset.xy + CloudUVScaleOffset.zw, 0).x;
		cloud = saturate(saturate(cloud - CloudShadowsParams.y) + CloudShadowsParams.x);
	}

	if (Inputs & 2)
	{
		particle = ParticleShadowTexture.SampleLevel(ParticleShadowSampler, uv, 0).x;
	}

	return float4(0.0, 0.0, 0.0, min(visibility * cloud, particle));
}
