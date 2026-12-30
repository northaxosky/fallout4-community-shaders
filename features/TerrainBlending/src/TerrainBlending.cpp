#include "TerrainBlending.h"
#include "../Shaders/TerrainBlending/ContactLayout.h"
#include "Render/SharedDataLayout.h"
#include "Render/SubstrateSlots.h"

#include "Render/Annotation.h"
#include "Render/Engine.h"
#include "Render/EngineHeaps.h"
#include "Render/FeatureShaderBindings.h"
#include "Render/FrameBindings.h"
#include "Render/FrameBuffer.h"
#include "Render/FrameProfiler.h"
#include "Render/FullscreenPass.h"
#include "Render/PrepassExtraTargets.h"
#include "Render/PrepassLane.h"
#include "Render/PrepassTechnique.h"
#include "Render/RenderHooks.h"
#include "Render/RendererContext.h"
#include "Render/ShaderInjection.h"
#include "Render/ShaderObservers.h"
#include "Render/SharedData.h"
#include "Telemetry/Telemetry.h"
#include "Utils/CSBuffer.h"
#include "Utils/CSUtil.h"

#include "RE/B/BSGeometry.h"
#include "RE/B/BSRenderPass.h"
#include "RE/B/BSShaderProperty.h"
#include "RE/T/TESObjectREFR.h"
#include <REX/TScopeExit.h>

#include <algorithm>
#include <array>
#include <d3d11.h>
#include <utility>
#include <vector>
#include <winrt/base.h>

namespace cs::features
{
	namespace
	{
		using namespace cs::engine::prepass_technique;

		// CreateGeometry's only land layout: 17 x 17 vertices of 32 bytes.
		constexpr std::uint64_t kLandVertexDesc = 0xBB00605430208;

		enum ReplayPass : std::uint32_t
		{
			kStock = 0,
			kColor = 1,
			kData = 2
		};
		constexpr std::size_t kReplayStates = 3;

		// ContactMaskPS.hlsl ContactQuads: quad origins relative to PosAdjust.
		struct ContactQuads
		{
			std::array<DirectX::XMFLOAT4, ContactLayout::MaxQuads> origin{};
			std::uint32_t count = 0;
			std::uint32_t _padding[3]{};
		};

		struct ReplayResources
		{
			// Names the quad of every contact pixel.
			winrt::com_ptr<ID3D11DepthStencilView> mask;
			// Each contact pixel's tilt and blend.
			std::unique_ptr<cs::buffer::Texture2D> surface;
			cs::render::FullscreenPass maskPass;
			winrt::com_ptr<ID3D11PixelShader> maskPS;
			winrt::com_ptr<ID3D11DepthStencilState> maskWrite;
			winrt::com_ptr<ID3D11DepthStencilState> maskEqual;
			std::unique_ptr<cs::buffer::ConstantBuffer> maskQuads;
			std::unique_ptr<cs::buffer::StructuredBuffer> quadMask;
			std::array<winrt::com_ptr<ID3D11BlendState>, kReplayStates> blend;
			std::array<winrt::com_ptr<ID3D11Buffer>, kReplayStates> passBuffer;
			winrt::com_ptr<ID3D11Buffer> landVertices;
			winrt::com_ptr<ID3D11ShaderResourceView> landView;
			ReplayPass replaying = kStock;

			// The quads in landVertices, by index.
			std::vector<const RE::BSGeometry*> nearQuads;
			std::vector<cs::engine::HeldPrepassBucket> nearBuckets;
			std::vector<std::pair<RE::BSRenderPass*, RE::BSRenderPass*>> engineLinks;
		};

		ReplayResources g_replay;

		// The engine's six targets; the renderer's finalizer writes those past them.
		using WriteMasks = std::array<UINT8, 6>;
		// The object keeps its motion. Data has one owner, vertex AO in RT4 .w too.
		constexpr WriteMasks kColorMasks{ 0x7, 0x3, 0x0, 0x0, 0x0, 0x0 };
		constexpr WriteMasks kDataMasks{ 0x8, 0x0, 0xF, 0xF, 0xF, 0x0 };

