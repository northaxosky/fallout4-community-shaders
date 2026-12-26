#include "DepthOfField.h"

#include "Log.h"
#include "Render/Annotation.h"
#include "Render/CanonicalDepth.h"
#include "Render/FrameState.h"
#include "Render/RenderExtents.h"
#include "Render/RendererContext.h"
#include "Render/SubstrateSlots.h"
#include "Utils/CSUtil.h"

#include <cmath>
#include <numbers>
#include <stdexcept>

namespace cs::features::post_processing
{
	DepthOfField::DepthOfField()
	{
		const auto compile = [](const char* entry, const char* rings = nullptr) {
			util::ShaderDefines defines;
			if (rings)
				defines.emplace_back("GATHER_RING_COUNT", rings);
			auto shader = util::CompileShaderAs<ID3D11ComputeShader>(L"Data\\Shaders\\PostProcessing\\DoF\\dof.cs.hlsl", defines, entry);
			if (!shader)
				throw std::runtime_error(std::format("Could not compile {}", entry));
			render::annotation::SetName(shader.get(), entry);
			return shader;
		};
		_circle = compile("CS_CalculateCoC");
		_down = compile("CS_Downsample");
		_legacyDown = compile("CS_DownsampleLegacy");
		_reduce = compile("CS_ReduceColorCoC");
		_reduceColor = compile("CS_ReduceColor");
		_flatten = compile("CS_CoCTileFlatten");
		_horizontal = compile("CS_CoCTileDilateH");
		_vertical = compile("CS_CoCTileDilateV");
		_farBlur = compile("CS_FarBlur");
		_nearBlur = compile("CS_NearBlur");
		_farGather = { compile("CS_FarGather", "4"), compile("CS_FarGather", "5") };
		_nearGather = { compile("CS_NearGather", "4"), compile("CS_NearGather", "5") };
		_postfilter = compile("CS_GatherPostfilter");
		_combine = compile("CS_Combiner");
		_smooth = compile("CS_PostSmoothing1");
		_finish = compile("CS_PostSmoothing2AndFocusing");
		winrt::com_ptr<ID3D11Device> device;
		_circle->GetDevice(device.put());
		D3D11_SAMPLER_DESC desc{};
		desc.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
		desc.AddressU = desc.AddressV = desc.AddressW = D3D11_TEXTURE_ADDRESS_MIRROR;
		desc.MaxAnisotropy = 1;
		desc.MaxLOD = D3D11_FLOAT32_MAX;
		DX::ThrowIfFailed(device->CreateSamplerState(&desc, _mirror.put()));
		render::annotation::SetName(_mirror.get(), "DoF/LinearMirror");
		_constants.Create("PostProcessing/DoF");
		_samples.CreateSRV();
		_samples.SetName("PostProcessing/Bokeh");
	}

	// Adapted from the shared DoF::UpdateProceduralBokehSamples. Both gather qualities use
	// the same five rings, with a different radius scale in the four-ring kernel.
	void DepthOfField::UpdateSamples(int bladeCount, float bladeRoundness)
	{
		bladeCount = std::clamp(bladeCount, 4, 16);
		const float roundness = std::clamp(bladeRoundness, 0.0f, 1.0f);
		if (bladeCount == _blades && roundness == _roundness)
			return;

		constexpr float pi = std::numbers::pi_v<float>;
		constexpr float tau = 2.0f * pi;
		const float sector = tau / float(bladeCount);
		const float circumRadius = std::sqrt((2.0f * pi) / (float(bladeCount) * std::sin(sector)));
		const float incircleRadius = circumRadius * std::cos(pi / float(bladeCount));
		auto boundaryRadius = [&](float angle) {
			const float edgeNormal = (std::floor(angle / sector) + 0.5f) * sector;
			const float alpha = std::remainder(angle - edgeNormal, sector);
			const float polygonRadius = incircleRadius / std::max(std::cos(alpha), 1e-4f);
			return std::lerp(polygonRadius, 1.0f, roundness);
		};

		// Linear interpolation between a regular polygon and a circle needs a small area correction at
		// intermediate roundness. Integrating the radial function keeps blur energy independent of UI.
		constexpr int integrationSteps = 2048;
		float twiceArea = 0.0f;
		for (int i = 0; i < integrationSteps; ++i) {
			const float angle = (float(i) + 0.5f) * tau / float(integrationSteps);
			const float radius = boundaryRadius(angle);
			twiceArea += radius * radius * tau / float(integrationSteps);
		}
		const float areaScale = std::sqrt((2.0f * pi) / std::max(twiceArea, 1e-4f));
		_area = areaScale;

		std::array<DirectX::XMFLOAT4, kSamples> samples{};
		int sampleIndex = 0;
		float maxRadius = 1.0f;
		for (int ring = 1; ring <= 5; ++ring) {
			const int samplesOnRing = ring * 8;
			// Leave half a sample footprint outside the last ring. This places the ring centers at
			// r/(ringCount+0.5), so bilinear footprints cover the aperture edge instead of piling their
			// centers directly onto it.
			const float ringRadius = float(ring) / 5.5f;
			const float angleOffset = (ring & 1) ? pi / float(samplesOnRing) : 0.0f;
			for (int i = 0; i < samplesOnRing; ++i) {
				const float angle = angleOffset + float(i) * tau / float(samplesOnRing);
				const float radius = ringRadius * boundaryRadius(angle) * areaScale;
				const float fourRingScale = ring <= 4 ? (5.5f / 4.5f) : 1.0f;
				maxRadius = std::max(maxRadius, radius * fourRingScale);
				samples[sampleIndex++] = {
					std::cos(angle) * radius,
					std::sin(angle) * radius,
					float(ring - 1) / 5.0f,
					ringRadius
				};
			}
		}

		_samples.Update(samples.data(), sizeof(samples));
		const float analyticMaxRadius = std::lerp(circumRadius, 1.0f, roundness) * areaScale;
		_radius = std::max(maxRadius, analyticMaxRadius);
		_blades = bladeCount;
		_roundness = roundness;
	}

