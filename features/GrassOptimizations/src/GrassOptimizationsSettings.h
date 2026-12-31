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
			settings::Field{ "RenderDistanceOverride", "Grass Render Distance", &Settings::RenderDistanceOverride, settings::Range{ 0.0f, 100000.0f } }.Help("Where grass ends, in game units. It can only shorten the game's own distance. 0 uses the game's."),
			settings::Field{ "EnableEdgeFade", "Soften Grass Edge", &Settings::EnableEdgeFade }.Help("Grass fades out at its far edge."),
			settings::Field{ "EdgeFadeFraction", "Edge Fade Width", &Settings::EdgeFadeFraction, settings::Range{ 0.0f, 1.0f } }.Help("How much of the grass distance is used to fade out. At 25%, the last quarter fades."),
			settings::Field{ "MinDensity", "Minimum Density", &Settings::MinDensity, settings::Range{ 0.0f, 1.0f } }.Help("How much grass stays in the distance. Lower is faster. 100% keeps all of it."),
			settings::Field{ "FullDetailPixelSize", "Full-Detail Pixel Size", &Settings::FullDetailPixelSize, settings::Range{ 4.0f, 128.0f } }.Help("Clumps smaller than this on screen, in pixels, start to thin out. Higher is faster."),
			settings::Field{ "FarClumpPixelSize", "Far Clump Pixel Size", &Settings::FarClumpPixelSize, settings::Range{ 0.0f, 64.0f } }.Help("Clumps smaller than this on screen, in pixels, use meshes\\LOD\\Grass\\<mesh name>_LOD0.nif, or a simpler version built from the grass mesh. Higher is faster, 0 is off."),
			settings::Field{ "MeshCostBias", "Mesh Cost Bias", &Settings::MeshCostBias, settings::Range{ 0.0f, 1.0f } }.Help("Thins out detailed grass sooner than simple grass. 0 treats all grass the same."),
			settings::Field{ "CostBiasStartDistance", "Cost Bias Start Distance", &Settings::CostBiasStartDistance, settings::Range{ 0.0f, 20000.0f } }.Help("How far away Mesh Cost Bias starts, in game units. It reaches full strength at twice this distance."),
			settings::Field{ "InvisibleFadeCull", "Invisible Fade Cull", &Settings::InvisibleFadeCull, settings::Range{ 0.0f, 0.5f } }.Help("Skips grass that has faded to this opacity. 0 only skips grass you can't see at all."),
			settings::Field{ "EnableOcclusionCulling", "Occlusion Culling", &Settings::EnableOcclusionCulling }.Help("Skips grass hidden behind hills, rocks and buildings. Turn it off if grass flickers as you move."),
			settings::Field{ "OcclusionDepthBias", "Occlusion Bias", &Settings::OcclusionDepthBias, settings::Range{ 0.0f, 0.2f } }.Help("Raise it if grass disappears around the edges of rocks."),
			settings::Field{ "OcclusionTightness", "Occlusion Tightness", &Settings::OcclusionTightness, settings::Range{ 0.25f, 1.0f } }.Help("How easily hidden grass gets skipped. Lower is faster, but grass can pop in at edges."),
			settings::Field{ "EnableObjectClipping", "Object Clipping", &Settings::EnableObjectClipping }.Help("Removes grass inside rocks, roads, floors and walls."),
			settings::Field{ "ObjectClearance", "Object Clearance", &Settings::ObjectClearance, settings::Range{ 0.0f, 256.0f } }.Help("How low something must hang over the grass to remove it, in game units. Raise it if grass pokes through floors."),
			settings::Field{ "FarGrassRadius", "Far Grass Radius", &Settings::FarGrassRadius, settings::Range{ 0, 16 } }.Help("How many cells away grass still grows. 0 uses the game's own range."),
			settings::Field{ "FarGrassMemory", "Far Grass Memory", &Settings::FarGrassMemory, settings::Range{ 8, 512 } }.Help("Memory limit for far grass, in MiB. When it's full, the farthest cells stay bare.") }
	};
}