		void CreateReplayState(ID3D11Device* a_device, ReplayPass a_pass, const WriteMasks& a_masks)
		{
			static constexpr std::array<const char*, kReplayStates> kBlendNames{ "", "TerrainBlending/ColorBlend", "TerrainBlending/DataBlend" };
			static constexpr std::array<const char*, kReplayStates> kBufferNames{ "", "TerrainBlending/ColorPass.CB", "TerrainBlending/DataPass.CB" };
			CD3D11_BLEND_DESC blend{ CD3D11_DEFAULT{} };
			blend.IndependentBlendEnable = TRUE;
			for (std::size_t slot = 0; slot < a_masks.size(); ++slot)
				blend.RenderTarget[slot] = {
					.BlendEnable = a_pass == kColor,
					.SrcBlend = D3D11_BLEND_SRC_ALPHA,
					.DestBlend = D3D11_BLEND_INV_SRC_ALPHA,
					.BlendOp = D3D11_BLEND_OP_ADD,
					.SrcBlendAlpha = D3D11_BLEND_ONE,
					.DestBlendAlpha = D3D11_BLEND_ZERO,
					.BlendOpAlpha = D3D11_BLEND_OP_ADD,
					.RenderTargetWriteMask = a_masks[slot]
				};
			DX::ThrowIfFailed(a_device->CreateBlendState(&blend, g_replay.blend[a_pass].put()));
			const std::array<std::uint32_t, 4> constants{ a_pass, 0, 0, 0 };
			const D3D11_BUFFER_DESC bufferDesc{
				.ByteWidth = sizeof(constants),
				.Usage = D3D11_USAGE_IMMUTABLE,
				.BindFlags = D3D11_BIND_CONSTANT_BUFFER
			};
			const D3D11_SUBRESOURCE_DATA data{ .pSysMem = constants.data() };
			DX::ThrowIfFailed(a_device->CreateBuffer(&bufferDesc, &data, g_replay.passBuffer[a_pass].put()));
			cs::render::annotation::SetName(g_replay.blend[a_pass].get(), kBlendNames[a_pass]);
			cs::render::annotation::SetName(g_replay.passBuffer[a_pass].get(), kBufferNames[a_pass]);
		}

		void CreateLandVertices(ID3D11Device* a_device)
		{
			const CD3D11_BUFFER_DESC desc{ ContactLayout::QuadBytes * ContactLayout::MaxQuads, D3D11_BIND_SHADER_RESOURCE, D3D11_USAGE_DEFAULT, 0, D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS };
			DX::ThrowIfFailed(a_device->CreateBuffer(&desc, nullptr, g_replay.landVertices.put()));
			const CD3D11_SHADER_RESOURCE_VIEW_DESC view{ g_replay.landVertices.get(), DXGI_FORMAT_R32_TYPELESS, 0, desc.ByteWidth / 4, D3D11_BUFFEREX_SRV_FLAG_RAW };
			DX::ThrowIfFailed(a_device->CreateShaderResourceView(g_replay.landVertices.get(), &view, g_replay.landView.put()));
			cs::render::annotation::SetName(g_replay.landVertices.get(), "TerrainBlending/LandVertices");
		}

		bool CreateMaskPass(ID3D11Device* a_device)
		{
			CD3D11_DEPTH_STENCIL_DESC desc{ CD3D11_DEFAULT{} };
			desc.DepthFunc = D3D11_COMPARISON_ALWAYS;
			DX::ThrowIfFailed(a_device->CreateDepthStencilState(&desc, g_replay.maskWrite.put()));
			desc.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
			desc.DepthFunc = D3D11_COMPARISON_EQUAL;
			DX::ThrowIfFailed(a_device->CreateDepthStencilState(&desc, g_replay.maskEqual.put()));
			g_replay.maskPass.Create(a_device);
			g_replay.maskQuads = std::make_unique<cs::buffer::ConstantBuffer>(cs::buffer::ConstantBufferDesc(sizeof(ContactQuads)));
			g_replay.quadMask = std::make_unique<cs::buffer::StructuredBuffer>(cs::buffer::StructuredBufferDesc<float>(1, false, true), 1);
			g_replay.quadMask->CreateSRV();
			g_replay.maskPS = cs::util::CompilePixelShader("TerrainBlending/ContactMask.PS", L"Data\\Shaders\\FO4\\TerrainBlending\\ContactMaskPS.hlsl");
			return g_replay.maskPS && g_replay.maskPass.Ready();
		}

