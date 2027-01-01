#include "Render/ForwardDraw.h"

#include "Feature.h"
#include "PCH.h"
#include "Render/Engine.h"
#include "Render/RuntimeCallback.h"
#include "Render/ShaderInjection.h"
#include "Render/ShaderObservers.h"
#include "Render/SubstrateSlots.h"
#include "Utils/CSBuffer.h"
#include "World/Sky.h"

#include "RE/B/BSGeometry.h"
#include "RE/B/BSRenderPass.h"
#include "RE/B/BSShaderAccumulator.h"
#include "RE/B/BSShaderManager.h"
#include "RE/B/BSShaderProperty.h"
#include "RE/B/BSSkyShaderProperty.h"
#include "RE/N/NiAlphaProperty.h"

#include <algorithm>
#include <utility>
#include <vector>

namespace cs::render::forward_draw
{
	namespace
	{
		struct Subscription
		{
			Feature* owner;
			std::string_view label;
			std::vector<engine::ShaderInjectionTarget> targets;
			Observer observer;
		};

		std::vector<Subscription> g_subscriptions;
		thread_local Draw t_draw;
		thread_local std::uint32_t t_addedFlags = 0;
		thread_local bool t_active = false;

		buffer::CachedConstantBuffer<ForwardDrawCB> g_buffer;

		bool IsSunDraw(const RE::BSGeometry* a_geometry) noexcept
		{
			using enum RE::BSSkyShaderProperty::SkyObject;
			const auto* property = engine::GetSkyShaderProperty(a_geometry);
			return property && (property->skyObjectType == kSun || property->skyObjectType == kSunGlare);
		}

		bool BlendsBySourceAlpha(RE::BSRenderPass* a_pass) noexcept
		{
			using enum RE::NiAlphaProperty::AlphaFunction;
			const auto* property = a_pass ? a_pass->GetShaderProperty() : nullptr;
			const auto* geometry = a_pass ? a_pass->GetGeometry() : nullptr;
			const auto* alpha = geometry ? geometry->GetAlphaProperty() : nullptr;
			if (!alpha || !property || property->flags.any(RE::BSShaderProperty::EShaderPropertyFlag::kPremultAlpha))
				return false;
			const auto destination = alpha->GetDestBlendMode();
			return alpha->GetAlphaBlending() && alpha->GetSrcBlendMode() == kSrcAlpha &&
			       (destination == kInvSrcAlpha || destination == kOne);
		}

		template <engine::ShaderInjectionTarget Target>
		void SetupGeometry(RE::BSShader*, RE::BSRenderPass* a_pass) noexcept
		{
			auto* accumulator = RE::BSShaderManager::GetCurrentAccumulator();
			const auto* geometry = a_pass ? a_pass->geometry : nullptr;
			t_draw = {
				.pass = a_pass,
				.target = Target,
				.inWorld = engine::IsWorldAccumulator(accumulator),
				.firstPerson = accumulator && accumulator->firstPerson,
				.sun = Target == engine::ShaderInjectionTarget::kBsSky && IsSunDraw(geometry),
				.sourceAlphaBlend = Target == engine::ShaderInjectionTarget::kEffect && BlendsBySourceAlpha(a_pass),
				.effectRadius = geometry ? geometry->worldBound.fRadius : 0.0f,
				.weatherDrawIndex = Target == engine::ShaderInjectionTarget::kEffect && a_pass ? a_pass->weatherDrawIndex : 0u
			};
			t_addedFlags = 0;
			t_active = true;
			for (const auto& subscription : g_subscriptions) {
				if (!std::ranges::contains(subscription.targets, Target))
					continue;
				RunRenderCallback(subscription.owner, subscription.label, [&] { subscription.observer(t_draw); });
			}
		}

		void RestoreGeometry(RE::BSShader*, RE::BSRenderPass*) noexcept
		{
			t_active = false;
			t_draw = {};
			t_addedFlags = 0;
		}
	}

	void Subscribe(Feature* a_owner, std::string_view a_label,
		std::initializer_list<engine::ShaderInjectionTarget> a_targets, Observer a_observer)
	{
		g_subscriptions.push_back({ a_owner, a_label, a_targets, a_observer });
	}

	void AddExtraFlag(ExtraFlags a_flag) noexcept { t_addedFlags |= a_flag; }

	bool HasExtraFlag(ExtraFlags a_flag) noexcept { return (t_addedFlags & a_flag) != 0; }

	void Install()
	{
		[]<std::size_t... I>(std::index_sequence<I...>) {
			(engine::ObserveShaderGeometry(kTargets[I], { &SetupGeometry<kTargets[I]>, &RestoreGeometry }), ...);
		}(std::make_index_sequence<kTargets.size()>{});
	}

	void Initialize(ID3D11Device* a_device)
	{
		if (!a_device)
			return;
		g_buffer.Create("Render/ForwardDraw.Descriptor");
	}

	void BindDescriptor(ID3D11DeviceContext* a_context) noexcept
	{
		ID3D11Buffer* bound = nullptr;
		RunRenderCallback(nullptr, "forward draw descriptor", [&] {
			ForwardDrawCB next;
			if (t_active) {
				next.ExtraShaderDescriptor = t_addedFlags;
				if (t_draw.inWorld)
					next.ExtraShaderDescriptor |= kInWorld;
				if (t_draw.sun)
					next.ExtraShaderDescriptor |= kIsSun;
				if (t_draw.sourceAlphaBlend)
					next.ExtraShaderDescriptor |= kSourceAlphaBlend;
				next.EffectRadius = t_draw.effectRadius;
				next.WeatherDrawIndex = t_draw.weatherDrawIndex;
			}
			bound = g_buffer.Update(next);
		});
		for (const auto stage : { engine::ShaderStage::kVertex, engine::ShaderStage::kPixel })
			engine::BindHostConstantBuffers(a_context, stage, kForwardDrawSlot, 1, &bound);
	}
}
