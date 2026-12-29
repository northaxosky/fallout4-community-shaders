#pragma once

#include "Settings/SettingsSchema.h"

namespace cs::features::grass_optimizations
{
	struct Settings
	{
		float RenderDistanceOverride = 0.0f;
		bool EnableEdgeFade = true;
		// Share of the render distance.
		float EdgeFadeFraction = 0.25f;
		float MinDensity = 0.12f;
		// Clump radius on screen.
		float FullDetailPixelSize = 10.0f;
		float FarClumpPixelSize = 20.0f;
		float MeshCostBias = 0.25f;
		float CostBiasStartDistance = 6000.0f;
		float InvisibleFadeCull = 0.0f;
		bool EnableOcclusionCulling = true;
		// A fraction of the occluder's view depth.
		float OcclusionDepthBias = 0.02f;
		float OcclusionTightness = 0.9f;
		bool EnableObjectClipping = true;
		// Units between the land and an object's underside.
		float ObjectClearance = 32.0f;
		// Cells around the camera's cell; 0 turns far grass off.
		std::int32_t FarGrassRadius = 8;
		// MiB of instance records.
		std::int32_t FarGrassMemory = 256;
	};

	inline constexpr settings::Schema kSchema{
		std::tuple{
			settings::Field{ "RenderDistanceOverride", "Grass Render Distance", &Settings::RenderDistanceOverride, settings::Range{ 0.0f, 100000.0f } }.Help("Removes grass past this distance, in units. 0 keeps the game's own limit, which this setting can only shorten."),
			settings::Field{ "EnableEdgeFade", "Soften Grass Edge", &Settings::EnableEdgeFade }.Help("Fades grass out before the distance where it ends."),
			settings::Field{ "EdgeFadeFraction", "Edge Fade Width", &Settings::EdgeFadeFraction, settings::Range{ 0.0f, 1.0f } }.Help("Share of the grass distance that fades. At 0.25 the fade starts three quarters of the way out. The game's own fade applies where it is stronger."),
			settings::Field{ "MinDensity", "Minimum Density", &Settings::MinDensity, settings::Range{ 0.0f, 1.0f } }.Help("Share of the grass kept where clumps look smallest. 1.0 turns thinning off."),
			settings::Field{ "FullDetailPixelSize", "Full-Detail Pixel Size", &Settings::FullDetailPixelSize, settings::Range{ 4.0f, 128.0f } }.Help("Clumps with at least this radius on screen, in pixels, all stay. Smaller ones thin out toward the minimum density. Raise it to start thinning closer to the camera."),
			settings::Field{ "FarClumpPixelSize", "Far Clump Pixel Size", &Settings::FarClumpPixelSize, settings::Range{ 0.0f, 64.0f } }.Help("Clumps below this radius on screen, in pixels, use the grass mod's LOD model, or a simpler version made from its own mesh. Raise it for more speed. 0 turns it off."),
			settings::Field{ "MeshCostBias", "Mesh Cost Bias", &Settings::MeshCostBias, settings::Range{ 0.0f, 1.0f } }.Help("Thins grass with more triangles earlier and ends it sooner. At 0 all grass is treated the same."),
			settings::Field{ "CostBiasStartDistance", "Cost Bias Start Distance", &Settings::CostBiasStartDistance, settings::Range{ 0.0f, 20000.0f } }.Help("Distance where the mesh cost bias starts, in units. It reaches full strength at twice this distance."),
			settings::Field{ "InvisibleFadeCull", "Invisible Fade Cull", &Settings::InvisibleFadeCull, settings::Range{ 0.0f, 0.5f } }.Help("Skips grass whose distance fade has dropped to this opacity. 0 skips only grass that is already invisible."),
			settings::Field{ "EnableOcclusionCulling", "Occlusion Culling", &Settings::EnableOcclusionCulling }.Help("Skips grass hidden behind terrain, rocks and buildings. Turn it off if grass flickers while the camera moves."),
			settings::Field{ "OcclusionDepthBias", "Occlusion Bias", &Settings::OcclusionDepthBias, settings::Range{ 0.0f, 0.2f } }.Help("How far behind an object grass must sit before it is skipped, as a share of the object's distance. Raise it if grass vanishes around the edges of rocks."),
			settings::Field{ "OcclusionTightness", "Occlusion Tightness", &Settings::OcclusionTightness, settings::Range{ 0.25f, 1.0f } }.Help("Size of each grass clump in the hidden test. 1.0 skips a clump only when all of it is hidden. Lower values skip more and can pop at object edges."),
			settings::Field{ "EnableObjectClipping", "Object Clipping", &Settings::EnableObjectClipping }.Help("Removes grass that grows inside rocks, roads, floors and walls. Grass next to them stays."),
			settings::Field{ "ObjectClearance", "Object Clearance", &Settings::ObjectClearance, settings::Range{ 0.0f, 256.0f } }.Help("How much room grass needs under an object that hangs over the ground, in units. Raise it if grass pokes up through low floors. Grass stays under anything higher, such as a bridge."),
			settings::Field{ "FarGrassRadius", "Far Grass Radius", &Settings::FarGrassRadius, settings::Range{ 0, 16 } }.Help("Grows grass this many cells out from the camera, past the cells the game loads. Grass fades out at that distance. 0 keeps the game's own range."),
			settings::Field{ "FarGrassMemory", "Far Grass Memory", &Settings::FarGrassMemory, settings::Range{ 8, 512 } }.Help("Most memory for far grass, in MiB. At the limit, the farthest cells stay bare.") }
	};
}
