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
#include "RE/B/BSSkyShaderProperty.h"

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
		thread_local bool t_active = false;
		thread_local bool t_descriptorBound = false;

		buffer::CachedConstantBuffer<ForwardDrawCB> g_buffer;

		template <engine::ShaderInjectionTarget Target>
		void SetupGeometry(RE::BSShader*, RE::BSRenderPass* a_pass) noexcept
		{
			auto* accumulator = RE::BSShaderManager::GetCurrentAccumulator();
			const auto* geometry = a_pass ? a_pass->geometry : nullptr;
			t_draw = {
				.pass = a_pass,
				.target = Target,
				.inWorld = engine::IsWorldAccumulator(accumulator),
				.effectRadius = geometry ? geometry->worldBound.fRadius : 0.0f
			};
			if constexpr (Target == engine::ShaderInjectionTarget::kBsSky) {
				using enum RE::BSSkyShaderProperty::SkyObject;
				if (const auto* property = engine::GetSkyShaderProperty(geometry)) {
					t_draw.sunGlare = property->skyObjectType == kSunGlare;
					t_draw.sun = property->skyObjectType == kSun || t_draw.sunGlare;
					t_draw.moon = property->skyObjectType == kMoon;
				}
			}
			t_descriptorBound = false;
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
		}
	}

	bool IsWorldSunDisc() noexcept
	{
		if (!t_active || !t_descriptorBound || !t_draw.inWorld || !t_draw.sun || t_draw.sunGlare)
			return false;
		const auto* defines = engine::GetActiveShaderInjectionVariantDefines(engine::ShaderInjectionTarget::kBsSky);
		return defines && defines->contains("TEX") && !defines->contains("DITHER") && !defines->contains("CLOUDS") && !defines->contains("MOONMASK");
	}

	void Subscribe(Feature* a_owner, std::string_view a_label,
		std::initializer_list<engine::ShaderInjectionTarget> a_targets, Observer a_observer)
	{
		g_subscriptions.push_back({ a_owner, a_label, a_targets, a_observer });
	}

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
				if (t_draw.inWorld)
					next.ExtraShaderDescriptor |= kInWorld;
				if (t_draw.sun)
					next.ExtraShaderDescriptor |= kIsSun;
				if (t_draw.sunGlare)
					next.ExtraShaderDescriptor |= kIsSunGlare;
				if (t_draw.moon)
					next.ExtraShaderDescriptor |= kIsMoon;
				next.EffectRadius = t_draw.effectRadius;
			}
			bound = g_buffer.Update(next);
		});
		t_descriptorBound = bound != nullptr;
		for (const auto stage : { engine::ShaderStage::kVertex, engine::ShaderStage::kPixel })
			engine::BindHostConstantBuffers(a_context, stage, kForwardDrawSlot, 1, &bound);
	}
}
