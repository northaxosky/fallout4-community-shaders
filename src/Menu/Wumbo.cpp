#include "Menu/Wumbo.h"

#include <DearModdingUI/UI.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numbers>
#include <string_view>
#include <utility>

namespace cs::ui
{
	namespace
	{
		namespace dui = dmui::ui;
		using dui::Color32;
		using dui::Vec2;
		using dui::Vec4;
		using Clock = WumboState::Clock;

		constexpr std::string_view kStampText{ "WUMBO!" };
		constexpr float kPi = std::numbers::pi_v<float>;
		constexpr float kHueSpeed = 0.35f;
		constexpr float kGrowDuration = 0.75f;
		constexpr float kGrowScale = 2.0f;
		constexpr float kBorderFadeIn = 0.2f;
		// The stamp fades by 0.6 s, before the label spring settles.
		constexpr float kStampPop = 0.18f;
		constexpr float kStampFadeStart = 0.32f;
		constexpr float kStampFadeLength = 0.26f;
		// Flattens the starburst into an ellipse around the wide stamp text.
		constexpr float kStarburstSquash = 0.62f;
		constexpr float kConfettiStagger = 0.06f;
		constexpr float kConfettiFadeStart = 1.0f;
		constexpr float kConfettiFadeLength = 0.5f;
		constexpr float kCelebrationLifetime = kConfettiStagger + kConfettiFadeStart + kConfettiFadeLength;
		constexpr Vec4 kStampFill{ 1.0f, 0.92f, 0.25f, 1.0f };
		constexpr Vec4 kStampShadow{ 0.2f, 0.03f, 0.25f, 1.0f };

		[[nodiscard]] Vec2 operator+(Vec2 a_left, Vec2 a_right) noexcept { return { a_left.x + a_right.x, a_left.y + a_right.y }; }
		[[nodiscard]] Vec2 operator-(Vec2 a_left, Vec2 a_right) noexcept { return { a_left.x - a_right.x, a_left.y - a_right.y }; }
		[[nodiscard]] Vec2 operator*(Vec2 a_value, float a_scale) noexcept { return { a_value.x * a_scale, a_value.y * a_scale }; }

		[[nodiscard]] float Saturate(float a_value) noexcept { return std::clamp(a_value, 0.0f, 1.0f); }

		[[nodiscard]] Vec4 Lerp(Vec4 a_from, Vec4 a_to, float a_t) noexcept
		{
			return { std::lerp(a_from.x, a_to.x, a_t), std::lerp(a_from.y, a_to.y, a_t),
				std::lerp(a_from.z, a_to.z, a_t), std::lerp(a_from.w, a_to.w, a_t) };
		}

		[[nodiscard]] float EaseOutCubic(float a_t) noexcept
		{
			const auto rest = 1.0f - a_t;
			return 1.0f - rest * rest * rest;
		}

		// Damped spring: peaks 16.4% past 1 at t = 0.33, settles at t = 1.
		[[nodiscard]] float Spring(float a_t) noexcept
		{
			return a_t >= 1.0f ? 1.0f : 1.0f - std::exp(-5.0f * a_t) * std::cos(2.5f * kPi * a_t);
		}

		[[nodiscard]] Vec4 Hsv(float a_hue, float a_saturation, float a_value, float a_alpha = 1.0f) noexcept
		{
			const auto hue = a_hue - std::floor(a_hue);
			const auto channel = [&](float a_n) {
				const auto k = std::fmod(a_n + hue * 6.0f, 6.0f);
				return a_value - a_value * a_saturation * Saturate((std::min)(k, 4.0f - k));
			};
			return { channel(5.0f), channel(3.0f), channel(1.0f), a_alpha };
		}

		[[nodiscard]] float Random(std::uint32_t a_seed, std::uint32_t a_index) noexcept
		{
			auto x = a_seed * 0x9E3779B9u ^ (a_index + 0x7F4A7C15u) * 0x85EBCA6Bu;
			x ^= x >> 16;
			x *= 0x7FEB352Du;
			x ^= x >> 15;
			x *= 0x846CA68Bu;
			x ^= x >> 16;
			return static_cast<float>(x & 0xFFFFFFu) / 16777216.0f;
		}