	void DepthOfField::Resize(UINT w, UINT h, bool adaptive, bool smooth)
	{
		const auto hw = std::max(1u, w / 2), hh = std::max(1u, h / 2);
		const auto tw = (hw + 7) / 8, th = (hh + 7) / 8;
		constexpr auto color = DXGI_FORMAT_R16G16B16A16_FLOAT;
		constexpr auto coc = DXGI_FORMAT_R16_FLOAT;
		if (!_output || _output->desc.Width != w || _output->desc.Height != h) {
			_colors = {};
			_circles = {};
			_combined.reset();
			_smoothed.reset();
			_fullCoC = render::CreateComputeTexture(w, h, coc, "DoF/CoC");
			_halfCoC = render::CreateComputeTexture(hw, hh, coc, "DoF/HalfCoC");
			_pre = render::CreateComputeTexture(hw, hh, color, "DoF/Prefilter");
			_tile = render::CreateComputeTexture(tw, th, color, "DoF/Tile");
			_temp = render::CreateComputeTexture(tw, th, color, "DoF/Horizontal");
			_dilated = render::CreateComputeTexture(tw, th, color, "DoF/Dilated");
			_far = render::CreateComputeTexture(hw, hh, color, "DoF/Far");
			_near = render::CreateComputeTexture(hw, hh, color, "DoF/Near");
			_filtered = render::CreateComputeTexture(hw, hh, color, "DoF/Filtered");
			_output = render::CreateComputeTexture(w, h, color, "DoF/Output");
		}
		if (adaptive && !_colors.front()) {
			UINT x = hw, y = hh;
			for (UINT i = 0; i < _colors.size(); ++i) {
				x = (x + 1) / 2;
				y = (y + 1) / 2;
				_colors[i] = render::CreateComputeTexture(x, y, color, "DoF/ColourMip");
				_circles[i] = render::CreateComputeTexture(x, y, coc, "DoF/CoCMip");
			}
		}
		if (smooth && !_combined) {
			_combined = render::CreateComputeTexture(w, h, color, "DoF/Combined");
			_smoothed = render::CreateComputeTexture(w, h, color, "DoF/Smoothed");
		}
		if (!smooth) {
			_combined.reset();
			_smoothed.reset();
		}
	}

