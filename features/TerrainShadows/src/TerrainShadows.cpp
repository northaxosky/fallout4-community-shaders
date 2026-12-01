#include "TerrainShadows.h"
#include "Render/SharedDataLayout.h"
#include "Render/SubstrateSlots.h"

#include <DearModdingUI/Client.h>
#include <DirectXTex.h>
#include <d3d11.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstring>
#include <exception>
#include <format>
#include <numbers>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include <toml++/toml.hpp>

#include "Host/HostClient.h"
#include "Log.h"
#include "LogThrottle.h"
#include "Render/Annotation.h"
#include "Render/Engine.h"
#include "Render/FeatureShaderBindings.h"
#include "Render/RenderHooks.h"
#include "Render/RendererContext.h"
#include "Render/ShaderInjection.h"
#include "Render/SharedData.h"
#include "Render/SharedFeatureData.h"
#include "Telemetry/Telemetry.h"
#include "Utils/CSUtil.h"
#include "World/CelestialTransition.h"
#include "World/Sky.h"

namespace cs::features::terrain_shadows
{
	inline constexpr float kCellSize = 4096.0f;
	inline constexpr float kHeightQuantum = 8.0f;
	// xLODGen stores game Z as (sample - 32767) * 8.
	inline constexpr float kXLodGenMidpoint = 32767.0f;

	inline constexpr std::uint32_t kUpdateLength = 128;

	inline constexpr float kGameHourJumpThreshold = 0.25f;

	[[nodiscard]] inline std::string_view SourceName(HeightMapSource a_source) noexcept
	{
		return a_source == HeightMapSource::kXLodGen ? "xlodgen" : "custom";
	}

	[[nodiscard]] inline std::vector<std::string_view> SplitFields(
		std::string_view a_stem,
		char a_separator = '.')
	{
		std::vector<std::string_view> fields;
		std::size_t cursor = 0;
		while (true) {
			const auto next = a_stem.find(a_separator, cursor);
			if (next == std::string_view::npos) {
				fields.push_back(a_stem.substr(cursor));
				break;
			}
			fields.push_back(a_stem.substr(cursor, next - cursor));
			cursor = next + 1;
		}
		return fields;
	}

	[[nodiscard]] inline bool ParseInteger(
		std::string_view a_field,
		std::int32_t& a_value) noexcept
	{
		if (a_field.empty())
			return false;
		const auto* first = a_field.data();
		const auto* last = first + a_field.size();
		const auto result = std::from_chars(first, last, a_value);
		return result.ec == std::errc{} && result.ptr == last;
	}

	[[nodiscard]] inline bool IsMetadataConsistent(
		const HeightMapMetadata& a_metadata) noexcept
	{
		const bool finite =
			std::isfinite(a_metadata.pos0[0]) && std::isfinite(a_metadata.pos0[1]) && std::isfinite(a_metadata.pos0[2]) && std::isfinite(a_metadata.pos1[0]) && std::isfinite(a_metadata.pos1[1]) && std::isfinite(a_metadata.pos1[2]) && std::isfinite(a_metadata.zRange[0]) && std::isfinite(a_metadata.zRange[1]);
		return finite && !a_metadata.worldspace.empty() && a_metadata.pos1[0] > a_metadata.pos0[0] && a_metadata.pos0[1] > a_metadata.pos1[1] && a_metadata.pos1[2] > a_metadata.pos0[2] && a_metadata.zRange[1] > a_metadata.zRange[0];
	}

	[[nodiscard]] inline std::optional<HeightMapMetadata> ParseHeightMapStem(
		std::string_view a_stem,
		HeightMapSource a_source)
	{
		const auto fields = SplitFields(a_stem);
		const bool xlodgen = a_source == HeightMapSource::kXLodGen;
		if (fields.size() != (xlodgen ? 9u : 10u))
			return std::nullopt;
		if (xlodgen) {
			if (!cs::util::EqualsIgnoreCase(fields[1], "Terrain") || !cs::util::EqualsIgnoreCase(fields[2], "HeightMap")) {
				return std::nullopt;
			}
		} else if (!cs::util::EqualsIgnoreCase(fields[1], "HeightMap")) {
			return std::nullopt;
		}

		const std::size_t base = xlodgen ? 3u : 2u;
		std::int32_t west = 0;
		std::int32_t south = 0;
		std::int32_t east = 0;
		std::int32_t north = 0;
		// Current xLODGen filenames use W, S, E, N.
		if (!ParseInteger(fields[base], west) || !ParseInteger(fields[base + 1], south) || !ParseInteger(fields[base + 2], east) || !ParseInteger(fields[base + 3], north)) {
			return std::nullopt;
		}

		HeightMapMetadata metadata;
		metadata.worldspace = std::string(fields[0]);
		metadata.source = a_source;
		metadata.pos0[0] = static_cast<float>(west) * kCellSize;
		metadata.pos1[1] = static_cast<float>(south) * kCellSize;
		metadata.pos1[0] = static_cast<float>(east + 1) * kCellSize;
		metadata.pos0[1] = static_cast<float>(north + 1) * kCellSize;

		if (xlodgen) {
			std::int32_t minZ = 0;
			std::int32_t maxZ = 0;
			if (!ParseInteger(fields[7], minZ) || !ParseInteger(fields[8], maxZ))
				return std::nullopt;
			metadata.pos0[2] = -kXLodGenMidpoint * kHeightQuantum;
			metadata.pos1[2] = kXLodGenMidpoint * kHeightQuantum;
			metadata.zRange[0] = static_cast<float>(minZ) * kHeightQuantum;
			metadata.zRange[1] = static_cast<float>(maxZ) * kHeightQuantum;
		} else {
			std::int32_t zBlack = 0;
			std::int32_t zWhite = 0;
			std::int32_t minZ = 0;
			std::int32_t maxZ = 0;
			if (!ParseInteger(fields[6], zBlack) || !ParseInteger(fields[7], zWhite) || !ParseInteger(fields[8], minZ) || !ParseInteger(fields[9], maxZ)) {
				return std::nullopt;
			}
			metadata.pos0[2] = static_cast<float>(zBlack) * kHeightQuantum;
			metadata.pos1[2] = static_cast<float>(zWhite) * kHeightQuantum;
			metadata.zRange[0] = static_cast<float>(minZ) * kHeightQuantum;
			metadata.zRange[1] = static_cast<float>(maxZ) * kHeightQuantum;
		}

		if (!IsMetadataConsistent(metadata))
			return std::nullopt;
		return metadata;
	}

	struct VramCost
	{
		std::uint64_t heightBytes = 0;
		std::uint64_t shadowBytes = 0;
		std::uint64_t totalBytes = 0;
	};

	[[nodiscard]] inline VramCost ComputeVramCost(
		std::uint32_t a_width,
		std::uint32_t a_height) noexcept
	{
		const auto pixels =
			static_cast<std::uint64_t>(a_width) * static_cast<std::uint64_t>(a_height);
		VramCost cost;
		cost.heightBytes = pixels * 2u;
		cost.shadowBytes = pixels * 4u;
		cost.totalBytes = cost.heightBytes + cost.shadowBytes;
		return cost;
	}

	[[nodiscard]] inline double BytesToMiB(std::uint64_t a_bytes) noexcept
	{
		return static_cast<double>(a_bytes) / (1024.0 * 1024.0);
	}

	inline constexpr std::size_t kHeightHistogramBins = 65536;

	struct HeightPercentileRange
	{
		float p01 = 0.0f;
		float p99 = 0.0f;
	};

