#pragma once

#include "PostProcessingSettings.h"
#include "Settings/LiveSettings.h"

namespace cs::settings
{
	class SettingsEdit;
}

namespace cs::features::post_processing
{
	class Grading;

	void DrawGrading(settings::SettingsEdit&, settings::LiveSettings<kSchema>&, Grading*);
}
