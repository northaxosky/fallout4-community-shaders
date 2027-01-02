#include "Menu/Wumbo.h"

#include "Menu/UI.h"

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
		constexpr Rgba kStampFill{ 1.0f, 0.92f, 0.25f, 1.0f };
		constexpr Rgba kStampShadow{ 0.2f, 0.03f, 0.25f, 1.0f };

		[[nodiscard]] Vec2 operator+(Vec2 a_left, Vec2 a_right) noexcept { return { a_left.x + a_right.x, a_left.y + a_right.y }; }
		[[nodiscard]] Vec2 operator-(Vec2 a_left, Vec2 a_right) noexcept { return { a_left.x - a_right.x, a_left.y - a_right.y }; }
		[[nodiscard]] Vec2 operator*(Vec2 a_value, float a_scale) noexcept { return { a_value.x * a_scale, a_value.y * a_scale }; }

		[[nodiscard]] float Saturate(float a_value) noexcept { return std::clamp(a_value, 0.0f, 1.0f); }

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

		[[nodiscard]] Rgba Hsv(float a_hue, float a_saturation, float a_value, float a_alpha = 1.0f) noexcept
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

		[[nodiscard]] Vec2 TextSize(std::string_view a_text, float a_size) noexcept
		{
			return MeasureText(a_text) * (a_size / Metrics().fontSize);
		}

		// Text cannot embolden, so 8 offset copies fake an outline or glow.
		void TextRing(Shapes& a_draw, Vec2 a_pos, float a_radius, std::uint32_t a_color,
			std::string_view a_text, float a_size)
		{
			for (int step = 0; step < 8; ++step) {
				const auto angle = step * kPi * 0.25f;
				a_draw.Text(a_pos + Vec2{ std::cos(angle), std::sin(angle) } * a_radius, a_color, a_text, a_size);
			}
		}

		void DrawStar(Shapes& a_draw, Vec2 a_center, float a_radius, std::uint32_t a_color)
		{
			const auto thin = a_radius * 0.22f;
			const std::array<Vec2, 4> vertical{ { a_center + Vec2{ 0.0f, -a_radius }, a_center + Vec2{ thin, 0.0f },
				a_center + Vec2{ 0.0f, a_radius }, a_center + Vec2{ -thin, 0.0f } } };
			const std::array<Vec2, 4> horizontal{ { a_center + Vec2{ -a_radius, 0.0f }, a_center + Vec2{ 0.0f, -thin },
				a_center + Vec2{ a_radius, 0.0f }, a_center + Vec2{ 0.0f, thin } } };
			a_draw.PolygonFilled(vertical, a_color);
			a_draw.PolygonFilled(horizontal, a_color);
		}

		constexpr std::array<Rgba, 8> kPalette{ { { 1.0f, 0.25f, 0.55f, 1.0f }, { 1.0f, 0.86f, 0.2f, 1.0f },
			{ 0.25f, 0.85f, 1.0f, 1.0f }, { 0.45f, 1.0f, 0.35f, 1.0f }, { 1.0f, 0.55f, 0.15f, 1.0f },
			{ 0.72f, 0.42f, 1.0f, 1.0f }, { 1.0f, 0.35f, 0.3f, 1.0f }, { 1.0f, 1.0f, 0.95f, 1.0f } } };

		// One hue clock for label, border and check mark keeps them in phase.
		[[nodiscard]] float RainbowHue(float a_offset, float a_now) noexcept { return a_offset - a_now * kHueSpeed; }

		void DrawCheckbox(Shapes& a_draw, Vec2 a_box, bool a_hovered, const Toggle& a_toggle)
		{
			const auto theme = Theme();
			const auto metrics = Metrics();
			const auto frame = metrics.frameHeight;
			const auto fill = Mix(theme.windowBackground | 0xFFu, theme.text, 0.075f);
			a_draw.RectFilled(a_box, a_box + Vec2{ frame, frame }, a_hovered ? Mix(fill, theme.accent, 0.18f) : fill, metrics.frameRounding);
			if (!a_toggle.On())
				return;
			const auto inset = (std::max)(1.0f, std::floor(frame / 6.0f));
			const auto stroke = (std::max)(1.0f, (frame - inset * 2.0f) / 5.0f);
			const auto third = (frame - inset * 2.0f - stroke * 0.5f) / 3.0f;
			const Vec2 bend = a_box + Vec2{ inset + stroke * 0.25f + third, inset + stroke * 0.25f + third * 2.5f };
			const std::array<Vec2, 3> mark{ { bend - Vec2{ third, third }, bend, bend + Vec2{ third * 2.0f, -third * 2.0f } } };
			a_draw.Polyline(mark, Pack(Hsv(RainbowHue(0.0f, a_toggle.Now()), 0.55f, 1.0f)), stroke);
		}

		void DrawRainbowBorder(Shapes& a_draw, Vec2 a_box, float a_now, float a_appear)
		{
			const auto metrics = Metrics();
			const auto font = metrics.fontSize;
			const auto frame = metrics.frameHeight;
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
					const auto color = Fade(Pack(Hsv(hue, 0.8f, 1.0f)), alpha * a_appear);
					a_draw.Line(path[index], path[(index + 1) % path.size()], color, thickness * scale);
					a_draw.CircleFilled(path[index], thickness * scale * 0.5f, color);
				}
			}
		}

		void DrawStamp(Shapes& a_draw, Vec2 a_center, float a_elapsed, float a_now)
		{
			const auto pop = Spring(Saturate(a_elapsed / kStampPop));
			const auto fade = 1.0f - Saturate((a_elapsed - kStampFadeStart) / kStampFadeLength);
			const auto size = Metrics().fontSize * 2.4f * pop;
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
				const auto color = Fade(Pack(kPalette[spike % 2 ? 0 : 5]), 0.85f * fade);
				a_draw.TriangleFilled(a_center, spoke(angle, outer), spoke(angle + 2.0f * kPi / kSpikes, inner), color);
				a_draw.TriangleFilled(a_center, spoke(angle - kPi / kSpikes, inner), spoke(angle, outer), color);
			}
			const auto at = a_center - text * 0.5f;
			const auto depth = size * 0.025f;
			const auto shadow = Fade(Pack(kStampShadow), fade);
			for (int layer = 3; layer >= 1; --layer)
				a_draw.Text(at + Vec2{ depth, depth } * static_cast<float>(layer), shadow, kStampText, size);
			TextRing(a_draw, at, size * 0.045f, shadow, kStampText, size);
			a_draw.Text(at, Fade(Pack(kStampFill), fade), kStampText, size);
		}

		void DrawConfetti(Shapes& a_draw, Vec2 a_source, float a_elapsed, std::uint32_t a_seed)
		{
			constexpr int kConfetti = 64;
			constexpr float kDrag = 2.2f;
			const auto font = Metrics().fontSize;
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
				const auto color = Fade(Pack({ base.r * shade, base.g * shade, base.b * shade }), alpha);
				const auto halfWidth = font * (0.22f + 0.14f * random(9)) * (std::max)(std::abs(tumble), 0.15f);
				const auto halfHeight = font * (0.11f + 0.07f * random(10));
				const Vec2 axisX{ std::cos(spin), std::sin(spin) };
				const Vec2 axisY{ -axisX.y, axisX.x };
				const auto point = [&](float a_x, float a_y) { return at + axisX * (a_x * halfWidth) + axisY * (a_y * halfHeight); };
				if (index % 3 == 0) {
					const std::array<Vec2, 3> triangle{ { point(0.0f, -1.6f), point(1.0f, 1.0f), point(-1.0f, 1.0f) } };
					a_draw.PolygonFilled(triangle, color);
				} else {
					const std::array<Vec2, 4> quad{ { point(-1.0f, -1.0f), point(1.0f, -1.0f), point(1.0f, 1.0f), point(-1.0f, 1.0f) } };
					a_draw.PolygonFilled(quad, color);
				}
			}
		}

		void DrawCelebration(Vec2 a_center, const Toggle& a_toggle)
		{
			const auto elapsed = a_toggle.Elapsed();
			if (!a_toggle.On() || elapsed >= kCelebrationLifetime)
				return;
			Draw([&](Shapes& a_draw) {
				DrawStamp(a_draw, a_center, elapsed, a_toggle.Now());
				DrawConfetti(a_draw, a_center, elapsed, a_toggle.Seed());
			},
				DrawTarget::kForeground);
		}

		struct LabelLook
		{
			std::string_view text;
			float size, rainbow;
		};

		void DrawLabel(Shapes& a_draw, const LabelLook& a_label, Vec2 a_pos, Vec2 a_size, const CanvasArea& a_row, float a_now)
		{
			const auto& [label, size, rainbow] = a_label;
			const auto plain = Theme().text;
			for (size_t index = 0; index < label.size(); ++index) {
				const auto glyph = label.substr(index, 1);
				const auto hue = RainbowHue(static_cast<float>(index) / label.size(), a_now);
				const auto wave = std::sin(a_now * 4.0f + index * 0.8f) * size * 0.07f * rainbow;
				const Vec2 at{ a_pos.x + TextSize(label.substr(0, index), size).x, a_pos.y + wave };
				if (rainbow > 0.0f) {
					const auto glow = Fade(Pack(Hsv(hue, 0.85f, 1.0f)), 0.09f * rainbow);
					for (const auto radius : { 0.09f, 0.05f })
						TextRing(a_draw, at, size * radius, glow, glyph, size);
				}
				a_draw.Text(at, Mix(plain, Pack(Hsv(hue, 0.7f, 1.0f)), rainbow), glyph, size);
			}

			constexpr std::array<Vec2, 4> kSparkles{ { { -0.03f, 0.12f }, { 1.03f, 0.2f }, { 0.36f, 0.94f }, { 0.8f, 0.04f } } };
			for (size_t index = 0; index < kSparkles.size() && rainbow > 0.0f; ++index) {
				const auto twinkle = (std::max)(0.0f, std::sin(a_now * 3.5f + index * 1.9f));
				const Vec2 at{ a_pos.x + kSparkles[index].x * a_size.x, a_row.At(0.0f, kSparkles[index].y).y };
				DrawStar(a_draw, at, size * 0.13f * (0.5f + 0.5f * twinkle),
					Fade(Pack(Hsv(RainbowHue(index * 0.27f, a_now), 0.25f, 1.0f)), twinkle * twinkle * rainbow));
			}
		}
	}

	bool Wumbo(const char* a_label, bool& a_value, WumboState& a_state)
	{
		Toggle toggle{ a_value, a_state };
		const auto metrics = Metrics();
		const auto font = metrics.fontSize;
		const auto frame = metrics.frameHeight;

		const auto progress = toggle.Progress(kGrowDuration);
		const auto grow = toggle.On() ? Spring(progress) : 1.0f - EaseOutCubic(progress);
		const auto rainbow = Saturate(grow);
		const LabelLook label{ a_label, font * (1.0f + kGrowScale * grow), rainbow };
		const auto text = TextSize(label.text, label.size);
		const auto margin = label.size * 0.14f * rainbow;
		const auto rowHeight = (std::max)(frame, text.y + margin * 2.0f);
		// The border glow needs clearance from the grown label.
		const auto textX = frame + font * (0.3f + 0.45f * rainbow);

		// The cell ends at the label, so the rest of the line takes no clicks.
		CanvasArea area;
		if (const Layout row{ a_label, { Units((textX + text.x) / metrics.unit) } }; row) {
			row.Next();
			area = Canvas("toggle", { .heightUnits = rowHeight / metrics.unit, .focusable = true });
		}
		// Hidden by the page filter.
		if (area.Width() <= 0.0f)
			return false;
		if (area.pressed)
			toggle.Set(!toggle.On());

		const Vec2 box = area.min + Vec2{ 0.0f, (rowHeight - frame) * 0.5f };
		const Vec2 textPos = area.min + Vec2{ textX, (rowHeight - text.y) * 0.5f };
		Draw([&](Shapes& a_draw) {
			DrawCheckbox(a_draw, box, area.hovered, toggle);
			DrawLabel(a_draw, label, textPos, text, area, toggle.Now());
			if (toggle.On())
				DrawRainbowBorder(a_draw, box, toggle.Now(), toggle.Progress(kBorderFadeIn));
		});
		DrawCelebration(textPos + text * 0.5f, toggle);
		return area.pressed;
	}
}