		class Toggle
		{
		public:
			Toggle(bool& a_on, WumboState& a_state) noexcept :
				_on(a_on), _state(a_state), _now(Clock::now()) {}

			[[nodiscard]] bool On() const noexcept { return _on; }
			// Seconds since the state's epoch; small values keep float precision.
			[[nodiscard]] float Now() const noexcept { return Seconds(_now - _state.epoch); }

			[[nodiscard]] float Elapsed() const noexcept
			{
				return _state.changedAt ? Seconds(_now - *_state.changedAt) : std::numeric_limits<float>::infinity();
			}

			[[nodiscard]] float Progress(float a_duration) const noexcept { return Saturate(Elapsed() / a_duration); }

			[[nodiscard]] std::uint32_t Seed() const noexcept
			{
				return _state.changedAt ? static_cast<std::uint32_t>(_state.changedAt->time_since_epoch().count()) : 0u;
			}

			void Set(bool a_on) noexcept
			{
				if (_on == a_on)
					return;
				_on = a_on;
				_state.changedAt = _now;
			}

		private:
			[[nodiscard]] static float Seconds(Clock::duration a_duration) noexcept
			{
				return std::chrono::duration<float>(a_duration).count();
			}

			bool& _on;
			WumboState& _state;
			Clock::time_point _now;
		};

		[[nodiscard]] std::string_view VisibleLabel(const char* a_label) noexcept
		{
			const std::string_view label{ a_label };
			return label.substr(0, label.find("##"));
		}

		[[nodiscard]] Vec2 TextSize(std::string_view a_text, float a_size) noexcept
		{
			return dui::CalcTextSize(a_text) * (a_size / dui::GetFontSize());
		}

		// AddText cannot embolden, so 8 offset copies fake an outline or glow.
		void TextRing(dui::DrawList a_draw, Vec2 a_pos, float a_radius, Color32 a_color,
			std::string_view a_text, float a_size) noexcept
		{
			for (int step = 0; step < 8; ++step) {
				const auto angle = step * kPi * 0.25f;
				a_draw.AddText(a_pos + Vec2{ std::cos(angle), std::sin(angle) } * a_radius, a_color, a_text, a_size);
			}
		}

		// A frameless button gives custom art a click target.
		[[nodiscard]] bool HitArea(const char* a_id, Vec2 a_pos, Vec2 a_size) noexcept
		{
			dui::SetCursorScreenPos(a_pos);
			dui::PushStyleColor(dui::Color::kButton, Color32{});
			dui::PushStyleColor(dui::Color::kButtonHovered, Color32{});
			dui::PushStyleColor(dui::Color::kButtonActive, Color32{});
			dui::PushStyleVar(dui::StyleVar::kFrameBorderSize, 0.0f);
			const auto pressed = dui::Button(a_id, a_size);
			dui::PopStyleVar();
			dui::PopStyleColor(3);
			return pressed;
		}

		void DrawStar(dui::DrawList a_draw, Vec2 a_center, float a_radius, Color32 a_color) noexcept
		{
			const auto thin = a_radius * 0.22f;
			const std::array<Vec2, 4> vertical{ { a_center + Vec2{ 0.0f, -a_radius }, a_center + Vec2{ thin, 0.0f },
				a_center + Vec2{ 0.0f, a_radius }, a_center + Vec2{ -thin, 0.0f } } };
			const std::array<Vec2, 4> horizontal{ { a_center + Vec2{ -a_radius, 0.0f }, a_center + Vec2{ 0.0f, -thin },
				a_center + Vec2{ a_radius, 0.0f }, a_center + Vec2{ 0.0f, thin } } };
			a_draw.AddPolygonFilled(vertical, a_color);
			a_draw.AddPolygonFilled(horizontal, a_color);
		}

		constexpr std::array<Vec4, 8> kPalette{ { { 1.0f, 0.25f, 0.55f, 1.0f }, { 1.0f, 0.86f, 0.2f, 1.0f },
			{ 0.25f, 0.85f, 1.0f, 1.0f }, { 0.45f, 1.0f, 0.35f, 1.0f }, { 1.0f, 0.55f, 0.15f, 1.0f },
			{ 0.72f, 0.42f, 1.0f, 1.0f }, { 1.0f, 0.35f, 0.3f, 1.0f }, { 1.0f, 1.0f, 0.95f, 1.0f } } };