		// Actors and loose items move over the ground; the rest stands in it.
		bool IsGroundContactDraw(cs::engine::PrepassDrawContext& a_draw) noexcept
		{
			if ((a_draw.pass->passEnum & (kSkinned | kBlend | kGrass | kLodLandscape | kEye | kHair | kSkinTint | kFace)) != 0 || a_draw.InObjectLOD())
				return false;
			using ShaderFlag = RE::BSShaderProperty::EShaderPropertyFlag;
			const auto* property = a_draw.pass->GetShaderProperty();
			if (!property || a_draw.pass->geometry->worldBound.fRadius < ContactLayout::MinRadius)
				return false;
			// Chips and road paint lie flat in the band; mound layers carry a tint.
			if ((a_draw.pass->passEnum & (kAlphaTest | kVertexColor)) == kAlphaTest && property->flags.any(ShaderFlag::kDecal))
				return false;
			// Null for precombined meshes and trees, which carry no reference.
			const auto* reference = a_draw.Reference();
			if (!reference)
				return true;
			using enum RE::ENUM_FORM_ID;
			static constexpr std::array kLoose{ kSCRL, kARMO, kBOOK, kINGR, kMISC, kWEAP, kAMMO, kKEYM, kALCH, kNOTE, kPROJ, kSLGM };
			const auto* base = reference->GetObjectReference();
			return base && !reference->IsActor() && std::ranges::find(kLoose, base->GetFormType()) == kLoose.end();
		}

		bool IsNearTerrain(const RE::BSGeometry& a_geometry) noexcept
		{
			const auto camera = cs::engine::GetCapturedWorldCameraRecord(cs::engine::GetFrameCount());
			if (!camera)
				return false;
			const auto origin = cs::engine::CameraWorldOrigin(*camera);
			const RE::NiPoint3 eye{ origin.x, origin.y, origin.z };
			const auto& bound = a_geometry.worldBound;
			return bound.center.GetDistance(eye) - bound.fRadius <= ContactLayout::FadeEnd;
		}

		bool CopyLandVertices(ID3D11DeviceContext* a_context, const RE::BSGeometry& a_geometry)
		{
			const auto* shape = static_cast<const RE::BSGraphics::TriShape*>(a_geometry.rendererData);
			const auto index = g_replay.nearQuads.size();
			if (index == ContactLayout::MaxQuads || !shape || shape->vertexDesc.desc != kLandVertexDesc || !cs::engine::IsUploaded(shape->vertexBuffer))
				return false;
			const auto offset = shape->vertexBuffer->dataOffset;
			const D3D11_BOX box{ offset, 0, 0, offset + ContactLayout::QuadBytes, 1, 1 };
			a_context->CopySubresourceRegion(g_replay.landVertices.get(), 0, static_cast<UINT>(index) * ContactLayout::QuadBytes, 0, 0,
				reinterpret_cast<ID3D11Buffer*>(shape->vertexBuffer->buffer), 0, &box);
			g_replay.nearQuads.push_back(&a_geometry);
			return true;
		}

		// Relinks each held list to its near quads, in engine order.
		void SelectNearQuads(ID3D11DeviceContext* a_context, std::span<const cs::engine::HeldPrepassBucket> a_buckets)
		{
			for (const auto& bucket : a_buckets) {
				auto nearBucket = bucket;
				auto** link = &nearBucket.head;
				for (auto* pass = bucket.head; pass;) {
					auto* next = pass->batchNext;
					g_replay.engineLinks.emplace_back(pass, next);
					if (IsNearTerrain(*pass->geometry) && CopyLandVertices(a_context, *pass->geometry)) {
						*link = pass;
						link = &pass->batchNext;
					}
					pass = next;
				}
				*link = nullptr;
				if (nearBucket.head)
					g_replay.nearBuckets.push_back(nearBucket);
			}
		}

