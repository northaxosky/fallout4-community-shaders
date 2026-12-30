#include "GrassLighting.h"

#include "Menu/Section.h"
#include "Menu/SettingsEdit.h"
#include "Render/EngineHeaps.h"
#include "Render/FeatureShaderBindings.h"
#include "Render/PrepassExtraTargets.h"
#include "Render/PrepassLane.h"
#include "Render/SharedData.h"
#include "Render/SharedDataLayout.h"
#include "Telemetry/Telemetry.h"

#include "RE/B/BSGraphics.h"
#include "RE/B/BSRenderPass.h"
#include "RE/B/BSTriShape.h"

#include <DirectXPackedVector.h>

#include <algorithm>
#include <cstddef>
#include <optional>

namespace cs::features
{
	namespace
	{
		using DirectX::PackedVector::HALF;
		using DirectX::PackedVector::XMConvertHalfToFloat;

		// Dimming starts a frame late, so a glance away must not restart it.
		constexpr std::uint32_t kGrassHoldFrames = 600;

		template <class T, class Decode>
		[[nodiscard]] float Top(const std::byte* a_vertices, std::uint32_t a_stride, std::uint32_t a_count, Decode a_decode) noexcept
		{
			float top = 0.0f;
			for (const auto* end = a_vertices + static_cast<std::size_t>(a_stride) * a_count; a_vertices != end; a_vertices += a_stride)
				top = std::max(top, a_decode(reinterpret_cast<const T*>(a_vertices)[2]));
			return top;
		}

		// Empty without the engine's own copy of the vertices.
		[[nodiscard]] std::optional<float> Top(RE::BSGraphics::TriShape& a_mesh, std::uint32_t a_count) noexcept
		{
			const auto& buffer = *a_mesh.vertexBuffer;
			if (!buffer.data || buffer.invalidCpuData)
				return std::nullopt;
			const auto* vertices = static_cast<const std::byte*>(buffer.data);
			auto& desc = a_mesh.vertexDesc;
			if (engine::HasHalfPosition(desc))
				return Top<HALF>(vertices, desc.GetSize(), a_count, [](HALF a_value) { return XMConvertHalfToFloat(a_value); });
			return Top<float>(vertices, desc.GetSize(), a_count, [](float a_value) { return a_value; });
		}
	}

	GrassLighting* GrassLighting::GetSingleton()
	{
		static GrassLighting instance;
		return &instance;
	}

	void GrassLighting::Load()
	{
		if (!engine::RegisterFeatureShaderBindings(*this)) {
			FailLoad("Grass Lighting shader contribution registration failed.");
			return;
		}
		if (!engine::RegisterPrepassGrassClassifier(*this, [](engine::PrepassDrawContext& a_draw) noexcept {
				auto* shape = a_draw.pass->geometry->IsTriShape();
				return shape ? GetSingleton()->GetCanopyHeight(*shape) : 0.0f;
			}))
			FailLoad("Grass Lighting prepass draw classifier installation failed.");
		if (!engine::RegisterPrepassAuxChannel(*this, engine::PrepassAuxChannel::kGrassClump, [this] { return IsEnabled() && _injectionsOperational.load(std::memory_order_acquire) && _settings.ClumpShading > 0.0f && _framesWithoutGrass < kGrassHoldFrames; }))
			FailLoad("Grass Lighting clump shading needs the prepass target.");
	}

	void GrassLighting::Prepass()
	{
		_meshes.store(static_cast<std::uint32_t>(_heights.size()), std::memory_order_relaxed);
		_framesWithoutGrass = _heights.empty() ? std::min(_framesWithoutGrass + 1, kGrassHoldFrames) : 0;
		_heights.clear();
		_unread.store(0, std::memory_order_relaxed);
	}

	float GrassLighting::GetCanopyHeight(RE::BSTriShape& a_shape)
	{
		auto* mesh = static_cast<RE::BSGraphics::TriShape*>(a_shape.rendererData);
		if (!mesh || !mesh->vertexBuffer)
			return 0.0f;
		const auto [found, added] = _heights.try_emplace(mesh->vertexBuffer);
		if (!added)
			return found->second;

		// GrassLighting::GetCanopyHeight: flat ground cover has no canopy.
		const auto& bound = a_shape.modelBound;
		float height = -std::max(bound.center.z + bound.fRadius, 1.0f);
		if (bound.center.z > 1.0f) {
			const auto top = Top(*mesh, a_shape.numVertices);
			if (!top)
				_unread.fetch_add(1, std::memory_order_relaxed);
			height = top ? std::max(*top, 1.0f) : 2.0f * bound.center.z;
		}
		return found->second = height;
	}

	void GrassLighting::CollectTelemetry(telemetry::Sink& a_sink) const
	{
		a_sink
			.Field("operational", _injectionsOperational.load(std::memory_order_relaxed))
			.Field("meshes", _meshes.load(std::memory_order_relaxed))
			.Field("meshes_without_vertices", _unread.load(std::memory_order_relaxed));
	}

	bool GrassLighting::ValidateInjectionPrerequisites(std::string& a_error)
	{
		return RequireSharedData(a_error, "b6 carries no grass lighting settings");
	}

	void GrassLighting::WriteSharedData(render::SharedFeatureDataCB& a_feature, render::FO4SharedDataCB&)
	{
		// The block's defaults leave the shader's result at stock.
		if (!_injectionsOperational.load(std::memory_order_acquire))
			return;
		a_feature.grassLightingSettings.BasicGrassBrightness = _settings.BasicGrassBrightness;
		a_feature.grassLightingSettings.CanopyOcclusion = _settings.CanopyOcclusion;
		a_feature.grassLightingSettings.ClumpShading = _settings.ClumpShading;
	}

	void GrassLighting::DrawSettings()
	{
		settings::SettingsEdit edit{ *this };
		const auto field = edit.Bind(_live);
		field(&Settings::CanopyOcclusion, { .format = "%.2f" });
		field(&Settings::ClumpShading, { .format = "%.2f" });
		field(&Settings::BasicGrassBrightness, { .format = "%.2f" });
	}

	namespace
	{
		AutoRegister<GrassLighting> _autoRegister;
	}
}
