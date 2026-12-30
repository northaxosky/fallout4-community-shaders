#include "SceneEffects.h"

#include "Render/CanonicalDepth.h"
#include "Render/FrameBuffer.h"
#include "Render/FrameState.h"
#include "Render/RendererContext.h"
#include "Render/SharedData.h"
#include "Render/SubstrateSlots.h"

#include <RE/B/BGSChargenUtils.h>
#include <RE/C/Console.h>
#include <RE/M/MenuTopicManager.h>
#include <RE/P/PlayerCharacter.h>
#include <RE/U/UI.h>

namespace cs::features::post_processing
{
	SceneEffects::Focus::Focus(ID3D11Device* device)
	{
		shader = Compile(device, L"Data\\Shaders\\PostProcessing\\PhysicalLensImaging\\focus.cs.hlsl", "UpdateFocus", "PostProcessing/Focus");
		constants.Create("PostProcessing/FocusParameters");
		previous = render::CreateComputeTexture(1, 1, DXGI_FORMAT_R32_FLOAT, "DoF/Previous");
		current = render::CreateComputeTexture(1, 1, DXGI_FORMAT_R32_FLOAT, "DoF/Focus");
	}

	std::optional<SceneEffects::Focus::Input> SceneEffects::Focus::Target(bool console, bool editing)
	{
		RE::ObjectRefHandle handle;
		if (editing) {
			// LooksMenu can edit an NPC. Keep only a handle while resolving this frame.
			if (const auto* editor = RE::BGSChargenUtils::GetCurrent(); editor && editor->targetActor)
				handle = editor->targetActor->GetHandle();
			else if (auto* player = RE::PlayerCharacter::GetSingleton(); player && player->inLooksMenu)
				handle = player->GetHandle();
		} else if (const auto* dialogue = RE::MenuTopicManager::GetSingleton(); dialogue && dialogue->menuOpen)
			handle = dialogue->speaker ? dialogue->speaker : dialogue->lastSpeaker;
		else if (console) {
			handle = RE::Console::GetPickRef();
			if (!handle)
				handle = RE::Console::GetCurrentPickREFR();
		}
		const auto ref = handle.get();
		if (!ref || ref->IsDeleted() || ref->IsDisabled() || !ref->Is3DLoaded())
			return {};
		const auto camera = engine::GetCapturedWorldCameraRecord(render::GetFrameState().engineFrame);
		if (!camera)
			return {};
		// FO4 supplies a reference-specific look point and a camera relative to PosAdjust.
		const auto point = ref->GetLookingAtLocation();
		const auto origin = engine::CameraWorldOrigin(*camera);
		const float distance = std::hypot(point.x - origin.x, point.y - origin.y, point.z - origin.z) * 0.01428f;
		if (!std::isfinite(distance) || distance <= 0)
			return {};
		using namespace DirectX;
		const auto& offset = camera->PosAdjust;
		const auto pos = XMVectorSet(point.x - offset.x, point.y - offset.y, point.z - offset.z, 1);
		XMFLOAT4 clip;
		XMStoreFloat4(&clip, XMVector4Transform(pos, XMLoadFloat4x4(&camera->ViewProjectionUnjittered)));
		Input result{ {}, distance, false };
		if (clip.w > 0 && clip.z > 0 && std::abs(clip.x) <= clip.w && std::abs(clip.y) <= clip.w) {
			result.uv = { .5f + .5f * clip.x / clip.w, .5f - .5f * clip.y / clip.w };
			result.projected = true;
		}
		return result;
	}

	void SceneEffects::Focus::Read(ID3D11DeviceContext* ctx, UINT frame)
	{
		for (auto& sample : samples) {
			if (!sample.frame)
				continue;
			D3D11_MAPPED_SUBRESOURCE data{};
			const auto hr = ctx->Map(sample.texture.get(), 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &data);
			if (hr == DXGI_ERROR_WAS_STILL_DRAWING)
				continue;
			DX::ThrowIfFailed(hr);
			history.Complete(*sample.frame, *static_cast<const float*>(data.pData));
			ctx->Unmap(sample.texture.get(), 0);
			sample.frame.reset();
		}
		for (auto& sample : samples) {
			if (sample.frame)
				continue;
			if (!sample.texture) {
				auto desc = previous->desc;
				desc.BindFlags = 0;
				desc.Usage = D3D11_USAGE_STAGING;
				desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
				winrt::com_ptr<ID3D11Device> device;
				ctx->GetDevice(device.put());
				DX::ThrowIfFailed(device->CreateTexture2D(&desc, nullptr, sample.texture.put()));
			}
			ctx->CopyResource(sample.texture.get(), previous->resource.get());
			sample.frame = frame;
			break;
		}
	}

	ID3D11ShaderResourceView* SceneEffects::Focus::Update(ID3D11DeviceContext* ctx, const Settings& s, float dt, bool resized, bool readFocus)
	{
		const auto frame = render::GetFrameState();
		auto* depth = render::GetCinematicDepth(ctx);
		winrt::com_ptr<ID3D11Buffer> shared;
		ctx->PSGetConstantBuffers(render::kSharedDataSlot, 1, shared.put());
		const auto* ui = RE::UI::GetSingleton();
		const bool editing = ui && ui->GetMenuOpen("LooksMenu");
		const FocusFrame step{ frame.engineFrame, depth != nullptr, shared.get() != nullptr, resized, frame.HasReset(), editing != looksMenu };
		if (step.Skip())
			return nullptr;
		if (step.Reuse(last))
			return previous->srv.get();
		const bool reset = step.Reset(last);
		looksMenu = editing;
		if (reset || !s.targetFocus || !s.FollowGameCamera || editing)
			target.reset();
		Input input{ s.FocusCoord, s.ManualFocusPlane, s.AutoFocus && !s.targetFocus };
		if (s.targetFocus || editing) {
			if (auto found = Target(s.consoleSelection, editing))
				target = found;
			if (target)
				input = *target;
			else if (s.targetFocus && !s.FollowGameCamera)
				return nullptr;
		}
		const bool readback = readFocus || (s.physical_lens && s.FollowGameCamera);
		if (reset || !readback) {
			history.Reset(input.distance);
			for (auto& sample : samples)
				sample.frame.reset();
		}
		const engine::ComputeOMScope scope{ ctx, 2, 1, 1, 1 };
		render::ComputePasses passes{ ctx, render::kSharedDataSlot, shared.get() };
		const float speed = s.FocusBlend(dt);
		auto* cb = constants.Update({ input.uv, input.distance * .001f, speed, input.projected, reset || speed >= 1.f });
		ctx->CSSetConstantBuffers(0, 1, &cb);
		auto* sampler = render::GetLinearClampSampler();
		ctx->CSSetSamplers(0, 1, &sampler);
		passes.Run(shader.get(), { depth, previous->srv.get() }, { current->uav.get() }, 1, 1, 1, "DoF::Focus");
		previous.swap(current);
		last = frame.engineFrame;
		if (readback)
			Read(ctx, frame.engineFrame);
		return previous->srv.get();
	}
}
