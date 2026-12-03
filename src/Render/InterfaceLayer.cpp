#include "Render/InterfaceLayer.h"

#include "Log.h"
#include "Render/Annotation.h"
#include "Render/EngineCallSite.h"
#include "Render/RendererContext.h"
#include "Render/TemporalPipeline.h"

#include <array>
#include <utility>

namespace cs::render
{
	namespace
	{
		auto* L = cs::log::Get("cs.render.interfacelayer");

		// SetDirtyStates' OMSetBlendState call, on its blend-dirty branch.
		constexpr engine::ContextIndirectCallSiteAnchor kBlendBind{
			.name = "SetDirtyStates -> ID3D11DeviceContext::OMSetBlendState",
			.function = RE::ID::BSGraphics::SetDirtyStates,
			.offset = { 0x29F, 0x477, 0x477 },
			.target = { 0x118 }
		};
		// Scaleform binds its blend modes directly, bypassing SetDirtyStates.
		constexpr engine::ContextTailJumpSiteAnchor kScaleformBlendBind{
			.name = "Scaleform HAL::applyBlendModeImpl -> ID3D11DeviceContext::OMSetBlendState",
			.function = Scaleform::ID::Render::D3D1x::HAL::applyBlendModeImpl,
			.offset = { 0x54, 0x56, 0x56 },
			.target = { 0x118, engine::ContextTailJump::Base::kR10 }
		};

		void BlendBindThunk(ID3D11DeviceContext* a_context, ID3D11BlendState* a_state, const FLOAT* a_factor, UINT a_mask)
		{
			auto& layer = InterfaceLayer::Get();
			if (a_state && layer.IsDrawingInterface() && layer.DrawsToProxy(*a_context))
				a_state = layer.Translate(a_state);
			a_context->OMSetBlendState(a_state, a_factor, a_mask);
		}

		constexpr UINT8 kRgbMask = D3D11_COLOR_WRITE_ENABLE_RED | D3D11_COLOR_WRITE_ENABLE_GREEN | D3D11_COLOR_WRITE_ENABLE_BLUE;

		// Layer alpha accumulates coverage; false for an unhandled DestBlend.
		bool TranslateTarget(D3D11_RENDER_TARGET_BLEND_DESC& a_target, bool& a_changed)
		{
			if (!a_target.BlendEnable || a_target.BlendOp != D3D11_BLEND_OP_ADD)
				return true;
			switch (a_target.DestBlend) {
			case D3D11_BLEND_INV_SRC_ALPHA:
				a_target.SrcBlendAlpha = D3D11_BLEND_ONE;
				a_target.DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
				a_target.BlendOpAlpha = D3D11_BLEND_OP_ADD;
				if (a_target.RenderTargetWriteMask & kRgbMask)
					a_target.RenderTargetWriteMask |= D3D11_COLOR_WRITE_ENABLE_ALPHA;
				a_changed = true;
				return true;
			case D3D11_BLEND_ONE:
				a_target.SrcBlendAlpha = D3D11_BLEND_ZERO;
				a_target.DestBlendAlpha = D3D11_BLEND_ONE;
				a_target.BlendOpAlpha = D3D11_BLEND_OP_ADD;
				a_changed = true;
				return true;
			case D3D11_BLEND_ZERO:
				return true;
			default:
				return false;
			}
		}

		bool TranslateBlendDesc(D3D11_BLEND_DESC& a_desc)
		{
			bool changed = false;
			for (auto& target : a_desc.RenderTarget) {
				if (!TranslateTarget(target, changed))
					L->warn("A blend state depends on the destination color and is drawn unchanged on the interface layer.");
			}
			return changed;
		}

		// ShaderFlags::DIRTY_BLEND_STATE, with the engine's last-draw compare defeated.
		void InvalidateEngineBlendState() noexcept
		{
			auto* context = engine::GetActiveContext();
			if (!context)
				return;
			context->shadowState.stateUpdateFlags |= std::to_underlying(RE::BSGraphics::ShaderFlags::DIRTY_BLEND_STATE);
			context->lastDrawCallShadowState.stateUpdateFlags = UINT32_MAX;
		}
	}

	InterfaceLayer::InterfaceLayer() :
		_translations(&TranslateBlendDesc, "InterfaceLayer/Blend") {}

