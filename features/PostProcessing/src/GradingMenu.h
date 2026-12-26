#pragma once

#include "PostProcessingSettings.h"

namespace cs::settings
{
	class SettingsEdit;
	template <const auto&>
	class LiveSettings;
}

namespace cs::features::post_processing
{
	class Grading;

	void DrawGrading(settings::SettingsEdit&, settings::LiveSettings<kSchema>&, Grading*);
}
