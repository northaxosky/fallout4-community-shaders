#include "RainPass.h"

#include "PCH.h"
#include "Render/Engine.h"
#include "Render/FrameState.h"
#include "Render/RuntimeCallback.h"
#include "Render/ShaderObservers.h"

#include "RE/B/BSEffectShaderProperty.h"
#include "RE/B/BSGeometry.h"
#include "RE/B/BSParticleShaderCubeEmitter.h"
#include "RE/B/BSRenderPass.h"
#include "RE/B/BSShaderManager.h"
#include "RE/P/Precipitation.h"
#include "RE/S/Sky.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <utility>

namespace cs::features::rain_pass
{
	namespace
	{
		Feature* g_owner = nullptr;
		AfterRain g_afterRain = nullptr;
		std::uint32_t g_engineFrame = 0;
		DWORD g_renderThread = 0;
		std::uint32_t g_draws = 0;
		std::uint32_t g_expectedDraws = 0;

		std::uint32_t CountDraws(const RE::BSGeometry* a_geometry)
		{
			const auto* emitter = a_geometry && !a_geometry->GetAppCulled() ? GetRainEmitter(a_geometry) : nullptr;
			if (!emitter)
				return 0;
			constexpr auto kMaxDraws = static_cast<float>(RE::BSParticleShaderCubeEmitter::kMaxPasses);
			return static_cast<std::uint32_t>(std::ceil(std::clamp(emitter->density, 0.0f, kMaxDraws)));
		}

		void ObserveRain(const RE::BSGeometry* a_geometry)
		{
			const auto* sky = RE::Sky::GetSingleton();
			const auto* precipitation = sky ? sky->precip : nullptr;
			if (!precipitation || !a_geometry)
				return;
			const auto* current = precipitation->precipParticleGeometry.get();
			const auto* previous = precipitation->prevPrecipParticleGeometry.get();
			if (a_geometry != current && a_geometry != previous)
				return;
			const auto* emitter = GetRainEmitter(a_geometry);
			auto* context = engine::GetImmediateContext();
			if (!emitter || !context)
				return;
			// The weather it changes from still rains in its own mesh.
			if (g_draws++ == 0)
				g_expectedDraws = CountDraws(current) + (previous == current ? 0 : CountDraws(previous));
			if (g_draws == g_expectedDraws)
				g_afterRain(context, *emitter);
		}

		void OnEffectDrawn(RE::BSShader*, RE::BSRenderPass* a_pass) noexcept
		{
			if (a_pass && GetCurrentThreadId() == g_renderThread && engine::IsWorldAccumulator(RE::BSShaderManager::GetCurrentAccumulator()))
				render::RunRenderCallback(g_owner, "after rain", [&] { ObserveRain(a_pass->geometry); });
		}
	}

	const RE::BSParticleShaderCubeEmitter* GetRainEmitter(const RE::BSGeometry* a_geometry)
	{
		const auto* property = a_geometry ? netimmerse_cast<RE::BSEffectShaderProperty*>(a_geometry->properties[1].get()) : nullptr;
		const auto* emitter = property ? property->emitter : nullptr;
		return emitter && emitter->emitterType.get() == RE::BSParticleShaderEmitter::EmitterType::kRain ? emitter : nullptr;
	}

	void Install(Feature& a_owner, AfterRain a_afterRain)
	{
		g_owner = &a_owner;
		g_afterRain = a_afterRain;
		engine::ObserveShaderGeometry(engine::ShaderInjectionTarget::kEffect, { nullptr, &OnEffectDrawn });
	}

	void BeginFrame() noexcept
	{
		const auto frame = render::GetFrameState().engineFrame;
		if (std::exchange(g_engineFrame, frame) == frame)
			return;
		g_renderThread = GetCurrentThreadId();
		g_draws = 0;
	}
}