	[[nodiscard]] inline HeightPercentileRange ComputeHeightPercentileRange(
		const std::uint8_t* a_pixels,
		std::size_t a_rowPitch,
		std::uint32_t a_width,
		std::uint32_t a_height,
		float a_decodeMin,
		float a_decodeMax)
	{
		if (!a_pixels || a_width == 0 || a_height == 0 || a_rowPitch < static_cast<std::size_t>(a_width) * sizeof(std::uint16_t)) {
			return { a_decodeMin, a_decodeMax };
		}

		std::vector<std::uint32_t> bins(kHeightHistogramBins, 0u);
		std::uint64_t total = 0;
		for (std::uint32_t y = 0; y < a_height; ++y) {
			const auto* row = a_pixels + static_cast<std::size_t>(y) * a_rowPitch;
			for (std::uint32_t x = 0; x < a_width; ++x) {
				std::uint16_t sample = 0;
				std::memcpy(
					&sample,
					row + static_cast<std::size_t>(x) * sizeof(sample),
					sizeof(sample));
				++bins[sample];
				++total;
			}
		}
		if (total == 0)
			return { a_decodeMin, a_decodeMax };

		const auto decode = [&](std::size_t a_bin) noexcept {
			const float t = static_cast<float>(a_bin) / static_cast<float>(kHeightHistogramBins - 1);
			return a_decodeMin + (a_decodeMax - a_decodeMin) * t;
		};
		const auto findPercentile = [&](double a_fraction) noexcept {
			const auto rank = std::clamp<std::uint64_t>(
				static_cast<std::uint64_t>(
					std::ceil(static_cast<double>(total) * a_fraction)),
				1,
				total);
			std::uint64_t cumulative = 0;
			for (std::size_t bin = 0; bin < kHeightHistogramBins; ++bin) {
				cumulative += bins[bin];
				if (cumulative >= rank)
					return bin;
			}
			return kHeightHistogramBins - 1;
		};

		HeightPercentileRange range;
		range.p01 = decode(findPercentile(0.01));
		range.p99 = std::max(decode(findPercentile(0.99)), range.p01);
		return range;
	}

	[[nodiscard]] inline render::TerraOccSettings BuildFeatureBlock(
		const HeightMapMetadata& a_metadata,
		bool a_enabled,
		std::uint32_t a_width,
		std::uint32_t a_height,
		std::array<float, 2> a_lightDeltaZ) noexcept
	{
		render::TerraOccSettings block{};
		block.EnableTerrainShadow = a_enabled ? 1u : 0u;
		const std::array<float, 3> invScale{
			a_metadata.pos1[0] - a_metadata.pos0[0],
			a_metadata.pos1[1] - a_metadata.pos0[1],
			a_metadata.pos1[2] - a_metadata.pos0[2]
		};
		for (std::size_t axis = 0; axis < 3; ++axis)
			block.Scale[axis] = invScale[axis] != 0.0f ? 1.0f / invScale[axis] : 0.0f;
		block.Offset[0] = -a_metadata.pos0[0] * block.Scale[0] + 0.5f / static_cast<float>(a_width);
		block.Offset[1] = -a_metadata.pos0[1] * block.Scale[1] - 0.5f / static_cast<float>(a_height);
		std::ranges::copy(a_metadata.zRange, block.ZRange);
		block.ZBlur = -0.5f * (a_lightDeltaZ[0] + a_lightDeltaZ[1]) * (block.ZRange[1] - block.ZRange[0]);
		return block;
	}

	inline constexpr float kPi = 3.14159265358979323846f;
	inline constexpr float kShadowSofteningRadians = kPi / 180.0f;
	inline constexpr float kHalfPi = kPi / 2.0f;

	[[nodiscard]] inline DdaPlan BuildDdaPlan(
		const std::array<float, 3>& a_sunDirection,
		const HeightMapMetadata& a_metadata,
		std::uint32_t a_width,
		std::uint32_t a_height) noexcept
	{
		DdaPlan plan;
		if (a_width == 0 || a_height == 0 || !IsMetadataConsistent(a_metadata))
			return plan;
		if (!std::isfinite(a_sunDirection[0]) || !std::isfinite(a_sunDirection[1]) || !std::isfinite(a_sunDirection[2])) {
			return plan;
		}

		const float horizontalLength = std::sqrt(
			a_sunDirection[0] * a_sunDirection[0] + a_sunDirection[1] * a_sunDirection[1]);
		const std::array<float, 3> invScale{
			a_metadata.pos1[0] - a_metadata.pos0[0],
			a_metadata.pos1[1] - a_metadata.pos0[1],
			a_metadata.zRange[1] - a_metadata.zRange[0]
		};
		std::array<float, 2> pixelDir{
			a_sunDirection[0] / invScale[0] * static_cast<float>(a_width),
			a_sunDirection[1] / invScale[1] * static_cast<float>(a_height)
		};
		if (pixelDir[0] == 0.0f && pixelDir[1] == 0.0f)
			pixelDir = { 1.0f, 0.0f };

		const bool horizontalMajor =
			std::abs(pixelDir[0]) >= std::abs(pixelDir[1]);
		const float major = horizontalMajor ? pixelDir[0] : pixelDir[1];
		if (!(std::abs(major) > 0.0f))
			return plan;

		const float stepMult = 1.0f / std::abs(major);
		const std::uint32_t majorDimension = horizontalMajor ? a_width : a_height;
		plan.vertical = !horizontalMajor;
		plan.edgePxCoord = major > 0.0f ? 0u : majorDimension - 1u;
		plan.signDir = major > 0.0f ? 1 : -1;
		plan.maxUpdates = std::max(
			1u,
			(majorDimension + kUpdateLength - 1u) / kUpdateLength);
		plan.dispatchCount = horizontalMajor ? a_height : a_width;
		plan.majorDimension = majorDimension;
		plan.lightPxDir = { pixelDir[0] * stepMult, pixelDir[1] * stepMult };

		const float lightAngle = std::atan2(-a_sunDirection[2], horizontalLength);
		const float upperAngle = std::clamp(lightAngle - kShadowSofteningRadians, 0.0f, kHalfPi - 1e-2f);
		const float lowerAngle = std::clamp(lightAngle + kShadowSofteningRadians, 0.0f, kHalfPi - 1e-2f);
		const float stepX = plan.lightPxDir[0] * invScale[0] / static_cast<float>(a_width);
		const float stepY = plan.lightPxDir[1] * invScale[1] / static_cast<float>(a_height);
		const float deltaScale = -std::sqrt(stepX * stepX + stepY * stepY) / invScale[2];
		plan.lightDeltaZ = {
			deltaScale * std::tan(upperAngle),
			deltaScale * std::tan(lowerAngle)
		};
		if (!std::isfinite(plan.lightPxDir[0]) || !std::isfinite(plan.lightPxDir[1]) || !std::isfinite(plan.lightDeltaZ[0]) || !std::isfinite(plan.lightDeltaZ[1])) {
			return DdaPlan{};
		}
		plan.valid = true;
		return plan;
	}

	[[nodiscard]] inline std::uint32_t SliceStartCoord(
		const DdaPlan& a_plan,
		std::uint32_t a_updateIndex) noexcept
	{
		if (a_plan.majorDimension == 0)
			return 0;
		const auto start = static_cast<std::int64_t>(a_plan.edgePxCoord) + static_cast<std::int64_t>(a_plan.signDir) * static_cast<std::int64_t>(a_updateIndex) * static_cast<std::int64_t>(kUpdateLength);
		const auto clamped = std::clamp<std::int64_t>(
			start,
			0,
			static_cast<std::int64_t>(a_plan.majorDimension) - 1);
		return static_cast<std::uint32_t>(clamped);
	}

	[[nodiscard]] inline bool IsGameHourJump(
		float a_previous,
		float a_current,
		float a_threshold = kGameHourJumpThreshold) noexcept
	{
		if (!std::isfinite(a_previous) || !std::isfinite(a_current))
			return false;
		const float delta = a_current - a_previous;
		if (delta >= 0.0f)
			return delta > a_threshold;
		return (delta + 24.0f) > a_threshold;
	}

