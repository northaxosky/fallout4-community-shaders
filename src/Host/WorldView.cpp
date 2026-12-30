#include "Host/WorldView.h"

#include "RE/M/Main.h"
#include "RE/N/NiCamera.h"

namespace cs::host
{
	std::optional<dmui::ui::Vec2> WorldView::Project(const RE::NiPoint3& a_point) const
	{
		const auto* camera = RE::Main::WorldRootCamera();
		if (!camera)
			return std::nullopt;
		// The engine divides by |w|, which mirrors points behind the camera.
		const auto& row = camera->worldToCam[3];
		float x = 0.0f, y = 0.0f, z = 0.0f;
		if (row[0] * a_point.x + row[1] * a_point.y + row[2] * a_point.z + row[3] <= 0.0f ||
			!camera->WorldPtToScreenPt3(a_point, x, y, z, 1e-5f))
			return std::nullopt;
		return dmui::ui::Vec2{ x * size.x, (1.0f - y) * size.y };
	}
}