		// One hue clock for label, border and check mark keeps them in phase.
		[[nodiscard]] float RainbowHue(float a_offset, float a_now) noexcept { return a_offset - a_now * kHueSpeed; }

		[[nodiscard]] bool RainbowCheckbox(const char* a_id, Toggle& a_toggle) noexcept
		{
			const auto on = a_toggle.On();
			if (on)
				dui::PushStyleColor(dui::Color::kCheckMark, Hsv(RainbowHue(0.0f, a_toggle.Now()), 0.55f, 1.0f));
			auto value = on;
			const auto changed = dui::Checkbox(a_id, &value);
			if (on)
				dui::PopStyleColor();
			if (changed)
				a_toggle.Set(value);
			return changed;
		}

		void DrawRainbowBorder(dui::DrawList a_draw, Vec2 a_box, float a_now, float a_appear) noexcept
		{
			const auto font = dui::GetFontSize();
			const auto frame = dui::GetFrameHeight();
			DMUI_StyleMetrics metrics{};
			(void)dui::GetStyleMetrics(metrics);
			const auto inflate = font * 0.14f;
			const auto radius = metrics.frameRounding + inflate;
			const Vec2 min{ a_box.x - inflate, a_box.y - inflate };
			const Vec2 max{ a_box.x + frame + inflate, a_box.y + frame + inflate };
			constexpr int kCornerSteps = 8;
			std::array<Vec2, kCornerSteps * 4> path{};
			const std::array<Vec2, 4> corners{ { { max.x - radius, min.y + radius }, { max.x - radius, max.y - radius },
				{ min.x + radius, max.y - radius }, { min.x + radius, min.y + radius } } };
			for (int corner = 0; corner < 4; ++corner) {
				for (int step = 0; step < kCornerSteps; ++step) {
					const auto angle = (corner - 1 + static_cast<float>(step) / (kCornerSteps - 1)) * kPi * 0.5f;
					path[corner * kCornerSteps + step] = corners[corner] + Vec2{ std::cos(angle), std::sin(angle) } * radius;
				}
			}
			const auto pulse = 0.5f + 0.5f * std::sin(a_now * 7.0f);
			const auto thickness = font * (0.09f + 0.06f * pulse);
			for (const auto [scale, alpha] : { std::pair{ 3.2f, 0.18f + 0.12f * pulse }, std::pair{ 1.0f, 1.0f } }) {
				for (size_t index = 0; index < path.size(); ++index) {
					const auto hue = RainbowHue(static_cast<float>(index) / path.size(), a_now);
					const auto color = dui::GetColorU32(Hsv(hue, 0.8f, 1.0f), alpha * a_appear);
					a_draw.AddLine(path[index], path[(index + 1) % path.size()], color, thickness * scale);
					a_draw.AddCircleFilled(path[index], thickness * scale * 0.5f, color, 8);
				}
			}
		}

		void DrawStamp(dui::DrawList a_draw, Vec2 a_center, float a_elapsed, float a_now) noexcept
		{
			const auto pop = Spring(Saturate(a_elapsed / kStampPop));
			const auto fade = 1.0f - Saturate((a_elapsed - kStampFadeStart) / kStampFadeLength);
			const auto size = dui::GetFontSize() * 2.4f * pop;
			if (size <= 1.0f || fade <= 0.0f)
				return;
			const auto text = TextSize(kStampText, size);
			const auto spoke = [&](float a_angle, float a_radius) {
				return a_center + Vec2{ std::cos(a_angle), std::sin(a_angle) * kStarburstSquash } * a_radius;
			};
			constexpr int kSpikes = 16;
			for (int spike = 0; spike < kSpikes; ++spike) {
				const auto angle = (spike + a_now * 0.6f) * 2.0f * kPi / kSpikes;
				const auto outer = text.x * (spike % 2 ? 0.58f : 0.7f);
				const auto inner = text.x * 0.38f;
				const auto color = dui::GetColorU32(kPalette[spike % 2 ? 0 : 5], 0.85f * fade);
				a_draw.AddTriangleFilled(a_center, spoke(angle, outer), spoke(angle + 2.0f * kPi / kSpikes, inner), color);
				a_draw.AddTriangleFilled(a_center, spoke(angle - kPi / kSpikes, inner), spoke(angle, outer), color);
			}
			const auto at = a_center - text * 0.5f;
			const auto depth = size * 0.025f;
			const auto shadow = dui::GetColorU32(kStampShadow, fade);
			for (int layer = 3; layer >= 1; --layer)
				a_draw.AddText(at + Vec2{ depth, depth } * static_cast<float>(layer), shadow, kStampText, size);
			TextRing(a_draw, at, size * 0.045f, shadow, kStampText, size);
			a_draw.AddText(at, dui::GetColorU32(kStampFill, fade), kStampText, size);
		}