	InterfaceLayer& InterfaceLayer::Get() noexcept
	{
		static InterfaceLayer instance;
		return instance;
	}

	bool InterfaceLayer::Install()
	{
		static bool installed = false;
		if (installed)
			return true;
		const auto redirected = []() -> std::expected<void, std::string> {
			const auto bind = engine::ResolveCallSite(kBlendBind);
			if (!bind)
				return std::unexpected(bind.error());
			const auto scaleformBind = engine::ResolveCallSite(kScaleformBlendBind);
			if (!scaleformBind)
				return std::unexpected(scaleformBind.error());
			const auto thunk = reinterpret_cast<std::uintptr_t>(&BlendBindThunk);
			return engine::RedirectContextIndirectCall(*bind, thunk).and_then([&] {
				return engine::RedirectContextTailJump(*scaleformBind, thunk);
			});
		}();
		if (!redirected) {
			L->error("Interface blend translation unavailable: {}", redirected.error());
			return false;
		}
		installed = true;
		return true;
	}

	void InterfaceLayer::BeginScene(bool a_wanted)
	{
		auto* context = engine::GetImmediateContext();
		// A swap that outlived its frame would leave the engine drawing to the scene.
		if (_sceneSwap.IsActive()) {
			L->error("The scene redirect outlived its frame; restoring it.");
			if (context)
				RestoreFrameTarget(*context);
			else
				_sceneSwap.Restore();
		}
		// Stale translated states from the last interface; the scene wants its own.
		if (_blendTouched) {
			InvalidateEngineBlendState();
			_blendTouched = false;
		}
		if (!a_wanted || !context)
			return;
		const auto scene = TemporalPipeline::Get().GetHdrSceneTarget();
		auto* frameTarget = engine::GetRenderTargetRTV(RE::BSGraphics::RenderTargetID::kFrameBuffer);
		if (!scene || !frameTarget)
			return;
		_sceneSwap.Apply(RE::BSGraphics::RenderTargetID::kFrameBuffer, scene.texture, scene.srv, scene.rtv);
		if (_sceneSwap.IsActive())
			engine::ReplaceBoundRenderTargetView(*context, frameTarget, scene.rtv);
	}

	void InterfaceLayer::RestoreFrameTarget(ID3D11DeviceContext& a_context)
	{
		auto* sceneTarget = engine::GetRenderTargetRTV(RE::BSGraphics::RenderTargetID::kFrameBuffer);
		_sceneSwap.Restore();
		engine::ReplaceBoundRenderTargetView(
			a_context, sceneTarget, engine::GetRenderTargetRTV(RE::BSGraphics::RenderTargetID::kFrameBuffer));
	}

	void InterfaceLayer::EndScene()
	{
		if (!_sceneSwap.IsActive())
			return;
		auto* context = engine::GetImmediateContext();
		if (!context) {
			_sceneSwap.Restore();
			return;
		}
		RestoreFrameTarget(*context);
		auto* proxyTarget = engine::GetRenderTargetRTV(RE::BSGraphics::RenderTargetID::kFrameBuffer);
		if (!proxyTarget)
			return;
		// The interface composites over the scene with alpha, so it starts transparent.
		constexpr float kClear[4]{};
		{
			annotation::ScopedEvent timing("Render::InterfaceLayer::ClearUI");
			context->ClearRenderTargetView(proxyTarget, kClear);
		}
		// The scene's last blend bind would carry into the first interface draw.
		InvalidateEngineBlendState();
		_blendTouched = true;
		_proxyTarget.store(proxyTarget, std::memory_order_release);
		_separated.store(true, std::memory_order_release);
	}

	bool InterfaceLayer::ConsumeSeparated() noexcept
	{
		return _separated.exchange(false, std::memory_order_acq_rel);
	}

	bool InterfaceLayer::DrawsToProxy(ID3D11DeviceContext& a_context) const noexcept
	{
		const auto* proxy = _proxyTarget.load(std::memory_order_acquire);
		ID3D11RenderTargetView* bound = nullptr;
		a_context.OMGetRenderTargets(1, &bound, nullptr);
		const bool match = bound && bound == proxy;
		if (bound)
			bound->Release();
		return match;
	}

	ID3D11BlendState* InterfaceLayer::Translate(ID3D11BlendState* a_state)
	{
		return _translations.Get(a_state);
	}
}
