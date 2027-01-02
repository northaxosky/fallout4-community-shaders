#pragma once

#include "../package/Shaders/FO4/DebugViewOwners.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

struct ID3D11ShaderResourceView;

namespace cs
{
	class Feature;

	enum class FeatureDebugViewKind : std::uint8_t
	{
		kTexturePreview,
		kFullscreen
	};

	// A value pinned for testing; it lasts until cleared and is never saved.
	class FeatureDebugOverride
	{
	public:
		constexpr FeatureDebugOverride(std::string_view a_id, std::string_view a_label, float a_maximum) noexcept :
			id(a_id), label(a_label), maximum(a_maximum) {}

		std::optional<float> Get() const noexcept
		{
			const float value = _value.load(std::memory_order_relaxed);
			return value < 0.0f ? std::nullopt : std::optional{ value };
		}
		void Set(std::optional<float> a_value) noexcept { _value.store(a_value.value_or(-1.0f), std::memory_order_relaxed); }

		const std::string_view id;
		const std::string_view label;
		// The accepted range starts at zero.
		const float maximum;

	private:
		std::atomic<float> _value{ -1.0f };
	};

	struct FullscreenDebugData
	{
		std::uint32_t owner = FullscreenDebugOwner::None;
		std::uint32_t mode = 0;
		std::array<float, 4> params{};
		ID3D11ShaderResourceView* texture = nullptr;
	};

	struct FeatureDebugTexture
	{
		ID3D11ShaderResourceView* texture = nullptr;
		std::uint32_t width = 0;
		std::uint32_t height = 0;
		std::string_view unavailableText = "Texture not allocated.";
	};

	class DebugSnapshotRequest
	{
	public:
		void Select(bool a_selected) noexcept
		{
			const bool wasSelected = _selected.exchange(a_selected, std::memory_order_acq_rel);
			if (a_selected && !wasSelected)
				Refresh();
			else if (!a_selected)
				Reset();
		}

		void Refresh() noexcept { _requested.fetch_add(1, std::memory_order_release); }

		[[nodiscard]] std::uint64_t Revision() const noexcept
		{
			return _captured.load(std::memory_order_acquire);
		}

		[[nodiscard]] std::uint64_t Pending() const noexcept
		{
			const auto request = _requested.load(std::memory_order_acquire);
			return request != _captured.load(std::memory_order_acquire) ? request : 0;
		}

		[[nodiscard]] bool Ready() const noexcept
		{
			return _captured.load(std::memory_order_acquire) != 0;
		}

		void Captured(std::uint64_t a_request) noexcept
		{
			_captured.store(a_request, std::memory_order_release);
		}

		void Invalidate() noexcept { _captured.store(0, std::memory_order_release); }

		void Reset() noexcept
		{
			_selected.store(false, std::memory_order_release);
			_requested.store(0, std::memory_order_release);
			Invalidate();
		}

	private:
		std::atomic_bool _selected{};
		std::atomic_uint64_t _requested{};
		std::atomic_uint64_t _captured{};
	};

	using FeatureDebugTextureProvider =
		FeatureDebugTexture (*)(const Feature&);

	struct FeatureDebugView
	{
		std::string_view id;
		std::string_view label;
		FeatureDebugViewKind kind = FeatureDebugViewKind::kTexturePreview;
		FeatureDebugTextureProvider textureProvider = nullptr;
	};

	struct FeatureDebugSelection
	{
		std::string_view feature;
		std::string_view view;
	};
}
