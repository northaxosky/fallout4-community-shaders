#pragma once

#include "Menu/UI.h"
#include "Utils/Units.h"

#include <format>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

namespace cs::ui
{
	// How a field row reads; schema fields default each part and call sites override it.
	struct FieldPresentation
	{
		// The schema description when empty.
		std::string_view label;
		// The schema help when empty, or a renamed field's description.
		std::string_view help;
		// printf-style; null keeps the type's default.
		const char* format = nullptr;
		bool logarithmic = false;
		// Typed values stay inside the slider's range too.
		bool clamp = false;
		// Sliders show the stored value times this, for units like percent.
		float scale = 1.0f;
	};

	// A slider format that adds meters to a length in game units.
	[[nodiscard]] inline std::string DistanceFormat(float a_units, std::string_view a_number = "%.0f")
	{
		const float meters = a_units * util::kUnitsToMeters;
		return std::format("{} units ({:.{}f} m)", a_number, meters, meters < 10.0f ? 2 : 0);
	}

	// Identity and presentation of one field row.
	struct FieldSpec
	{
		// Unique on the feature's page.
		std::string_view id;
		FieldPresentation look;
		// Names the setting in RestartPending(); the label when empty.
		std::string_view restart;
		// The same for a setting outside a feature.
		bool restartPending = false;
		bool numericVector = false;
	};

	// A feature's row id, unique in the whole menu as search needs.
	[[nodiscard]] inline std::string FieldId(std::string_view a_feature, std::string_view a_id)
	{
		return std::format("{}.{}", a_feature, a_id);
	}

	// Carries the feature whose rows are being drawn.
	class FieldPage
	{
	public:
		// a_restart lists the settings (RestartPending) that need a restart.
		FieldPage(std::string_view a_feature, std::span<const std::string_view> a_restart) noexcept :
			_feature(a_feature), _restart(a_restart), _previous(Slot())
		{
			Slot() = this;
		}

		~FieldPage() { Slot() = _previous; }

		FieldPage(const FieldPage&) = delete;
		FieldPage& operator=(const FieldPage&) = delete;

		[[nodiscard]] static const FieldPage* Current() noexcept { return Slot(); }

		[[nodiscard]] std::string_view Feature() const noexcept { return _feature; }

		[[nodiscard]] bool NeedsRestart(std::string_view a_name) const noexcept
		{
			for (const auto restart : _restart)
				if (restart == a_name)
					return true;
			return false;
		}

	private:
		static const FieldPage*& Slot() noexcept
		{
			static thread_local const FieldPage* current = nullptr;
			return current;
		}

		std::string_view _feature;
		std::span<const std::string_view> _restart;
		const FieldPage* _previous;
	};

	// Shown with a row whose value waits for the next launch.
	inline constexpr const char* kRestartRequired = "Restart required";

	namespace detail
	{
		template <class Draw>
		Edit DrawFieldRow(const FieldSpec& a_spec, bool a_modified, std::function<void()> a_reset, Draw&& a_draw)
		{
			const auto* page = FieldPage::Current();
			const auto id = page ? FieldId(page->Feature(), a_spec.id) : std::string(a_spec.id);
			const std::string label(a_spec.look.label), help(a_spec.look.help);
			Edit edit;
			bool reset = false;
			if (const Field row{ id, { .label = label, .help = help, .changed = a_modified, .onReset = [&] {
										  a_reset();
										  reset = true;
									  } } };
				row) {
				edit = a_draw();
				if (a_spec.restartPending || (page && page->NeedsRestart(a_spec.restart.empty() ? a_spec.look.label : a_spec.restart)))
					row.Feedback(Severity::kWarning, kRestartRequired);
			}
			return reset ? Edit{ true, true } : edit;
		}
	}

	// Field row; Reset shows while a_modified, a_reset restores the default.
	template <class Draw, class Reset>
	Edit DrawField(const FieldSpec& a_spec, bool a_modified, Draw&& a_draw, Reset&& a_reset)
	{
		return detail::DrawFieldRow(a_spec, a_modified, std::forward<Reset>(a_reset), std::forward<Draw>(a_draw));
	}

	// A labeled row without a Reset. a_draw returns an Edit or nothing.
	template <class Draw>
	Edit DrawActionField(const FieldSpec& a_spec, Draw&& a_draw)
	{
		return detail::DrawFieldRow(a_spec, false, {}, [&]() -> Edit {
			if constexpr (std::is_void_v<std::invoke_result_t<Draw&>>) {
				a_draw();
				return {};
			} else {
				return a_draw();
			}
		});
	}
}