		void DrawConfetti(dui::DrawList a_draw, Vec2 a_source, float a_elapsed, std::uint32_t a_seed) noexcept
		{
			constexpr int kConfetti = 64;
			constexpr float kDrag = 2.2f;
			const auto font = dui::GetFontSize();
			const auto gravity = font * 32.0f;
			for (int index = 0; index < kConfetti; ++index) {
				const auto random = [&](std::uint32_t a_slot) { return Random(a_seed, index * 16u + a_slot); };
				const auto t = a_elapsed - random(0) * kConfettiStagger;
				if (t <= 0.0f)
					continue;
				const auto angle = (-90.0f + (random(1) - 0.5f) * 150.0f) * kPi / 180.0f;
				const auto speed = font * (16.0f + 26.0f * random(2));
				const Vec2 velocity{ std::cos(angle) * speed, std::sin(angle) * speed };
				const auto decay = (1.0f - std::exp(-kDrag * t)) / kDrag;
				const auto sway = std::sin(t * (5.0f + 4.0f * random(3)) + random(4) * 6.0f) * font * 0.5f * t;
				const Vec2 at{ a_source.x + velocity.x * decay + sway,
					a_source.y + (gravity / kDrag) * t + (velocity.y - gravity / kDrag) * decay };
				const auto spin = random(5) * 2.0f * kPi + (random(6) - 0.5f) * 16.0f * t;
				const auto tumble = std::cos(t * (5.0f + 7.0f * random(7)) + random(8) * 6.0f);
				const auto alpha = 1.0f - Saturate((t - kConfettiFadeStart) / kConfettiFadeLength);
				const auto shade = tumble < 0.0f ? 0.7f : 1.0f;
				const auto& base = kPalette[index % kPalette.size()];
				const auto color = dui::GetColorU32(Vec4{ base.x * shade, base.y * shade, base.z * shade, 1.0f }, alpha);
				const auto halfWidth = font * (0.22f + 0.14f * random(9)) * (std::max)(std::abs(tumble), 0.15f);
				const auto halfHeight = font * (0.11f + 0.07f * random(10));
				const Vec2 axisX{ std::cos(spin), std::sin(spin) };
				const Vec2 axisY{ -axisX.y, axisX.x };
				const auto point = [&](float a_x, float a_y) { return at + axisX * (a_x * halfWidth) + axisY * (a_y * halfHeight); };
				if (index % 3 == 0) {
					const std::array<Vec2, 3> triangle{ { point(0.0f, -1.6f), point(1.0f, 1.0f), point(-1.0f, 1.0f) } };
					a_draw.AddPolygonFilled(triangle, color);
				} else {
					const std::array<Vec2, 4> quad{ { point(-1.0f, -1.0f), point(1.0f, -1.0f), point(1.0f, 1.0f), point(-1.0f, 1.0f) } };
					a_draw.AddPolygonFilled(quad, color);
				}
			}
		}

		void DrawCelebration(Vec2 a_center, const Toggle& a_toggle) noexcept
		{
			const auto elapsed = a_toggle.Elapsed();
			if (!a_toggle.On() || elapsed >= kCelebrationLifetime)
				return;
			const auto foreground = dui::ForegroundDrawList();
			DrawStamp(foreground, a_center, elapsed, a_toggle.Now());
			DrawConfetti(foreground, a_center, elapsed, a_toggle.Seed());
		}

