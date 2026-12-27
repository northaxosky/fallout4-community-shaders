#pragma once

#include <array>
#include <mutex>
#include <unordered_map>

namespace RE
{
	class NiLight;
}

namespace cs::features::interior_sun
{
	// Scales the engine's own values, so stock and injected passes agree.
	class RoomLighting
	{
	public:
		struct Scales
		{
			float sun = 1.0f;
			float ambient = 1.0f;
			float lamps = 1.0f;
		};

		// Once per frame; unit scales restore the engine's values.
		void Apply(const Scales& a_scales);
		// Buffered interiors keep their lights, so restore before detaching.
		void RestoreLamps();

	private:
		// The engine rewrites some values every frame and others once.
		class ScaledValue
		{
		public:
			void Apply(float& a_value, float a_scale);

		private:
			float _original = 0.0f;
			float _written = 0.0f;
			bool _active = false;
		};

		void ScaleLamps(float a_scale);

		ScaledValue _sun;
		std::array<ScaledValue, 4> _ambient;
		std::mutex _lampMutex;
		std::unordered_map<const RE::NiLight*, ScaledValue> _lamps;
	};
}