	[[nodiscard]] constexpr bool IsReadyForInjectionFreeze(
		const BootstrapReadiness& a_readiness) noexcept
	{
		return a_readiness.renderCallbacksInstalled && a_readiness.computeShaderReady && a_readiness.constantBufferReady;
	}

	[[nodiscard]] inline std::string MissingBootstrapPrerequisites(
		const BootstrapReadiness& a_readiness)
	{
		std::string missing;
		const auto append = [&missing](bool a_ready, std::string_view a_name) {
			if (a_ready)
				return;
			if (!missing.empty())
				missing += ", ";
			missing += a_name;
		};
		append(a_readiness.renderCallbacksInstalled, "render callbacks");
		append(a_readiness.computeShaderReady, "shadow update compute shader");
		append(a_readiness.constantBufferReady, "shadow update constant buffer");
		return missing;
	}
}

namespace cs::features
{
	namespace ts = cs::features::terrain_shadows;

	namespace
	{
		auto* L = cs::log::Get("cs.feature.terrainshadows");

		constexpr const wchar_t* kShadowUpdatePath =
			L"Data\\Shaders\\TerrainShadows\\ShadowUpdate.cs.hlsl";
		constexpr const wchar_t* kShadowStatisticsPath =
			L"Data\\Shaders\\TerrainShadows\\ShadowStatistics.cs.hlsl";
		constexpr const wchar_t* kXLodGenRoot = L"Data\\Textures\\Terrain";
		constexpr const wchar_t* kCustomRoot = L"Data\\Textures\\HeightMaps";

		constexpr std::uint32_t kMissingMapLogIntervalMs = 30000;
		constexpr std::uint32_t kShadowStatsGridSize = 256;

		class ScopedShadowHeightBindings
		{
		public:
			explicit ScopedShadowHeightBindings(ID3D11DeviceContext* a_context, bool a_saveFeatureBuffer = false) :
				_context(a_context), _saveFeatureBuffer(a_saveFeatureBuffer)
			{
				_context->PSGetShaderResources(cs::render::kTerrainShadowsHeightSlot.first, 1, _pixel.put());
				_context->CSGetShaderResources(cs::render::kTerrainShadowsHeightSlot.first, 1, _compute.put());
				ID3D11ShaderResourceView* nullSRV = nullptr;
				_context->PSSetShaderResources(cs::render::kTerrainShadowsHeightSlot.first, 1, &nullSRV);
				_context->CSSetShaderResources(cs::render::kTerrainShadowsHeightSlot.first, 1, &nullSRV);
				if (_saveFeatureBuffer)
					_context->CSGetConstantBuffers(6, 1, _featureBuffer.put());
			}
			~ScopedShadowHeightBindings()
			{
				ID3D11ShaderResourceView* pixel = _pixel.get();
				ID3D11ShaderResourceView* compute = _compute.get();
				_context->PSSetShaderResources(cs::render::kTerrainShadowsHeightSlot.first, 1, &pixel);
				_context->CSSetShaderResources(cs::render::kTerrainShadowsHeightSlot.first, 1, &compute);
				if (_saveFeatureBuffer) {
					ID3D11Buffer* buffer = _featureBuffer.get();
					_context->CSSetConstantBuffers(6, 1, &buffer);
				}
			}

		private:
			ID3D11DeviceContext* _context;
			bool _saveFeatureBuffer;
			winrt::com_ptr<ID3D11ShaderResourceView> _pixel, _compute;
			winrt::com_ptr<ID3D11Buffer> _featureBuffer;
		};

		constexpr std::array<FeatureDebugView, 2> kDebugViews{ { { "shadow_term",
																	 "Shadow term",
																	 FeatureDebugViewKind::kFullscreen },
			{ "heightmap",
				"Raw heightmap sample",
				FeatureDebugViewKind::kFullscreen } } };

		std::string_view DebugVisualizationName(
			TerrainShadows::DebugVisualization a_visualization) noexcept
		{
			switch (a_visualization) {
			case TerrainShadows::DebugVisualization::kShadowTerm:
				return "shadow_term";
			case TerrainShadows::DebugVisualization::kHeightmap:
				return "heightmap";
			default:
				return "off";
			}
		}

		ID3D11DeviceContext* GetImmediateContext() noexcept
		{
			auto* rendererData = RE::BSGraphics::GetRendererData();
			return rendererData ?
			           reinterpret_cast<ID3D11DeviceContext*>(rendererData->context) :
			           nullptr;
		}

