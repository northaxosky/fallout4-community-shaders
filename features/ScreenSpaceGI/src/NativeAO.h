#pragma once

#include <optional>

namespace cs::features::ssgi
{
	// FO4 owns both flags except while standalone SSGI suppresses its composite.
	class NativeAOControl
	{
	public:
		void Update(bool& a_toggle, bool& a_active, bool a_enabled, bool a_suppress) noexcept
		{
			if (a_suppress) {
				if (!_saved)
					_saved = State{ a_toggle, a_active };
				a_toggle = false;
				// The SSLR depth pyramid still needs SAO_CS when the INI enables it.
				a_active = a_enabled;
			} else if (_saved) {
				a_toggle = _saved->toggle;
				a_active = _saved->active;
				_saved.reset();
			}
		}

	private:
		struct State
		{
			bool toggle, active;
		};
		std::optional<State> _saved;
	};
}