		void RestoreEngineLists() noexcept
		{
			for (const auto& [pass, next] : g_replay.engineLinks)
				pass->batchNext = next;
			g_replay.engineLinks.clear();
			g_replay.nearBuckets.clear();
			g_replay.nearQuads.clear();
		}

		void SelectQuad(RE::BSShader*, RE::BSRenderPass* a_pass) noexcept
		{
			if (g_replay.replaying == kStock || !a_pass)
				return;
			const auto quad = static_cast<std::size_t>(std::ranges::find(g_replay.nearQuads, a_pass->geometry) - g_replay.nearQuads.begin());
			if (quad == g_replay.nearQuads.size())
				return;
			const float mask = ContactLayout::MaskDepth(static_cast<std::uint32_t>(quad));
			g_replay.quadMask->Update(&mask, sizeof(mask));
		}

		// Keeps the color targets; true when the depth target changed.
		bool SwapDepthTarget(ID3D11DeviceContext* a_context, ID3D11DepthStencilView* a_depth) noexcept
		{
			std::array<ID3D11RenderTargetView*, D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT> targets{};
			winrt::com_ptr<ID3D11DepthStencilView> bound;
			a_context->OMGetRenderTargets(static_cast<UINT>(targets.size()), targets.data(), bound.put());
			const bool changed = bound.get() != a_depth;
			if (changed)
				a_context->OMSetRenderTargets(static_cast<UINT>(targets.size()), targets.data(), a_depth);
			for (auto* target : targets) {
				if (target)
					target->Release();
			}
			return changed;
		}

		// The mask holds plain depth values, not the world's depth partition.
		D3D11_VIEWPORT PlainDepthViewport(ID3D11DeviceContext* a_context) noexcept
		{
			D3D11_VIEWPORT viewport{};
			UINT viewports = 1;
			a_context->RSGetViewports(&viewports, &viewport);
			viewport.MinDepth = 0.0f;
			viewport.MaxDepth = 1.0f;
			return viewport;
		}

		bool Hold(std::uint32_t a_technique) noexcept
		{
			return TerrainBlending::GetSingleton()->HoldsTechnique(a_technique);
		}
	}

	TerrainBlending* TerrainBlending::GetSingleton()
	{
		static TerrainBlending instance;
		return &instance;
	}

	void TerrainBlending::Load()
	{
		if (!cs::engine::RegisterFeatureShaderBindings(*this, [this](cs::engine::ShaderReplacementRegistration& registration) {
				if (registration.targetId == cs::engine::ShaderInjectionTarget::kDeferredPrepass) {
					registration.bind = [this](ID3D11DeviceContext* a_context) { BindReplayDraw(a_context); };
					// A disable between hold and replay must still bind the held draws.
					registration.bindWhileDisabled = true;
				}
			})) {
			FailLoad("Terrain Blending shader contribution registration failed.");
			return;
		}
		if (!cs::engine::RegisterWorldPrepassHold(
				*this, &Hold, [this](std::span<const cs::engine::HeldPrepassBucket> a_buckets) { Replay(a_buckets); })) {
			FailLoad("Terrain Blending needs the world prepass bucket hold-back.");
			return;
		}
		if (!cs::engine::RegisterPrepassAuxChannel(*this, cs::engine::PrepassAuxChannel::kGroundContact, [this] { return IsOperational(); }) ||
			!cs::engine::RegisterPrepassDrawClassifier(*this, cs::engine::PrepassDrawFlag::kGroundContact, &IsGroundContactDraw)) {
			FailLoad("Terrain Blending needs the prepass mark of static objects.");
			return;
		}
		cs::engine::ObserveShaderGeometry(cs::engine::ShaderInjectionTarget::kDeferredPrepass, { &SelectQuad, nullptr });
	}

	void TerrainBlending::OnD3D11Ready(IDXGIAdapter*, ID3D11Device* a_device)
	{
		CreateReplayState(a_device, kColor, kColorMasks);
		CreateReplayState(a_device, kData, kDataMasks);
		if (!CreateMaskPass(a_device)) {
			FailLoad("Terrain Blending could not compile the contact mask shader.");
			return;
		}
		_resourcesReady.store(true, std::memory_order_release);
	}