		// Force light propagation downward.
		bool TryGetDescendingSunDirection(std::array<float, 3>& a_out) noexcept
		{
			float x = 0.0f;
			float y = 0.0f;
			float z = 0.0f;
			if (!cs::engine::TryGetSunDirectionWS(x, y, z))
				return false;
			if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z))
				return false;
			if (z > 0.0f) {
				x = -x;
				y = -y;
				z = -z;
			}
			a_out = { x, y, z };
			return true;
		}

		std::string DescribeMetadata(const ts::HeightMapMetadata& a_metadata)
		{
			return std::format(
				"extent=({:.0f},{:.0f})..({:.0f},{:.0f}) z_encode=({:.0f}..{:.0f}) z_range=({:.0f}..{:.0f})",
				a_metadata.pos0[0],
				a_metadata.pos0[1],
				a_metadata.pos1[0],
				a_metadata.pos1[1],
				a_metadata.pos0[2],
				a_metadata.pos1[2],
				a_metadata.zRange[0],
				a_metadata.zRange[1]);
		}
	}

	TerrainShadows* TerrainShadows::GetSingleton()
	{
		static TerrainShadows instance;
		return &instance;
	}

	std::span<const FeatureDebugView> TerrainShadows::GetDebugViews() const noexcept
	{
		return kDebugViews;
	}

	void TerrainShadows::OnEnabledChanged(bool a_enabled) noexcept
	{
		// The shadow field is stale after a disabled gap.
		if (a_enabled)
			cs::engine::RequestTimeJumpTransition();
	}

	void TerrainShadows::OnDataLoaded()
	{
		cs::engine::RegisterCelestialTransitionSources();
	}

	void TerrainShadows::Load()
	{
		if (!cs::engine::RegisterFeatureShaderBindings(*this)) {
			FailLoad("Terrain shadow shader contribution registration failed.");
			return;
		}

		if (!cs::engine::RegisterPostDeferredPrePass(
				*this,
				[] { TerrainShadows::GetSingleton()->OnPostDeferredPrePass(); TerrainShadows::GetSingleton()->Prepass(); },
				static_cast<cs::engine::HookPriority>(-200))) {
			FailLoad(
				"Terrain shadows update after the deferred prepass; registering that "
				"anchor failed");
			return;
		}
		_renderCallbacksReady.store(true, std::memory_order_release);
		_started.store(true, std::memory_order_release);

		L->info(
			"Terrain shadows installed: hooks=post_deferred_prepass+deferred_lights+"
			"deferred_composite, consumers=BSDFLight+BSDFComposite t{}/s{}+host debug, "
			"enabled={}, debug_views=shadow_term+heightmap.",
			cs::render::kTerrainShadowsHeightSlot.first,
			cs::render::kLinearClampSamplerSlot.first,
			IsEnabled());
	}

	terrain_shadows::BootstrapReadiness
	TerrainShadows::GetBootstrapReadiness() const noexcept
	{
		return {
			.renderCallbacksInstalled =
				_renderCallbacksReady.load(std::memory_order_acquire),
			.computeShaderReady = _computeShaderReady.load(std::memory_order_acquire),
			.constantBufferReady =
				_constantBufferReady.load(std::memory_order_acquire)
		};
	}

	void TerrainShadows::ConsiderHeightMapFile(
		const std::filesystem::path& a_path,
		ts::HeightMapSource a_source)
	{
		std::error_code ec;
		if (!std::filesystem::is_regular_file(a_path, ec) || ec)
			return;
		const auto extension = a_path.extension().string();
		if (!util::EqualsIgnoreCase(extension, ".dds"))
			return;

		const auto stem = a_path.stem().string();
		auto metadata = ts::ParseHeightMapStem(stem, a_source);
		if (!metadata) {
			L->debug("Ignoring '{}': not a usable heightmap name.", stem);
			return;
		}

		const auto key = metadata->worldspace;
		// Custom maps override xLODGen output.
		if (const auto existing = _heightMaps.find(key);
			existing != _heightMaps.end()) {
			if (existing->second.metadata.source == ts::HeightMapSource::kCustom && a_source == ts::HeightMapSource::kXLodGen) {
				return;
			}
			L->warn(
				"Worldspace '{}' has more than one {} heightmap; '{}' replaces '{}'.",
				key,
				ts::SourceName(a_source),
				a_path.filename().string(),
				existing->second.path.filename().string());
		}
		L->info(
			"Discovered {} heightmap for '{}': {} ({}).",
			ts::SourceName(a_source),
			key,
			a_path.filename().string(),
			DescribeMetadata(*metadata));
		_heightMaps[key] = HeightMapRecord{ std::move(*metadata), a_path };
	}

	void TerrainShadows::ScanHeightMapDirectory(
		const std::filesystem::path& a_directory,
		ts::HeightMapSource a_source,
		bool a_recurseOneLevel)
	{
		std::error_code ec;
		std::filesystem::directory_iterator iterator{ a_directory, ec };
		if (ec)
			return;
		for (const auto& entry : iterator) {
			const auto& path = entry.path();
			std::error_code entryEc;
			if (a_recurseOneLevel && std::filesystem::is_directory(path, entryEc) && !entryEc) {
				std::error_code innerEc;
				std::filesystem::directory_iterator inner{ path, innerEc };
				if (innerEc)
					continue;
				for (const auto& innerEntry : inner)
					ConsiderHeightMapFile(innerEntry.path(), a_source);
				continue;
			}
			if (!a_recurseOneLevel)
				ConsiderHeightMapFile(path, a_source);
		}
	}

	void TerrainShadows::DiscoverHeightMaps()
	{
		_heightMaps.clear();
		try {
			ScanHeightMapDirectory(
				kXLodGenRoot, ts::HeightMapSource::kXLodGen, true);
			ScanHeightMapDirectory(
				kCustomRoot, ts::HeightMapSource::kCustom, false);
		} catch (const std::exception& e) {
			L->error("Heightmap discovery failed: {}", e.what());
		} catch (...) {
			L->error("Heightmap discovery failed.");
		}
		_discoveredMaps.store(_heightMaps.size(), std::memory_order_relaxed);
		L->info("Heightmap discovery found {} worldspace map(s).", _heightMaps.size());
	}

	void TerrainShadows::OnD3D11Ready(IDXGIAdapter*, ID3D11Device* a_device)
	{
		if (!_started.load(std::memory_order_acquire) || !a_device)
			return;
		if (_resourceInitFailed)
			return;

		DiscoverHeightMaps();

		try {
			const auto bufferDesc =
				cs::buffer::ConstantBufferDesc<ShadowUpdateCB>();
			DX::ThrowIfFailed(a_device->CreateBuffer(
				&bufferDesc, nullptr, _shadowUpdateCB.put()));
			cs::render::annotation::SetName(
				_shadowUpdateCB.get(), "TerrainShadows/UpdateConstants.Buffer");
			_constantBufferReady.store(true, std::memory_order_release);
		} catch (const std::exception& e) {
			_resourceInitFailed = true;
			L->error("Terrain shadow bootstrap resources failed: {}", e.what());
			return;
		} catch (...) {
			_resourceInitFailed = true;
			L->error("Terrain shadow bootstrap resources failed.");
			return;
		}

		_shadowUpdateCS = cs::util::CompileComputeShader("TerrainShadows/Update.CS", kShadowUpdatePath);
		if (!_shadowUpdateCS) {
			_resourceInitFailed = true;
			L->error(
				"Terrain shadow update compute shader failed to compile; the feature "
				"cannot produce shadow heights.");
			return;
		}
		_computeShaderReady.store(true, std::memory_order_release);

		// Statistics are optional.
		try {
			const auto statsBufferDesc = []() {
				D3D11_BUFFER_DESC desc{};
				desc.ByteWidth = 32;
				desc.Usage = D3D11_USAGE_DEFAULT;
				desc.BindFlags = D3D11_BIND_UNORDERED_ACCESS;
				desc.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS;
				return desc;
			}();
			DX::ThrowIfFailed(a_device->CreateBuffer(
				&statsBufferDesc, nullptr, _shadowStatsBuffer.put()));
			cs::render::annotation::SetName(
				_shadowStatsBuffer.get(), "TerrainShadows/Statistics.Buffer");

			D3D11_UNORDERED_ACCESS_VIEW_DESC statsUavDesc{};
			statsUavDesc.Format = DXGI_FORMAT_R32_TYPELESS;
			statsUavDesc.ViewDimension = D3D11_UAV_DIMENSION_BUFFER;
			statsUavDesc.Buffer.NumElements = 8;
			statsUavDesc.Buffer.Flags = D3D11_BUFFER_UAV_FLAG_RAW;
			DX::ThrowIfFailed(a_device->CreateUnorderedAccessView(
				_shadowStatsBuffer.get(), &statsUavDesc, _shadowStatsUav.put()));
			cs::render::annotation::SetName(
				_shadowStatsUav.get(), "TerrainShadows/Statistics.UAV");

			const auto statsStagingDesc = []() {
				D3D11_BUFFER_DESC desc{};
				desc.ByteWidth = 32;
				desc.Usage = D3D11_USAGE_STAGING;
				desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
				return desc;
			}();
			DX::ThrowIfFailed(a_device->CreateBuffer(
				&statsStagingDesc, nullptr, _shadowStatsStaging.put()));
			cs::render::annotation::SetName(
				_shadowStatsStaging.get(), "TerrainShadows/StatisticsReadback.Buffer");

			const auto statsCBDesc =
				cs::buffer::ConstantBufferDesc<ShadowStatisticsCB>();
			DX::ThrowIfFailed(a_device->CreateBuffer(
				&statsCBDesc, nullptr, _shadowStatsCB.put()));
			const auto featureDesc = cs::buffer::ConstantBufferDesc<cs::render::SharedFeatureDataCB>();
			DX::ThrowIfFailed(a_device->CreateBuffer(&featureDesc, nullptr, _shadowStatsFeatureCB.put()));
			cs::render::annotation::SetName(
				_shadowStatsCB.get(), "TerrainShadows/StatisticsConstants.Buffer");

			_shadowStatsCS = cs::util::CompileComputeShader("TerrainShadows/Statistics.CS", kShadowStatisticsPath);
			if (!_shadowStatsCS) {
				L->warn(
					"Terrain shadow statistics compute shader failed to compile; "
					"telemetry will report no shadow field statistics.");
			}
		} catch (const std::exception& e) {
			L->warn("Terrain shadow statistics resources failed: {}", e.what());
		} catch (...) {
			L->warn("Terrain shadow statistics resources failed.");
		}
	}

	bool TerrainShadows::ValidateInjectionPrerequisites(std::string& a_error)
	{
		const auto readiness = GetBootstrapReadiness();
		if (!ts::IsReadyForInjectionFreeze(readiness)) {
			a_error = "terrain shadow bootstrap is incomplete (" + ts::MissingBootstrapPrerequisites(readiness) + ")";
			return false;
		}
		return RequireSharedData(a_error, "b5 and b6 carry no terrain shadow data");
	}

	std::string TerrainShadows::ResolveWorldspaceEditorId()
	{
		auto* tes = RE::TES::GetSingleton();
		auto* worldspace = tes ? tes->worldSpace : nullptr;
		// Heightmaps follow inherited land data.
		while (worldspace) {
			auto* parent = worldspace->GetParentWorld(
				RE::TESWorldSpace::PARENT_USE_FLAG::kLand);
			if (!parent || parent == worldspace)
				break;
			worldspace = parent;
		}
		if (!worldspace)
			return {};
		return std::string(std::string_view(worldspace->editorID));
	}

	bool TerrainShadows::PollGameHourJump()
	{
		auto* calendar = RE::Calendar::GetSingleton();
		auto* gameHour = calendar ? calendar->gameHour : nullptr;
		if (!gameHour)
			return false;
		const float current = gameHour->value;
		if (!std::isfinite(current))
			return false;
		if (!_gameHourSeeded) {
			_gameHourSeeded = true;
			_lastGameHour = current;
			return false;
		}
		const bool jumped = ts::IsGameHourJump(_lastGameHour, current);
		_lastGameHour = current;
		return jumped;
	}

	void TerrainShadows::ReleaseLiveResources(ID3D11DeviceContext* a_context)
	{
		_shadowResourcesReady.store(false, std::memory_order_release);
		_shadowPopulated.store(false, std::memory_order_release);
		_mapLoaded.store(false, std::memory_order_release);
		if (a_context) {
			ID3D11ShaderResourceView* nullSRV = nullptr;
			a_context->PSSetShaderResources(cs::render::kTerrainShadowsHeightSlot.first, 1, &nullSRV);
		}
		_shadowTexture.reset();
		_heightTexture.reset();
		_loadedWorldspace.clear();
		_loadedMetadata = {};
		_plan = {};
		_debugHeightRange = {};
		_shadowStatsPending = false;
		_shadowStatsLastDispatch = {};
		_shadowStatSamples.store(0, std::memory_order_relaxed);
		_shadowStatBelow99Pct.store(0.0, std::memory_order_relaxed);
		_shadowStatBelow95Pct.store(0.0, std::memory_order_relaxed);
		_shadowStatBelow75Pct.store(0.0, std::memory_order_relaxed);
		_shadowStatBelow50Pct.store(0.0, std::memory_order_relaxed);
		_shadowStatMean.store(0.0, std::memory_order_relaxed);
		_shadowStatMin.store(0.0, std::memory_order_relaxed);
		_shadowStatMax.store(0.0, std::memory_order_relaxed);
		_sunElevationDegrees.store(0.0, std::memory_order_relaxed);
		_shadowUpdateIndex = 0;
		_slicesSinceRebuild = 0;
		_allocatedBytes.store(0, std::memory_order_relaxed);
		_effectiveWidth.store(0, std::memory_order_relaxed);
		_effectiveHeight.store(0, std::memory_order_relaxed);
		_sourceWidth.store(0, std::memory_order_relaxed);
		_sourceHeight.store(0, std::memory_order_relaxed);
	}

	bool TerrainShadows::BuildHeightResources(
		ID3D11Device* a_device,
		ID3D11DeviceContext* a_context,
		const HeightMapRecord& a_record,
		std::string& a_error)
	{
		a_error.clear();
		DirectX::ScratchImage loaded;
		DirectX::TexMetadata metadata{};
		// Expanding L16 converts it to four-channel R16G16B16A16.
		const auto loadResult = DirectX::LoadFromDDSFile(
			a_record.path.c_str(),
			DirectX::DDS_FLAGS_NONE,
			&metadata,
			loaded);
		if (FAILED(loadResult)) {
			a_error = std::format(
				"DirectXTex could not read the DDS (HRESULT 0x{:08X})",
				static_cast<std::uint32_t>(loadResult));
			return false;
		}
		if (metadata.dimension != DirectX::TEX_DIMENSION_TEXTURE2D || metadata.arraySize != 1 || metadata.depth != 1) {
			a_error = "the DDS is not a single 2D image";
			return false;
		}
		if (metadata.width == 0 || metadata.height == 0 || metadata.width > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION || metadata.height > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION) {
			a_error = "the DDS extent is outside the D3D11 texture limits";
			return false;
		}

		const auto sourceWidth = static_cast<std::uint32_t>(metadata.width);
		const auto sourceHeight = static_cast<std::uint32_t>(metadata.height);
		const auto effectiveWidth = sourceWidth;
		const auto effectiveHeight = sourceHeight;

		const auto* mip0 = loaded.GetImage(0, 0, 0);
		if (!mip0) {
			a_error = "the DDS carries no base image";
			return false;
		}
		const auto percentileRange = metadata.format == DXGI_FORMAT_R16_UNORM ?
		                                 ts::ComputeHeightPercentileRange(
											 mip0->pixels, mip0->rowPitch,
											 effectiveWidth, effectiveHeight,
											 a_record.metadata.pos0[2], a_record.metadata.pos1[2]) :
		                                 ts::HeightPercentileRange{ a_record.metadata.pos0[2], a_record.metadata.pos1[2] };

		winrt::com_ptr<ID3D11Resource> resource;
		const auto createResult = DirectX::CreateTexture(
			a_device, loaded.GetImages(), loaded.GetImageCount(), metadata, resource.put());
		if (FAILED(createResult)) {
			a_error = std::format(
				"the heightmap texture could not be created (HRESULT 0x{:08X})",
				static_cast<std::uint32_t>(createResult));
			return false;
		}
		cs::render::annotation::SetName(
			resource.get(), "TerrainShadows/HeightMap.Texture");
		winrt::com_ptr<ID3D11Texture2D> heightTexture;
		{
			ID3D11Texture2D* raw = nullptr;
			if (FAILED(resource->QueryInterface(
					__uuidof(ID3D11Texture2D),
					reinterpret_cast<void**>(&raw)))) {
				a_error = "the heightmap resource is not a 2D texture";
				return false;
			}
			heightTexture.attach(raw);
		}

		ReleaseLiveResources(a_context);

		auto height = std::make_unique<cs::buffer::Texture2D>(heightTexture.detach());
		D3D11_SHADER_RESOURCE_VIEW_DESC heightSrv{};
		heightSrv.Format = height->desc.Format;
		heightSrv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
		heightSrv.Texture2D.MostDetailedMip = 0;
		heightSrv.Texture2D.MipLevels = 1;
		height->CreateSRV(heightSrv);
		height->SetName(
			"TerrainShadows/HeightMap.Texture",
			"TerrainShadows/HeightMap.SRV");

		D3D11_TEXTURE2D_DESC shadowDesc{};
		shadowDesc.Width = effectiveWidth;
		shadowDesc.Height = effectiveHeight;
		shadowDesc.MipLevels = 1;
		shadowDesc.ArraySize = 1;
		shadowDesc.Format = DXGI_FORMAT_R16G16_UNORM;
		shadowDesc.SampleDesc.Count = 1;
		shadowDesc.Usage = D3D11_USAGE_DEFAULT;
		shadowDesc.BindFlags =
			D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
		auto shadow = std::make_unique<cs::buffer::Texture2D>(shadowDesc);
		D3D11_SHADER_RESOURCE_VIEW_DESC shadowSrv{};
		shadowSrv.Format = shadowDesc.Format;
		shadowSrv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
		shadowSrv.Texture2D.MostDetailedMip = 0;
		shadowSrv.Texture2D.MipLevels = 1;
		shadow->CreateSRV(shadowSrv);
		D3D11_UNORDERED_ACCESS_VIEW_DESC shadowUav{};
		shadowUav.Format = shadowDesc.Format;
		shadowUav.ViewDimension = D3D11_UAV_DIMENSION_TEXTURE2D;
		shadowUav.Texture2D.MipSlice = 0;
		shadow->CreateUAV(shadowUav);
		shadow->SetName(
			"TerrainShadows/ShadowField.Texture",
			"TerrainShadows/ShadowField.SRV",
			"TerrainShadows/ShadowField.UAV");
		// D3D leaves UAV contents undefined.
		if (a_context && shadow->uav) {
			cs::render::annotation::ScopedEvent annotationScope(
				"TerrainShadows::ClearShadowField");
			const float clear[4]{ 0.0f, 0.0f, 0.0f, 0.0f };
			a_context->ClearUnorderedAccessViewFloat(shadow->uav.get(), clear);
		}

		_heightTexture = std::move(height);
		_shadowTexture = std::move(shadow);
		_loadedMetadata = a_record.metadata;
		_loadedWorldspace = a_record.metadata.worldspace;
		_shadowUpdateIndex = 0;
		_slicesSinceRebuild = 0;
		_pendingFullRefresh = true;
		_plan = {};
		_debugHeightRange = { percentileRange.p01, percentileRange.p99 };

		auto cost = ts::ComputeVramCost(effectiveWidth, effectiveHeight);
		cost.heightBytes = 0;
		for (std::size_t index = 0; index < loaded.GetImageCount(); ++index)
			cost.heightBytes += loaded.GetImages()[index].slicePitch;
		cost.totalBytes = cost.heightBytes + cost.shadowBytes;
		_sourceWidth.store(sourceWidth, std::memory_order_relaxed);
		_sourceHeight.store(sourceHeight, std::memory_order_relaxed);
		_effectiveWidth.store(effectiveWidth, std::memory_order_relaxed);
		_effectiveHeight.store(effectiveHeight, std::memory_order_relaxed);
		_allocatedBytes.store(cost.totalBytes, std::memory_order_relaxed);
		_mapLoaded.store(true, std::memory_order_release);
		_shadowResourcesReady.store(true, std::memory_order_release);

		L->info(
			"Loaded {} heightmap for '{}': source={}x{}, effective={}x{}, "
			"height={:.2f} MiB, "
			"shadow={:.2f} MiB, total={:.2f} MiB.",
			ts::SourceName(a_record.metadata.source),
			a_record.metadata.worldspace,
			sourceWidth,
			sourceHeight,
			effectiveWidth,
			effectiveHeight,
			ts::BytesToMiB(cost.heightBytes),
			ts::BytesToMiB(cost.shadowBytes),
			ts::BytesToMiB(cost.totalBytes));
		return true;
	}

	void TerrainShadows::EnsureLiveResources(ID3D11DeviceContext* a_context)
	{
		const auto worldspace = ResolveWorldspaceEditorId();
		if (worldspace.empty()) {
			_mapLoaded.store(false, std::memory_order_release);
			PublishStatus({}, "no exterior worldspace");
			return;
		}

		if (_shadowResourcesReady.load(std::memory_order_acquire) && _loadedWorldspace == worldspace) {
			_mapLoaded.store(true, std::memory_order_release);
			PublishStatus(worldspace, "loaded");
			return;
		}

		const auto record = _heightMaps.find(worldspace);
		if (record == _heightMaps.end()) {
			PublishStatus(worldspace, "no heightmap for this worldspace");
			if (_missingMapWorldspace != worldspace) {
				_missingMapWorldspace = worldspace;
				L->info(
					"No terrain heightmap for worldspace '{}'; terrain shadows publish identity.",
					worldspace);
			}
			_mapLoaded.store(false, std::memory_order_release);
			return;
		}

		auto* device = cs::util::GetD3DDevice();
		if (!device) {
			PublishStatus(worldspace, "no D3D11 device");
			return;
		}
		// Do not retry the same failed DDS every frame.
		if (_failedWorldspace == worldspace) {
			PublishStatus(worldspace, _failedDetail, StatusSeverity::kFailure);
			return;
		}

		std::string error;
		bool built = false;
		try {
			built = BuildHeightResources(
				device, a_context, record->second, error);
		} catch (const std::exception& e) {
			error = e.what();
		} catch (...) {
			error = "unknown D3D failure";
		}
		if (!built) {
			_failedWorldspace = worldspace;
			_failedDetail = std::format(
				"'{}' failed: {}",
				record->second.path.filename().string(),
				error);
			PublishStatus(worldspace, _failedDetail, StatusSeverity::kFailure);
			CS_LOG_EVERY_MS(
				L,
				kMissingMapLogIntervalMs,
				spdlog::level::err,
				"Terrain heightmap {} for worldspace '{}'; terrain shadows are inactive there.",
				_failedDetail,
				worldspace);
			_mapLoaded.store(false, std::memory_order_release);
			return;
		}
		_failedWorldspace.clear();
		_failedDetail.clear();
		PublishStatus(worldspace, "loaded");
	}

	bool TerrainShadows::UpdateShadow(
		ID3D11DeviceContext* a_context,
		bool a_refreshImmediately)
	{
		if (!a_context || !_shadowResourcesReady.load(std::memory_order_acquire) || !_heightTexture || !_shadowTexture || !_heightTexture->srv || !_shadowTexture->uav || !_shadowUpdateCS || !_shadowUpdateCB) {
			return false;
		}

		std::array<float, 3> sunDirection{};
		if (!TryGetDescendingSunDirection(sunDirection))
			return false;

		const auto width = _heightTexture->desc.Width;
		const auto height = _heightTexture->desc.Height;
		if (a_refreshImmediately)
			_shadowUpdateIndex = 0;
		// Keep the sweep direction stable across a cycle.
		if (_shadowUpdateIndex == 0 || !_plan.valid)
			_plan = ts::BuildDdaPlan(sunDirection, _loadedMetadata, width, height);
		if (!_plan.valid)
			return false;
		const float horizontalLength = std::sqrt(
			sunDirection[0] * sunDirection[0] + sunDirection[1] * sunDirection[1]);
		_sunElevationDegrees.store(
			std::atan2(-sunDirection[2], horizontalLength) * (180.0 / std::numbers::pi),
			std::memory_order_relaxed);
		if (_plan.dispatchCount == 0 || _plan.dispatchCount > D3D11_CS_DISPATCH_MAX_THREAD_GROUPS_PER_DIMENSION) {
			CS_LOG_EVERY_MS(
				L,
				kMissingMapLogIntervalMs,
				spdlog::level::err,
				"Terrain shadow dispatch width {} exceeds the D3D11 limit; skipping updates.",
				_plan.dispatchCount);
			return false;
		}

		ShadowUpdateCB data{};
		data.LightPxDir[0] = _plan.lightPxDir[0];
		data.LightPxDir[1] = _plan.lightPxDir[1];
		data.LightDeltaZ[0] = _plan.lightDeltaZ[0];
		data.LightDeltaZ[1] = _plan.lightDeltaZ[1];
		data.PxSize[0] = 1.0f / static_cast<float>(width);
		data.PxSize[1] = 1.0f / static_cast<float>(height);
		data.BlendWeight = a_refreshImmediately ? 1.0f : 0.5f;
		data.PosRange[0] = _loadedMetadata.pos0[2];
		data.PosRange[1] = _loadedMetadata.pos1[2];
		data.ZRange[0] = _loadedMetadata.zRange[0];
		data.ZRange[1] = _loadedMetadata.zRange[1];

		const std::uint32_t updateCount =
			a_refreshImmediately ? _plan.maxUpdates : 1u;
		cs::render::annotation::ScopedEvent annotationScope(
			"TerrainShadows::Update");
		const ScopedShadowHeightBindings shadowBindings(a_context);
		cs::engine::ComputeOMScope scope(a_context, 1, 0, 1, 1);
		ID3D11ShaderResourceView* srvs[1] = { _heightTexture->srv.get() };
		ID3D11UnorderedAccessView* uavs[1] = { _shadowTexture->uav.get() };
		ID3D11Buffer* buffers[1] = { _shadowUpdateCB.get() };
		a_context->CSSetShaderResources(0, 1, srvs);
		a_context->CSSetUnorderedAccessViews(0, 1, uavs, nullptr);
		a_context->CSSetConstantBuffers(0, 1, buffers);
		a_context->CSSetShader(_shadowUpdateCS.get(), nullptr, 0);

		for (std::uint32_t update = 0; update < updateCount; ++update) {
			data.StartPxCoord = ts::SliceStartCoord(_plan, _shadowUpdateIndex);
			if (FAILED(engine::WriteDiscard(a_context, _shadowUpdateCB.get(), data))) {
				CS_LOG_EVERY_MS(
					L,
					kMissingMapLogIntervalMs,
					spdlog::level::err,
					"Terrain shadow constant-buffer map failed; skipping this slice.");
				return false;
			}
			a_context->Dispatch(_plan.dispatchCount, 1, 1);
			_shadowUpdateIndex = (_shadowUpdateIndex + 1) % _plan.maxUpdates;
			if (_slicesSinceRebuild < _plan.maxUpdates)
				++_slicesSinceRebuild;
			_dispatches.fetch_add(1, std::memory_order_relaxed);
		}

		_updates.fetch_add(1, std::memory_order_relaxed);
		if (a_refreshImmediately)
			_fullRefreshes.fetch_add(1, std::memory_order_relaxed);
		if (_slicesSinceRebuild >= _plan.maxUpdates)
			_shadowPopulated.store(true, std::memory_order_release);
		return true;
	}

	void TerrainShadows::UpdateShadowStatistics(ID3D11DeviceContext* a_context)
	{
		if (!a_context || !_shadowStatsCS || !_shadowStatsBuffer || !_shadowStatsUav || !_shadowStatsStaging || !_shadowStatsCB || !_shadowStatsFeatureCB) {
			return;
		}

		if (_shadowStatsPending) {
			cs::render::annotation::ScopedEvent annotationScope(
				"TerrainShadows::StatisticsReadback");
			D3D11_MAPPED_SUBRESOURCE mapped{};
			const HRESULT hr = a_context->Map(
				_shadowStatsStaging.get(),
				0,
				D3D11_MAP_READ,
				D3D11_MAP_FLAG_DO_NOT_WAIT,
				&mapped);
			if (hr == S_OK) {
				std::array<std::uint32_t, 8> counters{};
				std::memcpy(counters.data(), mapped.pData, sizeof(counters));
				a_context->Unmap(_shadowStatsStaging.get(), 0);
				_shadowStatsPending = false;

				const auto samples = counters[0];
				_shadowStatSamples.store(samples, std::memory_order_relaxed);
				if (samples != 0) {
					const auto sampleCount = static_cast<double>(samples);
					_shadowStatBelow99Pct.store(
						100.0 * static_cast<double>(counters[1]) / sampleCount,
						std::memory_order_relaxed);
					_shadowStatBelow95Pct.store(
						100.0 * static_cast<double>(counters[2]) / sampleCount,
						std::memory_order_relaxed);
					_shadowStatBelow75Pct.store(
						100.0 * static_cast<double>(counters[3]) / sampleCount,
						std::memory_order_relaxed);
					_shadowStatBelow50Pct.store(
						100.0 * static_cast<double>(counters[4]) / sampleCount,
						std::memory_order_relaxed);
					_shadowStatMean.store(
						static_cast<double>(counters[5]) / (65535.0 * sampleCount),
						std::memory_order_relaxed);
					_shadowStatMin.store(
						static_cast<double>(counters[6]) / 65535.0,
						std::memory_order_relaxed);
					_shadowStatMax.store(
						static_cast<double>(counters[7]) / 65535.0,
						std::memory_order_relaxed);
				}
			} else if (hr != DXGI_ERROR_WAS_STILL_DRAWING) {
				_shadowStatsPending = false;
				CS_LOG_EVERY_MS(
					L,
					2000,
					spdlog::level::warn,
					"Terrain shadow statistics readback failed: HRESULT 0x{:08X}.",
					static_cast<std::uint32_t>(hr));
			}
			return;
		}

		if (!cs::telemetry::pump::Enabled() || !IsShadowFieldReady() || !_heightTexture || !_heightTexture->srv) {
			return;
		}
		const auto interval = std::chrono::seconds(
			std::max<std::uint32_t>(1, cs::telemetry::pump::IntervalSeconds()));
		const auto now = std::chrono::steady_clock::now();
		if (now - _shadowStatsLastDispatch < interval)
			return;
		_shadowStatsLastDispatch = now;

		ShadowStatisticsCB cbData{};
		cbData.PosRange[0] = _loadedMetadata.pos0[2];
		cbData.PosRange[1] = _loadedMetadata.pos1[2];
		cbData.ZRange[0] = _loadedMetadata.zRange[0];
		cbData.ZRange[1] = _loadedMetadata.zRange[1];
		if (FAILED(engine::WriteDiscard(a_context, _shadowStatsCB.get(), cbData)))
			return;
		cs::render::SharedFeatureDataCB feature{};
		feature.terraOccSettings = BuildActiveFeatureBlock();
		if (FAILED(engine::WriteDiscard(a_context, _shadowStatsFeatureCB.get(), feature)))
			return;

		const std::array<std::uint32_t, 8> initialStats{
			0, 0, 0, 0, 0, 0, 65535, 0
		};
		a_context->UpdateSubresource(
			_shadowStatsBuffer.get(), 0, nullptr, initialStats.data(), 0, 0);

		{
			cs::render::annotation::ScopedEvent annotationScope(
				"TerrainShadows::Statistics");
			const ScopedShadowHeightBindings shadowBindings(a_context, true);
			cs::ComputeScope scope(a_context, 1, 1, 1, 1);
			ID3D11ShaderResourceView* height = _heightTexture->srv.get();
			ID3D11ShaderResourceView* shadow = _shadowTexture->srv.get();
			ID3D11UnorderedAccessView* uavs[1] = { _shadowStatsUav.get() };
			ID3D11Buffer* buffers[1] = { _shadowStatsCB.get() };
			a_context->CSSetShaderResources(0, 1, &height);
			a_context->CSSetShaderResources(cs::render::kTerrainShadowsHeightSlot.first, 1, &shadow);
			ID3D11SamplerState* sampler = cs::render::GetLinearClampSampler();
			a_context->CSSetSamplers(0, 1, &sampler);
			ID3D11Buffer* featureBuffer = _shadowStatsFeatureCB.get();
			a_context->CSSetConstantBuffers(6, 1, &featureBuffer);
			a_context->CSSetUnorderedAccessViews(0, 1, uavs, nullptr);
			a_context->CSSetConstantBuffers(0, 1, buffers);
			a_context->CSSetShader(_shadowStatsCS.get(), nullptr, 0);
			a_context->Dispatch(
				kShadowStatsGridSize / 16, kShadowStatsGridSize / 16, 1);
		}

		{
			cs::render::annotation::ScopedEvent annotationScope(
				"TerrainShadows::CopyStatisticsReadback");
			a_context->CopyResource(
				_shadowStatsStaging.get(), _shadowStatsBuffer.get());
		}
		_shadowStatsPending = true;
	}

	void TerrainShadows::OnPostDeferredPrePass()
	{
		if (!_started.load(std::memory_order_acquire))
			return;
		auto* context = GetImmediateContext();
		if (!context)
			return;
		_prepassRuns.fetch_add(1, std::memory_order_relaxed);

		if (PollGameHourJump())
			cs::engine::RequestTimeJumpTransition();
		const auto requestedRefresh = cs::engine::GetCompletedCelestialTransitionGeneration();
		const bool timeJump = requestedRefresh != _handledRefreshGeneration;
		EnsureLiveResources(context);

		const bool enabled = IsEnabled() && _injectionsOperational.load(std::memory_order_acquire);
		if (enabled && _mapLoaded.load(std::memory_order_acquire) && _shadowResourcesReady.load(std::memory_order_acquire)) {
			const bool refresh = _pendingFullRefresh || timeJump;
			if (UpdateShadow(context, refresh)) {
				_pendingFullRefresh = false;
				_handledRefreshGeneration = requestedRefresh;
			} else
				_pendingFullRefresh = _pendingFullRefresh || refresh;
		} else if (timeJump) {
			_pendingFullRefresh = true;
		}
		UpdateShadowStatistics(context);
	}

	void TerrainShadows::Prepass()
	{
		if (auto* context = GetImmediateContext()) {
			auto* srv = GetShadowHeightSRV();
			cs::engine::BindFrameShaderResources(context, cs::engine::ShaderStage::kPixel, cs::render::kTerrainShadowsHeightSlot.first, 1, &srv);
		}
	}

	FullscreenDebugData TerrainShadows::GetFullscreenDebugData() const noexcept
	{
		const auto visualization =
			Visualization();
		const bool heightmap =
			visualization == DebugVisualization::kHeightmap;
		if (!_injectionsOperational.load(std::memory_order_acquire) || !IsEnabled() || !_mapLoaded.load(std::memory_order_acquire) || !_shadowResourcesReady.load(std::memory_order_acquire) || (!heightmap && !_shadowPopulated.load(std::memory_order_acquire)) || (heightmap ? (!_heightTexture || !_heightTexture->srv) : (!_shadowTexture || !_shadowTexture->srv))) {
			return {};
		}
		return { .owner = FullscreenDebugOwner::TerrainShadows,
			.mode = static_cast<std::uint32_t>(visualization),
			.params = { _loadedMetadata.pos0[2], _loadedMetadata.pos1[2], _debugHeightRange[0], _debugHeightRange[1] },
			.texture = heightmap ? _heightTexture->srv.get() : nullptr };
	}

	bool TerrainShadows::IsShadowFieldReady() const noexcept
	{
		return IsEnabled() &&
		       _injectionsOperational.load(std::memory_order_acquire) &&
		       _mapLoaded.load(std::memory_order_acquire) &&
		       _shadowResourcesReady.load(std::memory_order_acquire) &&
		       _shadowPopulated.load(std::memory_order_acquire) &&
		       _heightTexture && _shadowTexture && _shadowTexture->srv;
	}

	render::TerraOccSettings TerrainShadows::BuildActiveFeatureBlock() const noexcept
	{
		return ts::BuildFeatureBlock(
			_loadedMetadata, true, _heightTexture->desc.Width, _heightTexture->desc.Height, _plan.lightDeltaZ);
	}

	void TerrainShadows::WriteSharedData(render::SharedFeatureDataCB& a_feature, render::FO4SharedDataCB&)
	{
		if (IsShadowFieldReady())
			a_feature.terraOccSettings = BuildActiveFeatureBlock();
	}

	ID3D11ShaderResourceView* TerrainShadows::GetShadowHeightSRV() const
	{
		// FO4: volumetric scattering consumes the same validated terrain field as materials.
		return IsShadowFieldReady() ? _shadowTexture->srv.get() : nullptr;
	}

	void TerrainShadows::PublishStatus(
		const std::string& a_worldspace,
		std::string_view a_detail,
		StatusSeverity a_severity)
	{
		const std::lock_guard<std::mutex> guard(_statusMutex);
		if (_statusWorldspace != a_worldspace)
			_statusWorldspace = a_worldspace;
		if (_statusDetail != a_detail)
			_statusDetail.assign(a_detail);
		_statusFailed = a_severity == StatusSeverity::kFailure;
	}

	void TerrainShadows::CollectTelemetry(cs::telemetry::Sink& a_sink) const
	{
		std::string worldspace;
		std::string detail;
		bool failed = false;
		{
			const std::lock_guard<std::mutex> guard(_statusMutex);
			worldspace = _statusWorldspace;
			detail = _statusDetail;
			failed = _statusFailed;
		}
		a_sink
			.Field("operational", _injectionsOperational.load(std::memory_order_relaxed))
			.Field("worldspace", worldspace.empty() ? "none" : worldspace)
			.Field("status", detail.empty() ? "unknown" : detail)
			.Field("map_load_failed", failed)
			.Field("map_loaded", _mapLoaded.load(std::memory_order_relaxed))
			.Field("shadow_populated", _shadowPopulated.load(std::memory_order_relaxed))
			.Field(
				"discovered_maps",
				static_cast<std::int64_t>(
					_discoveredMaps.load(std::memory_order_relaxed)))
			.Dimensions(
				"source",
				_sourceWidth.load(std::memory_order_relaxed),
				_sourceHeight.load(std::memory_order_relaxed))
			.Dimensions(
				"effective",
				_effectiveWidth.load(std::memory_order_relaxed),
				_effectiveHeight.load(std::memory_order_relaxed))
			.Field(
				"allocated_mib",
				ts::BytesToMiB(_allocatedBytes.load(std::memory_order_relaxed)))
			.Field(
				"prepass_runs",
				static_cast<std::int64_t>(
					_prepassRuns.load(std::memory_order_relaxed)))
			.Field(
				"dispatches",
				static_cast<std::int64_t>(_dispatches.load(std::memory_order_relaxed)))
			.Field(
				"updates",
				static_cast<std::int64_t>(_updates.load(std::memory_order_relaxed)))
			.Field(
				"full_refreshes",
				static_cast<std::int64_t>(
					_fullRefreshes.load(std::memory_order_relaxed)))
			.Field(
				"debug_visualization",
				DebugVisualizationName(
					Visualization()))
			.Field(
				"debug_depth_missing",
				static_cast<std::int64_t>(
					_debugDepthMissing.load(std::memory_order_relaxed)))
			.Field(
				"shadow_samples",
				static_cast<std::int64_t>(
					_shadowStatSamples.load(std::memory_order_relaxed)))
			.Field(
				"shadow_below_99_pct",
				_shadowStatBelow99Pct.load(std::memory_order_relaxed))
			.Field(
				"shadow_below_95_pct",
				_shadowStatBelow95Pct.load(std::memory_order_relaxed))
			.Field(
				"shadow_below_75_pct",
				_shadowStatBelow75Pct.load(std::memory_order_relaxed))
			.Field(
				"shadow_below_50_pct",
				_shadowStatBelow50Pct.load(std::memory_order_relaxed))
			.Field(
				"shadow_mean",
				_shadowStatMean.load(std::memory_order_relaxed))
			.Field(
				"shadow_min",
				_shadowStatMin.load(std::memory_order_relaxed))
			.Field(
				"shadow_max",
				_shadowStatMax.load(std::memory_order_relaxed))
			.Field(
				"sun_elevation_deg",
				_sunElevationDegrees.load(std::memory_order_relaxed));
	}

	void TerrainShadows::DrawSettings()
	{
		std::string worldspace;
		std::string detail;
		bool failed = false;
		{
			const std::lock_guard<std::mutex> guard(_statusMutex);
			worldspace = _statusWorldspace;
			detail = _statusDetail;
			failed = _statusFailed;
		}
		if (failed) {
			auto& client = host::HostClient::Get().Client();
			const auto warning = std::format(
				"Warning: Heightmap unavailable for '{}': {}. Terrain shadows "
				"are doing nothing; regenerate "
				"the map.",
				worldspace.empty() ? "none" : worldspace,
				detail.empty() ? "unknown failure" : detail);
			if (!dmui::DrawStyledText(
					client,
					warning,
					{ .tone = dmui::TextTone::kWarning,
						.wrapped = true })) {
				L->warn(
					"DearModdingUI draw terrain warning failed: {}",
					DMUI_ResultToString(client.LastResult()));
			}
		}
	}

	namespace
	{
		cs::AutoRegister<TerrainShadows> _autoRegister;
	}
}