	ID3D11ShaderResourceView* DepthOfField::Draw(ID3D11DeviceContext* ctx, ID3D11ShaderResourceView* scene, const Settings& s, const CameraOptics& camera, ID3D11ShaderResourceView* focus, UINT w, UINT h)
	{
		const auto frame = render::GetFrameState();
		const auto output = render::GetRenderResolution().output;
		if (frame.mainOrLoading || output.width != w || output.height != h)
			return scene;
		auto* depth = render::GetCinematicDepth(ctx);
		winrt::com_ptr<ID3D11Buffer> shared;
		ctx->PSGetConstantBuffers(render::kSharedDataSlot, 1, shared.put());
		if (!depth || !shared)
			return scene;

		const bool adaptive = s.UseAdaptiveGather;
		const bool smooth = s.PostBlurSmoothing >= 0.01f;
		Resize(w, h, adaptive, smooth);
		static const std::filesystem::path shaders{ "Data/Shaders" };
		bool changed = false;
		try {
			changed = _mask.Update(ctx, s.ApertureShape(), s.BokehPath, shaders);
		} catch (const std::exception& e) {
			cs::log::Get("cs.feature.postprocessing")->warn("Using procedural bokeh. {}", e.what());
		}
		if (!_mask.view)
			UpdateSamples(static_cast<int>(camera.blades), s.BokehBladeRoundness);
		else if (changed) {
			_samples.Update(_mask.samples.data(), sizeof(_mask.samples));
			_blades = 0;  // Rebuild the procedural samples when the mask is removed.
			_area = 1;
			_radius = _mask.radius;
		}
		const float nearRadius = s.MaxNearCoCRadius * w * s.NearPlaneMaxBlur * _radius;
		constexpr float step = 16.0f * 0.70710678f;
		const UINT dilation = nearRadius > 0 ? std::min(48u, static_cast<UINT>(std::ceil(nearRadius / step)) + 1) : 0;
		auto* cb = _constants.Update({ 0, {}, 0,
			camera.focalLengthMM, camera.fNumber, s.FarPlaneMaxBlur, s.NearPlaneMaxBlur,
			s.BlurQuality, s.NearFarDistanceCompensation, s.BokehBusyFactor, s.HighlightBoost,
			s.PostBlurSmoothing, _mask.view ? s.ApertureShape() : 0u, s.HighlightShapeRotationAngle, s.PetzvalStrength,
			0, s.MaxNearCoCRadius, s.MaxFarCoCRadius, dilation,
			_tile->desc.Width, _tile->desc.Height, _pre->desc.Width, _pre->desc.Height,
			_mask.view ? 1u : 0u, _mask.view ? _mask.scale : 1.0f, _radius, dilation ? std::min(nearRadius, (dilation - 1) * step) : 0.0f,
			camera.blades, s.BokehBladeRoundness, _area, camera.sensorWidthMM });
		const engine::ComputeOMScope scope{ ctx, 8, 1, 4, 2 };
		render::ComputePasses passes{ ctx, render::kSharedDataSlot, shared.get() };
		ctx->CSSetConstantBuffers(1, 1, &cb);
		auto* sampler = _mirror.get();
		ctx->CSSetSamplers(0, 1, &sampler);

		// The upstream gather reads t0 through t19. ComputePasses restores engine bindings
		// above t7 and clears the read and write views between dependent dispatches.
		ID3D11ShaderResourceView* inputs[20]{};
		ID3D11UnorderedAccessView* outputs[4]{};
		const auto run = [&](const Shader& shader, const Texture& target, std::string_view name, UINT slot = 0) {
			outputs[slot] = target->uav.get();
			passes.Run(shader.get(), inputs, outputs, target->desc.Width, target->desc.Height, 8, name);
			std::ranges::fill(inputs, nullptr);
			std::ranges::fill(outputs, nullptr);
		};
		inputs[0] = scene;
		inputs[1] = focus;
		inputs[2] = depth;
		run(_circle, _fullCoC, "DoF::CoC", 2);
		inputs[0] = scene;
		inputs[3] = _fullCoC->srv.get();
		outputs[2] = _halfCoC->uav.get();
		run(adaptive ? _down : _legacyDown, _pre, "DoF::Downsample");
		const auto reduce = [&](bool nearLayer) {
			for (size_t i = 0; i < _colors.size(); ++i) {
				inputs[0] = (i ? _colors[i - 1] : nearLayer ? _far :
															  _pre)
				                ->srv.get();
				if (!nearLayer) {
					inputs[18] = (i ? _circles[i - 1] : _halfCoC)->srv.get();
					outputs[2] = _circles[i]->uav.get();
				}
				run(nearLayer ? _reduceColor : _reduce, _colors[i], "DoF::Reduce");
			}
		};
		if (adaptive)
			reduce(false);
		inputs[3] = _fullCoC->srv.get();
		run(_flatten, _tile, "DoF::Tile", 3);
		inputs[10] = _tile->srv.get();
		run(_horizontal, _temp, "DoF::Horizontal", 3);
		inputs[10] = _temp->srv.get();
		run(_vertical, _dilated, "DoF::Vertical", 3);

		const auto gather = [&](bool nearLayer) {
			inputs[0] = (nearLayer ? _far : _pre)->srv.get();
			inputs[8] = _mask.view.Get();
			inputs[9] = _halfCoC->srv.get();
			inputs[nearLayer ? 11 : 10] = (nearLayer ? _dilated : _tile)->srv.get();
			if (adaptive) {
				for (size_t i = 0; i < _colors.size(); ++i) {
					inputs[12 + i] = _colors[i]->srv.get();
					inputs[15 + i] = _circles[i]->srv.get();
				}
				inputs[19] = _samples.SRV();
			}
			const auto& shader = nearLayer ? (adaptive ? _nearGather[s.GatherQuality] : _nearBlur) :
			                                 (adaptive ? _farGather[s.GatherQuality] : _farBlur);
			run(shader, nearLayer ? _near : _far, nearLayer ? "DoF::Near" : "DoF::Far");
		};
		gather(false);
		if (adaptive)
			reduce(true);
		gather(true);
		inputs[0] = _far->srv.get();
		inputs[6] = _near->srv.get();
		outputs[3] = _pre->uav.get();
		run(_postfilter, _filtered, "DoF::Postfilter");
		inputs[0] = scene;
		inputs[3] = _fullCoC->srv.get();
		inputs[5] = _filtered->srv.get();
		inputs[6] = _pre->srv.get();
		run(_combine, smooth ? _combined : _output, "DoF::Combine");
		if (smooth) {
			inputs[0] = _combined->srv.get();
			inputs[3] = _fullCoC->srv.get();
			run(_smooth, _smoothed, "DoF::Smooth");
			inputs[0] = _combined->srv.get();
			inputs[3] = _fullCoC->srv.get();
			inputs[7] = _smoothed->srv.get();
			run(_finish, _output, "DoF::Finish");
		}
		return _output->srv.get();
	}
}