	void TerrainBlending::OnEnabledChanged(bool a_enabled) noexcept
	{
		if (!a_enabled)
			_releaseTargets.store(true, std::memory_order_release);
	}

	// The next replay recreates what it needs.
	void TerrainBlending::Prepass()
	{
		if (!_releaseTargets.exchange(false, std::memory_order_acq_rel))
			return;
		g_replay.mask = nullptr;
		g_replay.surface.reset();
		g_replay.landView = nullptr;
		g_replay.landVertices = nullptr;
	}

	bool TerrainBlending::ValidateInjectionPrerequisites(std::string& a_error)
	{
		return RequireSharedData(a_error, "b6 carries no Terrain Blending state");
	}

	bool TerrainBlending::IsOperational() const noexcept
	{
		return IsEnabled() && IsHealthy() &&
		       _resourcesReady.load(std::memory_order_acquire) &&
		       _injectionsOperational.load(std::memory_order_acquire);
	}

	void TerrainBlending::WriteSharedData(render::SharedFeatureDataCB& a_feature, render::FO4SharedDataCB&)
	{
		a_feature.terrainBlendingSettings.Enabled = IsOperational() ? 1u : 0u;
	}

	bool TerrainBlending::HoldsTechnique(std::uint32_t a_technique) const noexcept
	{
		return (a_technique & kLandscape) != 0 && (a_technique & kLodLandscape) == 0 &&
		       IsOperational();
	}

	bool TerrainBlending::DrawContactMask(ID3D11DeviceContext* a_context, ID3D11ShaderResourceView* a_contact)
	{
		auto* source = cs::engine::GetDepthStencilTexture(RE::BSGraphics::DepthStencilTargetID::kMain);
		auto* depth = cs::engine::GetSceneDepthSRV();
		const auto camera = cs::engine::GetCapturedWorldCameraRecord(cs::engine::GetFrameCount());
		if (!source || !depth || !camera)
			return false;
		D3D11_TEXTURE2D_DESC desc{};
		source->GetDesc(&desc);
		if (!g_replay.surface || g_replay.surface->desc.Width != desc.Width || g_replay.surface->desc.Height != desc.Height) {
			const auto codes = cs::buffer::CreateRenderSizeTexture(desc.Width, desc.Height, DXGI_FORMAT_D16_UNORM, D3D11_BIND_DEPTH_STENCIL, "TerrainBlending/ContactMask");
			winrt::com_ptr<ID3D11DepthStencilView> view;
			DX::ThrowIfFailed(cs::engine::GetDevice()->CreateDepthStencilView(codes->resource.get(), nullptr, view.put()));
			g_replay.surface = cs::buffer::CreateRenderSizeTexture(desc.Width, desc.Height, DXGI_FORMAT_R8_UINT,
				D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE, "TerrainBlending/ContactSurface");
			g_replay.mask = std::move(view);
		}
		ContactQuads quads;
		for (const auto* geometry : g_replay.nearQuads) {
			// A cell's quads share its node; the bound tells which half is theirs.
			const auto& cell = geometry->world.translate;
			const auto& center = geometry->worldBound.center;
			quads.origin[quads.count++] = {
				cell.x - (center.x < cell.x ? ContactLayout::QuadSize : 0.0f) - camera->PosAdjust.x,
				cell.y - (center.y < cell.y ? ContactLayout::QuadSize : 0.0f) - camera->PosAdjust.y,
				cell.z - camera->PosAdjust.z, 0.0f
			};
		}
		g_replay.maskQuads->Update(&quads, sizeof(quads));

		cs::render::annotation::ScopedEvent timing("TerrainBlending::ContactMask");
		const auto viewport = PlainDepthViewport(a_context);
		auto* surface = g_replay.surface->rtv.get();
		const cs::render::FullscreenPass::Scope pass(g_replay.maskPass, a_context, surface, desc.Width, desc.Height);
		if (!pass.IsActive())
			return false;
		a_context->RSSetViewports(1, &viewport);
		a_context->ClearDepthStencilView(g_replay.mask.get(), D3D11_CLEAR_DEPTH, 0.0f, 0);
		a_context->OMSetRenderTargets(1, &surface, g_replay.mask.get());
		a_context->OMSetDepthStencilState(g_replay.maskWrite.get(), 0);
		cs::render::BindSharedData(a_context, cs::engine::ShaderStage::kPixel);
		auto* constants = g_replay.maskQuads->CB();
		auto* land = g_replay.landView.get();
		a_context->PSSetConstantBuffers(0, 1, &constants);
		a_context->PSSetShaderResources(cs::render::kTerrainBlendingObjectDepthSlot, 1, &depth);
		a_context->PSSetShaderResources(cs::render::kTerrainBlendingLandSlot, 1, &land);
		// Null without PBR or skin records, which reads as no record.
		auto* record = cs::engine::GetPrepassRecordSRV();
		a_context->PSSetShaderResources(cs::render::kPrepassAuxSlot, 1, &a_contact);
		a_context->PSSetShaderResources(cs::render::kPrepassRecordSlot, 1, &record);
		pass.Draw(g_replay.maskPS.get());
		// The swapped state would keep the released targets alive.
		a_context->ClearState();
		return true;
	}