		struct RowLayout
		{
			bool changed;
			Vec2 box;
			Vec2 labelCenter;
		};

		[[nodiscard]] RowLayout RainbowRow(const char* a_label, Toggle& a_toggle) noexcept
		{
			const auto draw = dui::WindowDrawList();
			const auto font = dui::GetFontSize();
			const auto frame = dui::GetFrameHeight();
			const auto now = a_toggle.Now();
			DMUI_StyleMetrics metrics{};
			(void)dui::GetStyleMetrics(metrics);

			const auto progress = a_toggle.Progress(kGrowDuration);
			const auto grow = a_toggle.On() ? Spring(progress) : 1.0f - EaseOutCubic(progress);
			const auto rainbow = Saturate(grow);
			const auto size = font * (1.0f + kGrowScale * grow);
			const auto label = VisibleLabel(a_label);
			const auto text = TextSize(label, size);
			const auto margin = size * 0.14f * rainbow;
			const auto rowHeight = (std::max)(frame, text.y + margin * 2.0f);
			const auto origin = dui::GetCursorScreenPos();
			const Vec2 box{ origin.x, origin.y + (rowHeight - frame) * 0.5f };
			// The border glow needs clearance from the grown label.
			const auto borderGap = font * 0.45f * rainbow;
			const Vec2 textPos{ origin.x + frame + metrics.itemInnerSpacing.x + borderGap,
				origin.y + (rowHeight - text.y) * 0.5f };

			dui::PushID(a_label);
			dui::SetCursorScreenPos(box);
			auto changed = RainbowCheckbox("##box", a_toggle);
			if (HitArea("##label", { textPos.x, origin.y }, { text.x, rowHeight })) {
				a_toggle.Set(!a_toggle.On());
				changed = true;
			}
			dui::PopID();
			dui::SetCursorScreenPos(origin);
			dui::Dummy({ textPos.x - origin.x + text.x, rowHeight });

			const auto plain = dui::GetStyleColor(dui::Color::kText);
			for (size_t index = 0; index < label.size(); ++index) {
				const auto glyph = label.substr(index, 1);
				const auto hue = RainbowHue(static_cast<float>(index) / label.size(), now);
				const auto wave = std::sin(now * 4.0f + index * 0.8f) * size * 0.07f * rainbow;
				const Vec2 at{ textPos.x + TextSize(label.substr(0, index), size).x, textPos.y + wave };
				if (rainbow > 0.0f) {
					const auto glow = dui::GetColorU32(Hsv(hue, 0.85f, 1.0f), 0.09f * rainbow);
					for (const auto radius : { 0.09f, 0.05f })
						TextRing(draw, at, size * radius, glow, glyph, size);
				}
				draw.AddText(at, dui::GetColorU32(Lerp(plain, Hsv(hue, 0.7f, 1.0f), rainbow)), glyph, size);
			}

			constexpr std::array<Vec2, 4> kSparkles{ { { -0.03f, 0.12f }, { 1.03f, 0.2f }, { 0.36f, 0.94f }, { 0.8f, 0.04f } } };
			for (size_t index = 0; index < kSparkles.size() && rainbow > 0.0f; ++index) {
				const auto twinkle = (std::max)(0.0f, std::sin(now * 3.5f + index * 1.9f));
				const Vec2 at{ textPos.x + kSparkles[index].x * text.x, origin.y + kSparkles[index].y * rowHeight };
				DrawStar(draw, at, size * 0.13f * (0.5f + 0.5f * twinkle),
					dui::GetColorU32(Hsv(RainbowHue(index * 0.27f, now), 0.25f, 1.0f), twinkle * twinkle * rainbow));
			}
			return { changed, box, textPos + text * 0.5f };
		}
	}

	bool Wumbo(const char* a_label, bool& a_value, WumboState& a_state) noexcept
	{
		Toggle toggle{ a_value, a_state };
		const auto row = RainbowRow(a_label, toggle);
		if (!toggle.On())
			return row.changed;
		DrawRainbowBorder(dui::WindowDrawList(), row.box, toggle.Now(), toggle.Progress(kBorderFadeIn));
		DrawCelebration(row.labelCenter, toggle);
		return row.changed;
	}
}
