#pragma once

#include <expected>
#include <string>

namespace cs
{
	class Feature;

	namespace telemetry
	{
		class Sink;
	}
}

namespace cs::features::shader_fixes
{
	// Corrects previous transforms the engine leaves stale for motion vectors.
	std::expected<void, std::string> InstallMotionVectors(Feature& a_owner);
	void CollectMotionVectorTelemetry(telemetry::Sink& a_sink);
}