	void TerrainBlending::DrawHeld(std::span<const cs::engine::HeldPrepassBucket> a_buckets, std::uint32_t a_pass)
	{
		g_replay.replaying = static_cast<ReplayPass>(a_pass);
		const REX::TScopeExit restore{ []() noexcept { g_replay.replaying = kStock; } };
		for (const auto& bucket : a_buckets)
			cs::engine::ReplayHeldPrepassBucket(bucket);
	}

	void TerrainBlending::Replay(std::span<const cs::engine::HeldPrepassBucket> a_buckets)
	{
		std::uint32_t passes = 0;
		for (const auto& bucket : a_buckets)
			for (auto* pass = bucket.head; pass; pass = pass->batchNext)
				++passes;
		_frameBuckets.store(static_cast<std::uint32_t>(a_buckets.size()), std::memory_order_relaxed);
		_framePasses.store(passes, std::memory_order_relaxed);
		_bucketsHeld.fetch_add(a_buckets.size(), std::memory_order_relaxed);
		_passesHeld.fetch_add(passes, std::memory_order_relaxed);
		_replays.fetch_add(1, std::memory_order_relaxed);

		{
			cs::render::annotation::ScopedEvent timing("Render::LandscapePrepass");
			DrawHeld(a_buckets, kStock);
		}
		auto* context = cs::engine::GetImmediateContext();
		auto* contact = cs::engine::GetPrepassAuxSRV(cs::engine::PrepassAuxChannel::kGroundContact);
		if (!context || !contact || !IsOperational())
			return;
		const REX::TScopeExit relink{ &RestoreEngineLists };
		if (!g_replay.landVertices)
			CreateLandVertices(cs::engine::GetDevice());
		SelectNearQuads(context, a_buckets);
		if (g_replay.nearBuckets.empty() || !DrawContactMask(context, contact))
			return;
		winrt::com_ptr<ID3D11DepthStencilView> engineTarget;
		context->OMGetRenderTargets(0, nullptr, engineTarget.put());
		winrt::com_ptr<ID3D11DepthStencilState> engineDepth;
		UINT engineStencil = 0;
		context->OMGetDepthStencilState(engineDepth.put(), &engineStencil);
		D3D11_VIEWPORT engineViewport{};
		UINT viewports = 1;
		context->RSGetViewports(&viewports, &engineViewport);
		const REX::TScopeExit clear{ [&]() noexcept {
			const std::array<ID3D11ShaderResourceView*, cs::render::kTerrainBlendingLandSlot.count> noViews{};
			ID3D11Buffer* noBuffer = nullptr;
			cs::engine::BindFrameShaderResources(context, cs::engine::ShaderStage::kPixel, cs::render::kTerrainBlendingObjectDepthSlot, 1, noViews.data());
			cs::engine::BindDrawShaderResources(context, cs::engine::ShaderStage::kPixel, cs::render::kTerrainBlendingLandSlot, cs::render::kTerrainBlendingLandSlot.count, noViews.data());
			cs::engine::BindFrameConstantBuffers(context, cs::engine::ShaderStage::kPixel, cs::render::kTerrainBlendingReplaySlot, 1, &noBuffer);
			cs::engine::BindDrawShaderResources(context, cs::engine::ShaderStage::kVertex, cs::render::kTerrainBlendingReplayVertexSlot, 1, noViews.data());
			// The engine tracks its own state, so it would not set this again.
			context->OMSetDepthStencilState(engineDepth.get(), engineStencil);
			context->RSSetViewports(1, &engineViewport);
			SwapDepthTarget(context, engineTarget.get());
		} };
		{
			const cs::engine::ScopedPrepassExtraWritePhase phase{ cs::engine::PrepassExtraWritePhase::kTerrainColor };
			cs::render::annotation::ScopedEvent timing("TerrainBlending::ContactColor");
			DrawHeld(g_replay.nearBuckets, kColor);
		}
		const cs::engine::ScopedPrepassExtraWritePhase phase{ cs::engine::PrepassExtraWritePhase::kTerrainData };
		cs::render::annotation::ScopedEvent timing("TerrainBlending::ContactData");
		DrawHeld(g_replay.nearBuckets, kData);
	}

