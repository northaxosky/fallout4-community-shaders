#ifndef FO4_TERRAIN_CONTACT_HLSLI
#define FO4_TERRAIN_CONTACT_HLSLI

#include "FO4/ForwardPosition.hlsli"
#include "FO4/TerrainBlending/LandVertices.hlsli"
#include "TerrainBlending/TerrainBlending.hlsli"

// One object pixel beside the ground, relative to PosAdjust.
namespace FO4Contact
{
	// ContactMaskPS writes it: 4 bits of tilt and 4 of blend, both dithered.
	Texture2D<uint> ContactSurface : register(t57);

	// The edge noise lifts the band's top by half a band at most.
	static const float Reach = ContactLayout::Band * 1.5;

	float Odds(int2 pixel) { return Random::InterleavedGradientNoise(pixel + 0.5, SharedData::FrameCount); }
	uint PackSurface(float tilt, float blend, float2 odds) { return dot(uint2(float2(tilt, blend) * 15.0 + odds), uint2(1, 16)); }
	float UnpackTilt(uint packed) { return (packed & 15) / 15.0; }
	float UnpackBlend(uint packed) { return (packed >> 4) / 15.0; }

	struct Surface
	{
		GroundContact::Ground ground;
		float3 position;
		float3 toCamera;
		float3 stepX;
		float3 stepY;
		float3 flatNormal;
		float3 normal;
		float tilt;
		float height;
	};

	float Depth(int2 pixel) { return TerrainBlending::TerrainBlendingMaskTexture.Load(int3(pixel, 0)).x; }

	float3 Position(int2 pixel)
	{
		return FrameBuffer::ViewToWorld(FO4Forward::Unproject(FO4Forward::ScreenUV(float3(pixel + 0.5, 0.0)), FO4Depth::ProjectionDepth(Depth(pixel), false)));
	}

	// The shorter neighbor step stays on the pixel's own surface.
	float3 Step(float3 position, int2 pixel, int2 axis)
	{
		const float3 after = Position(pixel + axis) - position;
		const float3 before = position - Position(pixel - axis);
		return dot(after, after) < dot(before, before) ? after : before;
	}

	// Whether the face ends within a reach above a point, as a brick's does.
	bool EndsWithin(float3 position, float3 faceNormal, float reach)
	{
		const float2 uv = FrameBuffer::ViewToUV(FrameBuffer::WorldToView(position + float3(0.0, 0.0, reach)));
		const int2 pixel = uv * FrameBuffer::DynamicResolutionParams1.xy * SharedData::BufferDim.xy;
		return all(uv == saturate(uv)) && dot(Position(pixel) - position, faceNormal) < -2.0;
	}

	// A negative tilt takes the depth's own.
	Surface Evaluate(int2 pixel, float tilt, float3 position, float3 quadOrigin, uint base)
	{
		Surface surface = (Surface)0;
		surface.position = position;
		surface.toCamera = FrameBuffer::ViewToWorld(0.0) - position;
		surface.ground = FO4LandVertices::Sample(base, position.xy - quadOrigin.xy);
		surface.height = position.z - quadOrigin.z - surface.ground.height;
		// Land that lies far above a visible pixel is not drawn there.
		[branch] if (abs(surface.height) < Reach)
		{
			surface.stepX = Step(position, pixel, int2(1, 0));
			surface.stepY = Step(position, pixel, int2(0, 1));
			surface.flatNormal = normalize(cross(surface.stepX, surface.stepY));
			surface.flatNormal *= dot(surface.flatNormal, surface.toCamera) < 0.0 ? -1.0 : 1.0;
			surface.tilt = tilt < 0.0 ? GroundContact::Tilt(surface.flatNormal.z) : tilt;
			surface.normal = GroundContact::SmoothNormal(surface.tilt, surface.flatNormal.xy);
		}
		return surface;
	}

	// The ground's share; the mesh's lean keeps its triangles out of the band.
	float Blend(int2 pixel, Surface surface, float2 lean)
	{
		if (abs(surface.height) >= Reach)
			return 0.0;
		// Noise over the height turns a hole's edge into a gradient.
		const float reach = GroundContact::LowObject * (0.5 + 0.5 * Odds(pixel.yx));
		const bool low = EndsWithin(surface.position, surface.flatNormal, max(reach - surface.height, 0.0));
		// A leaf card's vertex normal may point up, or away from the side in view.
		const float3 smoothNormal = GroundContact::SmoothNormal(surface.tilt, lean);
		const float3 slope = dot(smoothNormal, surface.flatNormal) > 0.8 ? smoothNormal : surface.flatNormal;
		return GroundContact::Blend(surface.position.xy + FrameBuffer::CameraPosAdjust.xy, surface.height, low, slope, surface.ground.normal, length(surface.toCamera));
	}
}
#endif
