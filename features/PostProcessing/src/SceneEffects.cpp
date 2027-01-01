#include "SceneEffects.h"

#include "Camera.h"
#include "Log.h"
#include "Render/FrameState.h"
#include "Render/RendererContext.h"
#include "Render/ScopedContextState.h"
#include "Render/ShaderInjection.h"
#include "Render/SharedData.h"
#include "Render/SubstrateSlots.h"
#include "Utils/ShaderCompile.h"
#include "World/Sky.h"

#include <cmath>
#include <format>
#include <stdexcept>

namespace cs::features::post_processing
{
	winrt::com_ptr<ID3D11ComputeShader> SceneEffects::Compile(ID3D11Device* a_device, const wchar_t* a_file, const char* a_entry, const char* a_name)
	{
		std::string error;
		const auto blob = util::CompileShaderToBlob(a_file, {}, "cs_5_0", a_entry, &error);
		if (!blob)
			throw std::runtime_error(std::format("{} compilation failed. {}", a_name, error));
		winrt::com_ptr<ID3D11ComputeShader> shader;
		DX::ThrowIfFailed(a_device->CreateComputeShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr, shader.put()));
		render::annotation::SetName(shader.get(), a_name);
		return shader;
	}

	namespace
	{
		float Luminance(float a_ev)
		{
			return std::exp2(a_ev - 3.0f);
		}
	}

	SceneEffects::SceneEffects(ID3D11Device* a_device)
	{
		constexpr auto histogram = L"Data\\Shaders\\PostProcessing\\HistogramAutoExposure\\histogram.cs.hlsl";
		_histogram = Compile(a_device, histogram, "CS_Histogram", "PostProcessing/Histogram");
		_average = Compile(a_device, histogram, "CS_Average", "PostProcessing/Average");
		try {
			DX::ThrowIfFailed(a_device->CreateSamplerState(&kBloomSampler, _bloomSampler.put()));
			CreateBloom(a_device);
		} catch (const std::exception& e) {
			cs::log::Get("cs.feature.postprocessing")->error("Custom bloom unavailable. {}", e.what());
			_bloomState = nullptr;
			// The lens also needs this border sampler when used on its own.
			if (!_bloomSampler) {
				_lensUnavailable = true;
				cs::log::Get("cs.feature.postprocessing")->warn("Physical lens needs the missing border sampler.");
			}
		}
		try {
			_local = std::make_unique<LocalExposure>(a_device);
		} catch (const std::exception& e) {
			cs::log::Get("cs.feature.postprocessing")->error("Local exposure unavailable. {}", e.what());
		}
		try {
			_flare = std::make_unique<Flare>(a_device);
		} catch (const std::exception& e) {
			cs::log::Get("cs.feature.postprocessing")->error("Lens flare unavailable. {}", e.what());
		}
		try {
			_motion = std::make_unique<MotionBlur>();
		} catch (const std::exception& e) {
			cs::log::Get("cs.feature.postprocessing")->error("Motion blur unavailable. {}", e.what());
		}
		try {
			_lensShape.Create("PostProcessing/LensShape");
			_vignette = Compile(a_device, L"Data\\Shaders\\FO4\\PostProcessing\\Vignette.cs.hlsl", "main", "PostProcessing/Vignette");
		} catch (const std::exception& e) {
			cs::log::Get("cs.feature.postprocessing")->warn("Vignette will run on the final draw. {}", e.what());
		}
		_meter.Create("PostProcessing/Meter");
		_bins.CreateUAV();
		_bins.SetName("PostProcessing/Bins");
		_adaptation.CreateUAV();
		_adaptation.CreateSRV();
		_adaptation.SetName("PostProcessing/Adaptation");

		// A missing telemetry buffer must never disable the effects.
		const D3D11_BUFFER_DESC desc{ .ByteWidth = sizeof(float), .Usage = D3D11_USAGE_STAGING, .CPUAccessFlags = D3D11_CPU_ACCESS_READ };
		if (SUCCEEDED(a_device->CreateBuffer(&desc, nullptr, _staging.put())))
			render::annotation::SetName(_staging.get(), "PostProcessing/MeterReadback");
	}

	void SceneEffects::CreateBloom(ID3D11Device* a_device)
	{
		_bloomState = render::CreateContextState(a_device);
		DX::ThrowIfFailed(_pyramid.CreateBlend(a_device));
		std::string error;
		const auto vertex = util::CompileShaderToBlob(L"Data\\Shaders\\PostProcessing\\fullscreen.hlsli", {}, "vs_5_0", "FullscreenTriangleVS", &error);
		if (!vertex)
			throw std::runtime_error("Bloom vertex shader compilation failed. " + error);
		DX::ThrowIfFailed(a_device->CreateVertexShader(vertex->GetBufferPointer(), vertex->GetBufferSize(), nullptr, _bloomVertex.put()));
		render::annotation::SetName(_bloomVertex.get(), "PostProcessing/BloomVertex");
		const auto pixel = [&](const wchar_t* path, const char* entry, const char* name, bool first = false) {
			std::vector<std::pair<const char*, const char*>> defines;
			if (first)
				defines.emplace_back("FIRST_MIP", "1");
			const auto blob = util::CompileShaderToBlob(path, defines, "ps_5_0", entry, &error);
			if (!blob)
				throw std::runtime_error(std::format("{} compilation failed. {}", name, error));
			winrt::com_ptr<ID3D11PixelShader> shader;
			DX::ThrowIfFailed(a_device->CreatePixelShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr, shader.put()));
			render::annotation::SetName(shader.get(), name);
			return shader;
		};
		constexpr auto bloom = L"Data\\Shaders\\PostProcessing\\CODBloom\\bloom.ps.hlsl";
		_pyramid.threshold = pixel(L"Data\\Shaders\\FO4\\PostProcessing\\BloomThreshold.ps.hlsl", "main", "PostProcessing/Threshold");
		_pyramid.first = pixel(bloom, "PS_Downsample", "PostProcessing/FirstMip", true);
		_pyramid.down = pixel(bloom, "PS_Downsample", "PostProcessing/Downsample");
		_pyramid.up = pixel(bloom, "PS_Upsample", "PostProcessing/Upsample");
		_bloom.Create("PostProcessing/Bloom");
		_coarsest.Create("PostProcessing/BloomCoarsest");

		UINT support = 0;
		constexpr UINT required = D3D11_FORMAT_SUPPORT_RENDER_TARGET | D3D11_FORMAT_SUPPORT_BLENDABLE | D3D11_FORMAT_SUPPORT_SHADER_SAMPLE | D3D11_FORMAT_SUPPORT_MIP;
		if (SUCCEEDED(a_device->CheckFormatSupport(DXGI_FORMAT_R11G11B10_FLOAT, &support)) && (support & required) == required)
			_format = DXGI_FORMAT_R11G11B10_FLOAT;
	}

	void SceneEffects::UseGameInputs(ID3D11DeviceContext* a_context) noexcept
	{
		LensImaging::Clear(a_context);
		BindLocal(a_context, nullptr);
		ID3D11ShaderResourceView* empty[render::kPostSceneSlot.count]{};
		ID3D11Buffer* constants = nullptr;
		engine::BindInjectionShaderResources(a_context, render::kPostSceneSlot, render::kPostSceneSlot.count, empty);
		engine::BindInjectionShaderResources(a_context, render::kPostInputsSlot, 2, empty);
		engine::BindInjectionConstantBuffers(a_context, render::kPostCompositeSlot, 1, &constants);
	}

	bool SceneEffects::Bind(ID3D11DeviceContext* a_context, const Settings& a_settings, render::Extent a_camera)
	{
		const auto frame = render::GetFrameState();
		if (!a_settings.camera_exposure && _exposure.load().mode)
			_exposure.store({});
		const bool local = _local && a_settings.UsesLocalExposure() && !frame.mainOrLoading;
		if (!local) {
			_localReady = false;
			_localActive = false;
		}
		const bool focus = a_settings.depth_of_field && !_focusUnavailable && !frame.mainOrLoading;
		if (!focus && _focus) {
			_history.rendered.reset();
			_focus.reset();
		}
		const bool highlights = a_settings.LensIntensity > 0 || a_settings.Diffraction;
		const bool lens = a_settings.physical_lens && (highlights || a_settings.ImageEffects) && !_lensUnavailable && !frame.mainOrLoading;
		_looksMenu = false;
		const bool resolve = focus || (lens && a_settings.FollowGameCamera && !_focusUnavailable);
		if (!lens && _lens) {
			_history.rendered.reset();
			_lens.reset();
		}
		if (!resolve) {
			_resolver.reset();
			_focusMetres = 0;
			_targetActive = false;
		}
		if (!lens || !a_settings.FollowGameCamera)
			_focusSamples = 0;
		if (!lens)
			_lensMetres = 0;
		const bool glare = a_settings.physical_glare && !_glareUnavailable &&
		                   (a_settings.GlareIntensity > 0 || PhysicalGlare::AnimatedPupil(a_settings));
		if ((!glare || a_settings.GlareIntensity <= 0) && _glare && _glare->Packed()) {
			_history.rendered.reset();
			_sceneViews[3] = nullptr;
			_glare->ReleaseTargets();
		}
		const bool flare = _flare && a_settings.lens_flare && a_settings.Intensity > 0;
		if (!flare && _flare) {
			if (_sceneViews[1])
				_history.rendered.reset();
			_flare->convolution.reset();
			_flare->bright.reset();
			_flare->reflections.reset();
			_flare->temp.reset();
			_flareGroups = 0;
		}
		if (_vignetted && (!a_settings.vignette || a_settings.Power <= 0.0f)) {
			_history.rendered.reset();
			_vignetted.reset();
		}
		const bool motion = _motion && a_settings.motion_blur && !frame.mainOrLoading;
		const bool customBloom = _bloomState && a_settings.custom_bloom;
		if (!customBloom && (_pyramid.levels[0].view || _pyramid.blocked)) {
			_inputs[0] = nullptr;
			_pyramid.ReleaseTargets();
			_history.rendered.reset();
		}
		if (!focus && !lens && !glare && !flare && !motion && !a_settings.UsesHistogram() && !customBloom && !local) {
			_history.Invalidate(frame.engineFrame, false);
			UseGameInputs(a_context);
			return false;
		}

		// The game and other injectors can replace CS b5 between the world pass and image space.
		winrt::com_ptr<ID3D11Buffer> shared;
		a_context->PSGetConstantBuffers(render::kSharedDataSlot, 1, shared.put());
		if (!shared) {
			_history.Invalidate(frame.engineFrame, a_settings.UsesHistogram());
			_localActive = false;
			UseGameInputs(a_context);
			return false;
		}
		winrt::com_ptr<ID3D11ShaderResourceView> scene;
		a_context->PSGetShaderResources(REX::FModule::IsRuntimeOG() ? 1 : 0, 1, scene.put());
		winrt::com_ptr<ID3D11Resource> resource;
		if (scene)
			scene->GetResource(resource.put());
		const auto texture = resource ? resource.try_as<ID3D11Texture2D>() : nullptr;
		D3D11_SHADER_RESOURCE_VIEW_DESC view{};
		if (scene)
			scene->GetDesc(&view);
		if (!texture || view.ViewDimension != D3D11_SRV_DIMENSION_TEXTURE2D || view.Texture2D.MostDetailedMip != 0) {
			_history.Invalidate(frame.engineFrame, a_settings.UsesHistogram());
			_localActive = false;
			UseGameInputs(a_context);
			return false;
		}

		D3D11_TEXTURE2D_DESC desc{};
		texture->GetDesc(&desc);
		const bool resized = _width != desc.Width || _height != desc.Height;
		const SceneHistory::Inputs inputs{
			reinterpret_cast<std::uintptr_t>(scene.get()), flare ? CompositeTarget(a_context, a_camera) : 0,
			local, customBloom, motion, focus, lens, glare, flare
		};
		// The caller's PS bindings are restored after every draw, including b13.
		// A cached draw also needs empty lens slots when no lens is active.
		LensImaging::Clear(a_context);
		if (!_history.Cached(frame.engineFrame, a_settings.UsesHistogram(), resized, inputs)) {
			_localReady = false;
			const auto meterStep = _history.Next(frame.engineFrame, a_settings.UsesHistogram(), resized, frame.HasReset());
			// Remove the previous PS reads before writing these textures again.
			BindLocal(a_context, nullptr);
			std::ranges::fill(_sceneViews, nullptr);
			engine::BindInjectionShaderResources(a_context, render::kPostSceneSlot, render::kPostSceneSlot.count, _sceneViews);
			_inputs[0] = _inputs[1] = nullptr;
			engine::BindInjectionShaderResources(a_context, render::kPostInputsSlot, 2, _inputs);
			if (resized) {
				_lens.reset();
				_vignetted.reset();
				_pyramid.ReleaseTargets();
				_width = desc.Width;
				_height = desc.Height;
			}
			_focusApplied = false;
			_targetActive = false;
			const auto* timer = RE::BSTimer::GetSingleton();
			const float dt = _history.Delta(frame.engineFrame, timer ? timer->realTimeDelta : 0.f);
			auto camera = Camera::ReadOptics(a_settings);
			auto* input = scene.get();
			float distance = a_settings.FollowGameCamera ? a_settings.ManualFocusPlane : a_settings.FocusDistanceM;
			if (resolve) {
				try {
					if (!_resolver) {
						winrt::com_ptr<ID3D11Device> device;
						a_context->GetDevice(device.put());
						_resolver = std::make_unique<Focus>(device.get());
					}
					_focusMetres = 0;
					if (auto* plane = _resolver->Update(a_context, a_settings, dt, resized, _focusRequested.exchange(false) || telemetry::pump::Enabled())) {
						if (_resolver->history.completed)
							_focusMetres = _resolver->history.metres;
						distance = a_settings.LensFocus(_resolver->history);
						_focusSamples = _resolver->history.completed;
						_targetActive = _resolver->target.has_value();
						_looksMenu = _resolver->looksMenu;
						if (focus) {
							if (!_focus) {
								winrt::com_ptr<ID3D11Device> device;
								a_context->GetDevice(device.put());
								_focus = std::make_unique<DepthOfField>(device.get());
							}
							auto optics = camera;
							optics.focalLengthMM = a_settings.FocusLength(camera.focalLengthMM, _resolver->looksMenu);
							input = _focus->Draw(a_context, input, a_settings, optics, plane, _width, _height);
						}
					}
					if (input != scene.get()) {
						_sceneViews[0] = input;
						_focusApplied = true;
					}
				} catch (const std::exception& e) {
					cs::log::Get("cs.feature.postprocessing")->error("Disabling depth of field for this session. {}", e.what());
					_focus.reset();
					_focusUnavailable = true;
				}
			}
			Update(a_context, shared.get(), input, a_settings, meterStep, inputs, dt, camera);
			_lensMetres = lens ? distance : 0.f;
			if (lens) {
				try {
					if (!_lens || _lens->HasHighlights() != highlights) {
						winrt::com_ptr<ID3D11Device> device;
						a_context->GetDevice(device.put());
						_lens = std::make_unique<LensImaging>(device.get(), _width, _height, highlights);
					}
					const LensSettings optics{ static_cast<int>(a_settings.LensPreset),
						a_settings.FollowGameCamera ? camera.fNumber : a_settings.LensFNumber,
						static_cast<int>(a_settings.FollowGameCamera ? camera.blades : a_settings.LensBlades),
						a_settings.FollowGameCamera ? camera.rotationDegrees : a_settings.LensRotation,
						distance,
						a_settings.FollowGameCamera ? 0.f : a_settings.ZoomPosition,
						a_settings.FollowGameCamera ? camera.focalLengthMM : 0.f,
						a_settings.FollowGameCamera ? camera.sensorWidthMM : 0.f,
						a_settings.FollowGameCamera ? a_settings.BokehBladeRoundness : 0.f };
					_lens->Draw(a_context, optics, a_settings, _sceneViews[0] ? _sceneViews[0] : input,
						{ _inputs[1], _meter.CB(), _localReady ? _local->constants.CB() : nullptr }, dt);
					_sceneViews[2] = _lens->Map();
				} catch (const std::exception& e) {
					cs::log::Get("cs.feature.postprocessing")->error("Disabling physical lens for this session. {}", e.what());
					_lens.reset();
					_lensUnavailable = true;
				}
			}
			if (glare) {
				try {
					if (!_glare)
						_glare = std::make_unique<PhysicalGlare>();
					_sceneViews[3] = _glare->Draw(a_context, _sceneViews[0] ? _sceneViews[0] : input, a_settings, camera, _width, _height, dt);
				} catch (const std::exception& e) {
					cs::log::Get("cs.feature.postprocessing")->error("Disabling physical glare for this session. {}", e.what());
					_glare.reset();
					_glareUnavailable = true;
				}
			}
			_localActive = _localReady && _local->hasBase;
			_history.Complete(frame.engineFrame, meterStep, inputs);
		}
		if (_lens)
			_lens->Bind(a_context);
		BindLocal(a_context, _localReady ? _local.get() : nullptr);
		auto* constants = _meter.CB();
		engine::BindInjectionConstantBuffers(a_context, render::kPostCompositeSlot, 1, &constants);
		engine::BindInjectionShaderResources(a_context, render::kPostSceneSlot, render::kPostSceneSlot.count, _sceneViews);
		engine::BindInjectionShaderResources(a_context, render::kPostInputsSlot, 2, _inputs);
		// Skyrim shares one sampler across local exposure, flare and physical optics,
		// in that order. Only a physical lens on its own uses a black border.
		if (_localReady || _sceneViews[1] || _lens) {
			auto* lensSampler = _localReady || _sceneViews[1] ? render::GetLinearClampSampler() : _bloomSampler.get();
			engine::BindInjectionSamplers(a_context, render::kLensSamplerSlot.first, 1, &lensSampler);
		}
		if (_inputs[0]) {
			auto* sampler = _bloomSampler.get();
			engine::BindInjectionSamplers(a_context, render::kBloomSamplerSlot.first, 1, &sampler);
		}
		return _focusApplied;
	}

	void SceneEffects::RestoreTarget(ID3D11DeviceContext* a_context)
	{
		// Camera::Draw normally grades off-screen. If the camera failed, ISHDR
		// runs on the native RTV instead. Only the flare coordinates change.
		if (_sceneViews[1] && _history.Retarget(CompositeTarget(a_context))) {
			_currentMeter.extent = _history.inputs.target;
			_meter.Update(_currentMeter);
		}
	}

	void SceneEffects::Update(ID3D11DeviceContext* a_context, ID3D11Buffer* a_shared, ID3D11ShaderResourceView* a_scene, const Settings& a_settings, SceneHistory::MeterStep a_meterStep, const SceneHistory::Inputs& a_inputs, float dt, const CameraOptics& a_optics)
	{
		const UINT levels = BloomLevels(render::MipChainLength(_width, _height, 9), a_settings.MipBlendFactor);
		const bool customBloom = a_inputs.bloom && !_pyramid.blocked;
		const bool blur = customBloom && levels > 1 && a_settings.BlendFactor > 0 && a_settings.bloom_scale > 0;
		if (!blur && _pyramid.levels[0].view)
			_pyramid.ReleaseTargets();
		const bool flare = a_inputs.flare;
		const bool camera = a_settings.camera_exposure != 0;
		const bool interior = !camera && a_settings.UsesHistogram() && engine::IsInterior();
		const auto range = camera ? a_settings.CameraRange(a_optics.fNumber) : a_settings.MeterRange(interior);
		const float compensation = camera ? (a_settings.camera_exposure == 1 ? a_settings.ExposureCompensationEV : 0.f) : a_settings.ExposureCompensation;
		const bool imageSpace = a_settings.UsesImageSpaceMeter(interior);
		auto& params = _currentMeter;
		params = {
			.area = camera && (a_settings.AdaptArea[0] == 0 || a_settings.AdaptArea[1] == 0) ? std::array{ 1.f, 1.f } : a_settings.AdaptArea,
			.range = { Luminance(range[0]), Luminance(range[1]) },
			.lerp = a_meterStep == SceneHistory::MeterStep::Reset ? 1.0f : 1.0f - std::exp(-dt * a_settings.AdaptSpeed),
			.compensation = std::exp2(compensation),
			.purkinjeStart = a_settings.PurkinjeStartEV,
			.purkinjeMax = a_settings.PurkinjeMaxEV,
			.purkinjeStrength = a_settings.PurkinjeStrength,
			.target = camera ? Settings::kCameraTarget : a_settings.UsesHistogram() ? 0.18f :
			                                                                          0.0f,
			.radius = customBloom ? a_settings.UpsampleRadius : 0.0f,
			.mix = blur ? a_settings.BlendFactor : 0.0f,
			.strength = camera ? 1.f : a_settings.histogram_strength,
			.imageSpace = imageSpace ? 1.0f : 0.0f,
			.extent = a_inputs.target,
			.flare = { a_settings.Tint[0], a_settings.Tint[1], a_settings.Tint[2], flare ? a_settings.Intensity : 0.0f }
		};
		const bool motion = a_inputs.motion;
		const bool vignette = _vignette && a_settings.vignette && a_settings.Power > 0.0f &&
		                      (blur || flare || a_settings.UsesHistogram() || a_inputs.local || motion || a_settings.physical_lens || a_settings.physical_glare);
		if (!blur && !flare && !a_settings.UsesHistogram() && !a_inputs.local && !motion && !vignette) {
			_meter.Update(params);
			return;
		}

		const engine::ComputeOMScope scope{ a_context, 4, 2, 2, 2 };
		render::ComputePasses passes{ a_context, render::kSharedDataSlot, a_shared };
		// DoF has already resolved. Meter, blur and extract highlights from the same vignetted scene as Skyrim.
		if (vignette) {
			try {
				if (!_vignetted)
					_vignetted = render::CreateComputeTexture(_width, _height, DXGI_FORMAT_R16G16B16A16_FLOAT, "PostProcessing/Vignette");
				const float width = static_cast<float>(_width), height = static_cast<float>(_height);
				auto* lens = _lensShape.Update({ { a_optics.vignetteRatio, height / width / a_settings.Anamorphism, a_settings.Power, 0.0f },
					{ 1.0f / width, 1.0f / height, 0.0f, 0.0f } });
				a_context->CSSetConstantBuffers(1, 1, &lens);
				passes.Run(_vignette.get(), { a_scene }, { _vignetted->uav.get() }, _width, _height, 8, "PostProcessing::Vignette");
				_sceneViews[0] = a_scene = _vignetted->srv.get();
				params.vignetteApplied = 1;
			} catch (const std::exception& e) {
				cs::log::Get("cs.feature.postprocessing")->warn("Vignette will run on the final draw. {}", e.what());
				_vignette = nullptr;
				_vignetted.reset();
			}
		}
		_meter.Update(params);
		if (a_inputs.local) {
			try {
				_local->Draw(a_context, passes, a_scene, a_settings, _width, _height);
				_localReady = true;
				if (_local->hasBase)
					++_localFrames;
			} catch (const std::exception& e) {
				cs::log::Get("cs.feature.postprocessing")->error("Disabling local exposure for this session. {}", e.what());
				_local.reset();
			}
		}
		if (a_meterStep != SceneHistory::MeterStep::Off) {
			_meterRange.store(range, std::memory_order_relaxed);
			_imageSpaceMeter.store(imageSpace, std::memory_order_relaxed);
			if (a_meterStep == SceneHistory::MeterStep::Reuse)
				_inputs[1] = _adaptation.SRV();
			else
				Measure(a_context, passes, a_scene, a_meterStep == SceneHistory::MeterStep::Reset);
			if (a_settings.camera_exposure)
				_exposure.store(a_settings.ReadExposure(a_optics.fNumber, _luminance.load()));
		}
		if (motion) {
			try {
				auto* result = _motion->Draw(a_context, passes, a_scene, a_settings, _width, _height);
				if (result != a_scene)
					_sceneViews[0] = a_scene = result;
			} catch (const std::exception& e) {
				cs::log::Get("cs.feature.postprocessing")->error("Disabling motion blur for this session. {}", e.what());
				_motion.reset();
			}
		}
		if (flare) {
			try {
				_sceneViews[1] = _flare->Draw(a_context, passes, a_scene, a_settings, a_optics, _width, _height);
				_flareGroups = _flare->groups;
			} catch (const std::exception& e) {
				cs::log::Get("cs.feature.postprocessing")->error("Disabling lens flare for this session. {}", e.what());
				_flare.reset();
				_flareGroups = 0;
			}
		}
		if (blur) {
			try {
				Blur(a_context, a_shared, a_scene, a_settings, levels);
			} catch (const std::exception& e) {
				if (_pyramid.blocked) {
					cs::log::Get("cs.feature.postprocessing")->warn("Bloom allocation failed at {}x{}. Using game bloom until resize or re-enable. {}", _width, _height, e.what());
				} else {
					cs::log::Get("cs.feature.postprocessing")->error("Disabling custom bloom for this session. {}", e.what());
					_bloomState = nullptr;
					_pyramid.ReleaseTargets();
				}
				// A zero radius selects the game's bloom in ISHDR, including this frame.
				params.radius = params.mix = 0;
				_meter.Update(params);
			}
		}
	}

	void SceneEffects::Measure(ID3D11DeviceContext* a_context, render::ComputePasses& a_passes, ID3D11ShaderResourceView* a_scene, bool a_reset)
	{
		if (a_reset) {
			const UINT zero[4]{};
			a_context->ClearUnorderedAccessViewUint(_bins.UAV(), zero);
			const float initial = 0.18f;
			a_context->UpdateSubresource(_adaptation.Resource(), 0, nullptr, &initial, 0, 0);
			_pending = false;
			_luminance = -1.f;
			++_resets;
		}
		auto* constants = _meter.CB();
		a_context->CSSetConstantBuffers(1, 1, &constants);
		// 32x32 threads, one jittered sample per 8x8 block. Average clears all bins.
		a_passes.Run(_histogram.get(), { a_scene }, { _bins.UAV() }, _width, _height, 256, "PostProcessing::Histogram");
		a_passes.Run(_average.get(), { nullptr }, { _bins.UAV(), _adaptation.UAV() }, 1, 1, 1, "PostProcessing::Average");
		_inputs[1] = _adaptation.SRV();
		++_measurements;
		const bool requested = _readRequested.exchange(false);
		if (_staging && (requested || _pending || telemetry::pump::Enabled()))
			ReadMeter(a_context, requested);
		else if (_luminance.load() >= 0)
			_luminance = -1.f;
	}

	void SceneEffects::ReadMeter(ID3D11DeviceContext* a_context, bool a_requested)
	{
		if (_pending) {
			D3D11_MAPPED_SUBRESOURCE mapped{};
			if (FAILED(a_context->Map(_staging.get(), 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &mapped)))
				return;
			_luminance = *static_cast<const float*>(mapped.pData);
			a_context->Unmap(_staging.get(), 0);
			_pending = false;
		}
		if (a_requested || (telemetry::pump::Enabled() && _measurements.load() % 15 == 1)) {
			a_context->CopyResource(_staging.get(), _adaptation.Resource());
			_pending = true;
		}
	}

	void SceneEffects::Blur(ID3D11DeviceContext* a_context, ID3D11Buffer* a_shared, ID3D11ShaderResourceView* a_scene, const Settings& a_settings, UINT a_levels)
	{
		const render::annotation::ScopedEvent event{ "PostProcessing::Bloom" };
		if (!_pyramid.levels[0].view) {
			winrt::com_ptr<ID3D11Device> device;
			a_context->GetDevice(device.put());
			DX::ThrowIfFailed(_pyramid.Resize(device.get(), _width, _height, render::MipChainLength(_width, _height, 9), _format));
			for (UINT i = 0; i < _pyramid.levels.size() && _pyramid.levels[i].view; ++i) {
				render::annotation::SetName(_pyramid.levels[i].view.get(), std::format("PostProcessing/BloomMip{}", i));
				render::annotation::SetName(_pyramid.levels[i].target.get(), std::format("PostProcessing/BloomTarget{}", i));
			}
		}

		// Only the first upsample needs the deepest weight. The other mips have already been blended.
		Bloom values{ Luminance(a_settings.Threshold), a_settings.UpsampleRadius, 1, 1 };
		auto* common = _bloom.Update(values);
		values.coarse = a_settings.MipBlendFactor[a_levels - 2];
		auto* deepest = _coarsest.Update(values);

		const render::ScopedContextState state{ a_context, _bloomState.get() };
		if (!state.IsActive())
			throw std::runtime_error("Bloom context swap failed");
		a_context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
		a_context->VSSetShader(_bloomVertex.get(), nullptr, 0);
		auto* sampler = _bloomSampler.get();
		a_context->PSSetSamplers(0, 1, &sampler);
		a_context->PSSetConstantBuffers(render::kSharedDataSlot, 1, &a_shared);
		DX::ThrowIfFailed(_pyramid.Draw(a_context, a_scene, common, deepest, a_settings.MipBlendFactor, a_levels));
		_inputs[0] = _pyramid.levels[1].view.get();
		++_bloomFrames;
	}

	FeatureDebugTexture SceneEffects::Preview(Buffer buffer) const
	{
		if (!_history.rendered)
			return {};
		ID3D11ShaderResourceView* view = nullptr;
		switch (buffer) {
		case Buffer::Luminance:
			return LogLuminance();
		case Buffer::BloomSource:
		case Buffer::Bloom:
			if (_inputs[0]) {
				// Both views share one allocation. Show the selected mip's dimensions.
				const auto& level = _pyramid.levels[buffer == Buffer::Bloom ? 1 : 0];
				return { level.view.get(), static_cast<UINT>(level.viewport.Width), static_cast<UINT>(level.viewport.Height) };
			}
			break;
		case Buffer::CoC:
			view = _focusApplied ? _focus->CircleOfConfusion() : nullptr;
			break;
		case Buffer::NearField:
			view = _focusApplied ? _focus->NearLayer() : nullptr;
			break;
		case Buffer::FarField:
			view = _focusApplied ? _focus->FarLayer() : nullptr;
			break;
		case Buffer::DepthBlur:
			view = _focusApplied ? _focus->Output() : nullptr;
			break;
		case Buffer::FlareSource:
			view = _sceneViews[1] ? _flare->bright->srv.get() : nullptr;
			break;
		case Buffer::FlareBlur:
			view = _sceneViews[1] && _flare->blurred ? _flare->temp->srv.get() : nullptr;
			break;
		case Buffer::FlareFFT:
			view = _sceneViews[1] && _flare->groups ? _flare->convolution->Convolved() : nullptr;
			break;
		case Buffer::Reflections:
			view = _sceneViews[1];
			break;
		case Buffer::PackedGlare:
			view = _sceneViews[3] ? _glare->Packed() : nullptr;
			break;
		case Buffer::Glare:
			view = _sceneViews[3];
			break;
		}
		if (!view)
			return { .unavailableText = "This pass is inactive." };
		winrt::com_ptr<ID3D11Resource> resource;
		view->GetResource(resource.put());
		D3D11_TEXTURE2D_DESC desc{};
		const auto texture = resource.try_as<ID3D11Texture2D>();
		if (!texture)
			return {};
		texture->GetDesc(&desc);
		return { view, desc.Width, desc.Height };
	}

	void SceneEffects::CollectTelemetry(telemetry::Sink& a_sink) const
	{
		a_sink.Field("flare_fft_groups", _flareGroups.load());
		a_sink.Field("lens_focus_m", static_cast<double>(_lensMetres.load()));
		a_sink.Field("focus_plane_m", double(_focusMetres.load()));
		a_sink.Field("focus_target", _targetActive.load());
		a_sink.Field("focus_looks_menu", _looksMenu.load());
		a_sink.Field("focus_sample_frame", _focusSamples.load());
		a_sink.Field("bloom_frames", _bloomFrames.load());
		a_sink.Field("local_frames", _localFrames.load());
		a_sink.Field("local_active", _localActive.load());
		a_sink.Field("meter_frames", _measurements.load());
		a_sink.Field("meter_resets", _resets.load());
		const bool imageSpace = _imageSpaceMeter.load(std::memory_order_relaxed);
		a_sink.Field("last_meter_image_space", imageSpace);
		if (!imageSpace) {
			const auto range = _meterRange.load(std::memory_order_relaxed);
			a_sink.Field("meter_min_ev", static_cast<double>(range[0]));
			a_sink.Field("meter_max_ev", static_cast<double>(range[1]));
		}
		if (const auto reading = _exposure.load(); reading.mode) {
			a_sink.Field("camera_iso", double(reading.iso));
			a_sink.Field("camera_ev100", double(reading.ev100));
			a_sink.Field("camera_gain", double(reading.Gain()));
			a_sink.Field("iso_limit", reading.limit);
		}
		if (const float luminance = _luminance.load(); luminance >= 0)
			a_sink.Field("adapted_luminance", double(luminance));
	}
}