	void TerrainBlending::BindReplayDraw(ID3D11DeviceContext* a_context) noexcept
	{
		const auto pass = g_replay.replaying;
		if (pass == kStock)
			return;
		// Engine commits rebind the scene depth, which these draws sample.
		if (SwapDepthTarget(a_context, g_replay.mask.get()))
			cs::engine::InvalidateFrameBindings();
		auto* depth = cs::engine::GetSceneDepthSRV();
		auto* constants = g_replay.passBuffer[pass].get();
		auto* quadMask = g_replay.quadMask->SRV();
		cs::engine::BindInjectionShaderResources(a_context, cs::render::kTerrainBlendingObjectDepthSlot, 1, &depth);
		const std::array<ID3D11ShaderResourceView*, cs::render::kTerrainBlendingLandSlot.count> views{ g_replay.landView.get(), g_replay.surface->srv.get() };
		cs::engine::BindInjectionShaderResources(a_context, cs::render::kTerrainBlendingLandSlot, cs::render::kTerrainBlendingLandSlot.count, views.data());
		cs::engine::BindInjectionConstantBuffers(a_context, cs::render::kTerrainBlendingReplaySlot, 1, &constants);
		cs::engine::BindDrawShaderResources(a_context, cs::engine::ShaderStage::kVertex, cs::render::kTerrainBlendingReplayVertexSlot, 1, &quadMask);
		a_context->OMSetDepthStencilState(g_replay.maskEqual.get(), 0);
		const auto viewport = PlainDepthViewport(a_context);
		a_context->RSSetViewports(1, &viewport);
		// The draw scope restores the captured blend state after the draw.
		cs::engine::CaptureShaderInjectionBlendState(a_context);
		constexpr float blendFactor[4]{};
		a_context->OMSetBlendState(g_replay.blend[pass].get(), blendFactor, 0xFFFFFFFFu);
		(pass == kData ? _dataDraws : _colorDraws).fetch_add(1, std::memory_order_relaxed);
	}

	void TerrainBlending::CollectTelemetry(cs::telemetry::Sink& a_sink) const
	{
		a_sink
			.Field("operational", IsOperational())
			.Field("frame_buckets_held", _frameBuckets.load(std::memory_order_relaxed))
			.Field("frame_passes_held", _framePasses.load(std::memory_order_relaxed))
			.Field("buckets_held", _bucketsHeld.load(std::memory_order_relaxed))
			.Field("passes_held", _passesHeld.load(std::memory_order_relaxed))
			.Field("replays", _replays.load(std::memory_order_relaxed))
			.Field("color_draws", _colorDraws.load(std::memory_order_relaxed))
			.Field("data_draws", _dataDraws.load(std::memory_order_relaxed));
		cs::engine::WritePrepassLaneTelemetry(a_sink, cs::engine::PrepassDrawFlag::kGroundContact, "static");
		cs::render::profiling::CollectPassTimings(a_sink, *this);
	}

	namespace
	{
		cs::AutoRegister<TerrainBlending> _autoRegister;
	}
}
