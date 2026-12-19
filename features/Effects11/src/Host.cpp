#include "Host.h"
#include "RE/I/ImageSpaceBaseData.h"
#include "Render/Extent.h"
#include "Render/SharedDataLayout.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace cs::features::effects
{
	bool DropScene::Capture(ID3D11DeviceContext* a_context, View* a_source, UINT a_width, UINT a_height, std::uint64_t a_frame)
	{
		_frame = UINT64_MAX;
		if (!a_context || !a_source || !a_width || !a_height)
			return false;
		D3D11_SHADER_RESOURCE_VIEW_DESC view{};
		a_source->GetDesc(&view);
		if (view.ViewDimension != D3D11_SRV_DIMENSION_TEXTURE2D || view.Texture2D.MostDetailedMip != 0)
			return false;
		winrt::com_ptr<ID3D11Resource> resource;
		a_source->GetResource(resource.put());
		const auto source = resource.try_as<ID3D11Texture2D>();
		if (!source || source.get() == _texture.get())
			return false;
		D3D11_TEXTURE2D_DESC desc{}, current{};
		source->GetDesc(&desc);
		if (desc.SampleDesc.Count != 1 || desc.ArraySize != 1 || a_width > desc.Width || a_height > desc.Height)
			return false;
		if (_texture)
			_texture->GetDesc(&current);
		if (current.Width != a_width || current.Height != a_height || current.Format != view.Format) {
			winrt::com_ptr<ID3D11Device> device;
			a_context->GetDevice(device.put());
			D3D11_TEXTURE2D_DESC copy{ a_width, a_height, 1, 1, view.Format, { 1, 0 }, D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE };
			winrt::com_ptr<ID3D11Texture2D> texture;
			winrt::com_ptr<View> input;
			if (FAILED(device->CreateTexture2D(&copy, nullptr, texture.put())) ||
				FAILED(device->CreateShaderResourceView(texture.get(), nullptr, input.put())))
				return false;
			_texture = std::move(texture);
			_view = std::move(input);
		}
		const D3D11_BOX box{ 0, 0, 0, a_width, a_height, 1 };
		a_context->CopySubresourceRegion(_texture.get(), 0, 0, 0, 0, source.get(), 0, &box);
		_frame = a_frame;
		return true;
	}

	void Cursor::Update(float x, float y, float width, float height, unsigned down, unsigned pressed)
	{
		position[2] = position[3] = 0;
		if (!(width > 0 && height > 0) || !std::isfinite(x) || !std::isfinite(y))
			return;
		position = { std::clamp(x / width, 0.f, 1.f), std::clamp(y / height, 0.f, 1.f), 1, static_cast<float>(down & 7) };
		if (pressed & 1)
			std::copy_n(position.begin(), 2, clicks.begin());
		if (pressed & 2)
			std::copy_n(position.begin(), 2, clicks.begin() + 2);
	}

	void Frame::SetImageSpace(const RE::ImageSpaceBaseData& a_data, float a_widthRatio, float a_heightRatio)
	{
		const auto& hdr = a_data.hdrData;
		const auto& cinematic = a_data.cinematicData;
		const auto& tint = a_data.tintData;
		params[1] = { hdr.autoExposureMax, hdr.autoExposureMin, hdr.middleGray, hdr.tonemapE };
		params[2] = { cinematic.saturation, 0, cinematic.contrast, cinematic.brightness };
		params[3] = { tint.color.red, tint.color.green, tint.color.blue, tint.amount };
		// OG presets read zw, whereas NG and AE use xy. ISHDR applies the fade after the preset.
		params[4] = { a_widthRatio, a_heightRatio, a_widthRatio, a_heightRatio };
		// FO4 presets use row six to mix bloom from the active image space.
		params[6] = { hdr.bloomThreshold, hdr.bloomScale, 1, 1 };
	}

	void Frame::SetCamera(const engine::WorldCameraRecord& a_record)
	{
		// The shared buffer has already transposed FO4's matrices for column-vector shaders.
		const auto packed = render::PackFrameData(a_record, { 1, 1 }, { 1, 1 }, 0);
		auto& columns = camera.emplace();
		for (unsigned i = 0; i < 3; ++i)
			std::copy_n(packed.CameraViewInverse.m[i], 4, columns[i].begin());
		for (unsigned i = 0; i < 4; ++i) {
			std::copy_n(packed.CameraViewProj.m[i], 4, columns[3 + i].begin());
			std::copy_n(packed.CameraViewProjInverse.m[i], 4, columns[7 + i].begin());
		}
	}

	void Frame::SetSun(const engine::WorldCameraRecord& a_record, const Vector& a_disc)
	{
		lightParameters = {};
		if (!(a_disc[3] > 0) || !std::isfinite(a_disc[3]))
			return;
		// FO4 stores the untransposed row-vector matrix. Project a direction, ignoring camera translation.
		using namespace DirectX;
		const auto clip = XMVector4Transform(XMVectorSet(a_disc[0], a_disc[1], a_disc[2], 0),
			XMLoadFloat4x4(&a_record.ViewProjectionUnjittered));
		const float w = XMVectorGetW(clip);
		if (!(w > 0) || !std::isfinite(w))
			return;
		const float x = XMVectorGetX(clip) / w;
		const float y = XMVectorGetY(clip) / w;
		if (std::isfinite(x) && std::isfinite(y))
			lightParameters = { x, y, 0, std::min(a_disc[3], 1.f) };
	}

	Host::Host(ID3D11Device* a_device, const std::filesystem::path& a_root, const std::filesystem::path& a_correction, const Ini& a_changes) :
		preset(a_root, a_changes), _correction(a_device, a_correction)
	{
		_device.copy_from(a_device);
		CheckResult(a_device->CreateDeferredContext(0, _commands.put()));
		for (const auto& file : preset.stages) {
			auto& stage = stages.emplace_back(a_device, preset.folder / file, a_changes,
				file == "enbeffect.fx" ? preset.correction : ColorCorrection{}, preset.weatherSettings);
			needsCamera |= !stage.camera.empty();
			needsSun |= stage.effect->GetVariableByName("LightParameters")->IsValid();
			stage.LoadWeather(preset);
		}

		constexpr float quad[][5]{
			{ -1, -1, 0, 0, 1 }, { -1, 1, 0, 0, 0 },
			{ 1, -1, 0, 1, 1 }, { 1, 1, 0, 1, 0 }
		};
		const D3D11_BUFFER_DESC desc{ sizeof(quad), D3D11_USAGE_IMMUTABLE, D3D11_BIND_VERTEX_BUFFER };
		const D3D11_SUBRESOURCE_DATA data{ quad };
		CheckResult(a_device->CreateBuffer(&desc, &data, _quad.put()));
		D3D11_RASTERIZER_DESC raster{};
		raster.FillMode = D3D11_FILL_SOLID;
		raster.CullMode = D3D11_CULL_NONE;
		raster.DepthClipEnable = TRUE;
		CheckResult(a_device->CreateRasterizerState(&raster, _raster.put()));
	}

	Surface& Host::Target(const std::string& a_key, UINT a_size, DXGI_FORMAT a_format, UINT a_height)
	{
		auto& target = _targets[a_key];
		const UINT width = a_size ? a_size : _width;
		const UINT height = a_height ? a_height : (a_size ? a_size : _height);
		if (!target.rtv || target.width != width || target.height != height) {
			target = {};
			target.width = width;
			target.height = height;
			D3D11_TEXTURE2D_DESC desc{};
			desc.Width = target.width;
			desc.Height = target.height;
			desc.MipLevels = desc.ArraySize = desc.SampleDesc.Count = 1;
			desc.Format = a_format;
			if (a_key == "Downsample") {
				desc.MipLevels = 3;
				desc.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;
			}
			desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
			winrt::com_ptr<ID3D11Texture2D> texture;
			CheckResult(_device->CreateTexture2D(&desc, nullptr, texture.put()));
			D3D11_SHADER_RESOURCE_VIEW_DESC view{};
			view.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
			view.Format = desc.Format;
			view.Texture2D.MipLevels = 1;
			CheckResult(_device->CreateShaderResourceView(texture.get(), &view, target.srv.put()));
			if (desc.MipLevels > 1) {
				CheckResult(_device->CreateShaderResourceView(texture.get(), nullptr, target.mips.put()));
				view.Texture2D.MostDetailedMip = 2;
				CheckResult(_device->CreateShaderResourceView(texture.get(), &view, target.blurry.put()));
			}
			CheckResult(_device->CreateRenderTargetView(texture.get(), nullptr, target.rtv.put()));
			constexpr float zero[4]{};
			_commands->ClearRenderTargetView(target.rtv.get(), zero);
		}
		return target;
	}

	void Host::DrawTechnique(const Stage& a_stage, const Draw& a_draw, Surface& a_output)
	{
		const float width = static_cast<float>(a_output.width);
		const float height = static_cast<float>(a_output.height);
		a_stage.Set("ScreenSize", { width, 1 / width, width / height, height / width });
		const D3D11_VIEWPORT viewport{ 0, 0, width, height, 0, 1 };
		auto* rtv = a_output.rtv.get();
		_commands->OMSetRenderTargets(1, &rtv, nullptr);
		_commands->RSSetViewports(1, &viewport);
		_commands->RSSetState(_raster.get());
		_commands->OMSetBlendState(nullptr, nullptr, UINT_MAX);
		for (UINT i = 0; i < a_draw.layouts.size(); ++i) {
			_commands->IASetInputLayout(a_draw.layouts[i].get());
			CheckResult(a_draw.technique->GetPassByIndex(i)->Apply(0, _commands.get()));
			_commands->Draw(4, 0);
		}
		_commands->OMSetRenderTargets(0, nullptr, nullptr);
	}

	View* Host::GameBloom(View* a_input, const Vector& a_ratio)
	{
		if (a_ratio[0] >= 1 && a_ratio[1] >= 1)
			return a_input;
		D3D11_SHADER_RESOURCE_VIEW_DESC view{};
		a_input->GetDesc(&view);
		if (view.ViewDimension != D3D11_SRV_DIMENSION_TEXTURE2D)
			return a_input;
		winrt::com_ptr<ID3D11Resource> resource;
		a_input->GetResource(resource.put());
		D3D11_TEXTURE2D_DESC desc{};
		const auto texture = resource.try_as<ID3D11Texture2D>();
		if (!texture)
			return a_input;
		texture->GetDesc(&desc);
		const UINT width = std::max(1u, desc.Width >> view.Texture2D.MostDetailedMip);
		const UINT height = std::max(1u, desc.Height >> view.Texture2D.MostDetailedMip);
		const auto x = render::ScaledExtent(width, a_ratio[0]);
		const auto y = render::ScaledExtent(height, a_ratio[1]);
		if (!x || !y || (x == width && y == height))
			return a_input;

		// A clamp sampler stops at the allocation edge, not the scaled viewport.
		// Extend the last active texels in a private copy. Keep the game's UV scale.
		auto& padded = Target("GameBloom", width, DXGI_FORMAT_R16G16B16A16_FLOAT, height);
		_correction.Resource("TextureColor", a_input);
		_correction.Set("BloomEdge", { static_cast<float>(x - 1), static_cast<float>(y - 1) });
		DrawTechnique(_correction, _correction.choices.at(2).draws.front(), padded);
		_correction.Resource("TextureColor", nullptr);
		return padded.srv.get();
	}

	bool Host::NeedsDepth() const
	{
		for (const auto& stage : stages) {
			for (const auto& [name, helper] : stage.helpers)
				if (helper.needsDepth)
					return true;
			for (const auto& draw : stage.choices.at(stage.selected).draws)
				if (draw.needsDepth && stage.Enabled(draw))
					return true;
		}
		return false;
	}

	View* Host::RenderTonemap(ID3D11DeviceContext* a_context, View* a_depth, const Frame& a_frame, bool a_og)
	{
		// ISHDR swaps the scene and bloom slots on OG. The luminance texture stays at t2.
		View* inputs[3]{};
		a_context->PSGetShaderResources(0, 3, inputs);
		winrt::com_ptr<View> scene, bloom, adaptation;
		scene.attach(inputs[a_og ? 1 : 0]);
		bloom.attach(inputs[a_og ? 0 : 1]);
		adaptation.attach(inputs[2]);
		return Render(a_context, scene.get(), a_depth, a_frame, bloom.get(), adaptation.get());
	}

	View* Host::Render(ID3D11DeviceContext* a_context, View* a_scene, View* a_depth, const Frame& a_frame,
		View* a_bloom, View* a_adaptation)
	{
		if (!a_scene || (!a_depth && NeedsDepth()) || (needsCamera && !a_frame.camera) || (preset.originalBloom && !a_bloom) ||
			(preset.originalAdaptation && !a_adaptation))
			return nullptr;
		D3D11_SHADER_RESOURCE_VIEW_DESC view{};
		a_scene->GetDesc(&view);
		if (view.ViewDimension != D3D11_SRV_DIMENSION_TEXTURE2D || view.Texture2D.MostDetailedMip != 0)
			return nullptr;
		winrt::com_ptr<ID3D11Resource> resource;
		a_scene->GetResource(resource.put());
		D3D11_TEXTURE2D_DESC desc{};
		auto texture = resource.try_as<ID3D11Texture2D>();
		if (!texture)
			return nullptr;
		texture->GetDesc(&desc);
		const bool resized = _width != desc.Width || _height != desc.Height;
		if (!resized && _lastFrame == a_frame.number)
			return _lastOutput;
		const bool reset = resized || a_frame.reset || !_lastFrame || *_lastFrame + 1 != a_frame.number;
		if (resized) {
			_sides.fill(nullptr);
			_targets.clear();
			_width = desc.Width;
			_height = desc.Height;
		}

		// Side targets can hold history too, such as the previous frame's lens droplets.
		if (reset && !resized) {
			constexpr float clear[4]{};
			for (const auto* side : _sides)
				if (side)
					_commands->ClearRenderTargetView(side->rtv.get(), clear);
		}

		// Record the whole chain away from the engine context. Only submit a complete frame.
		const UINT stride = 5 * sizeof(float), offset = 0;
		auto* buffer = _quad.get();
		_commands->IASetVertexBuffers(0, 1, &buffer, &stride, &offset);
		_commands->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
		auto& original = Target("Original");
		_correction.Resource("TextureColor", a_scene);
		_correction.Set("GammaCurve", { preset.gamma });
		_correction.Set("Brightness", { preset.brightness });
		DrawTechnique(_correction, _correction.choices.at(1).draws.front(), original);
		_correction.Resource("TextureColor", nullptr);

		auto env = preset.Evaluate(a_frame);
		// A new exposure history has no valid previous luminance to interpolate from.
		if (reset)
			env.adaptation[3] = 1;
		auto rows = a_frame.params;
		// Custom bloom fills its own 1024-square target, even at a lower scene resolution.
		if (!preset.originalBloom)
			rows[4] = { 1, 1, 1, 1 };
		View* color = original.srv.get();
		View* bloom = preset.originalBloom ? GameBloom(a_bloom, rows[4]) : nullptr;
		View* lens = nullptr;
		View* adaptation = preset.originalAdaptation ? a_adaptation : nullptr;
		View* aperture = nullptr;
		Surface* downsample = nullptr;
		const auto history = [&](const char* key, float neutral) -> View* {
			auto& previous = Target(key, 1, DXGI_FORMAT_R32_FLOAT);
			if (reset) {
				const float clear[]{ neutral, neutral, neutral, neutral };
				_commands->ClearRenderTargetView(previous.rtv.get(), clear);
			}
			return previous.srv.get();
		};
		if (std::ranges::find(preset.stages, "enbadaptation.fx") != preset.stages.end())
			adaptation = history(_swap ? "Adapt0" : "Adapt1", 1);
		for (const auto& stage : stages) {
			const bool meter = stage.file == "enbadaptation.fx";
			const bool glow = stage.file == "enbbloom.fx";
			const bool flare = stage.file == "enblens.fx";
			const bool sdr = stage.file == "enbeffectpostpass.fx" || stage.file == "enbeffect.fx";
			if ((glow || flare || meter) && !downsample) {
				downsample = &Target("Downsample", 1024, DXGI_FORMAT_R11G11B10_FLOAT);
				_correction.Resource("TextureColor", color);
				DrawTechnique(_correction, _correction.choices.at(0).draws.front(), *downsample);
				_commands->GenerateMips(downsample->mips.get());
				_correction.Resource("TextureColor", nullptr);
			}
			for (const auto& [variable, index] : stage.camera)
				CheckResult(variable->SetFloatVector((*a_frame.camera)[index].data()));
			stage.UpdateWeather(env, a_frame.interior);
			stage.Set("Timer", a_frame.timer);
			stage.Set("tempInfo1", a_frame.cursor.position);
			stage.Set("tempInfo2", a_frame.cursor.clicks);
			stage.Set("LightParameters", a_frame.lightParameters);
			stage.Set("Weather", env.weather);
			stage.Set("WeatherAndTime", env.weather);
			stage.Set("TimeOfDay1", env.time1);
			stage.Set("TimeOfDay2", env.time2);
			stage.Set("ENightDayFactor", { env.daylight });
			stage.Set("EInteriorFactor", { a_frame.interior ? 1.0f : 0.0f });
			stage.Set("BloomSize", { 1024, 1.0f / 1024, 1, 1 });
			stage.Set("AdaptiveQuality", {});
			stage.Set("FieldOfView", { a_frame.fieldOfView });
			for (const char* name : { "tempF1", "tempF2", "tempF3" })
				stage.Set(name, { 1, 1, 1, 1 });
			stage.Set("ENBParams01", env.amounts);
			if (stage.file == "enbeffect.fx")
				stage.Set("FO4FadeAmount", { a_frame.fadeAmount });
			stage.Set("DofParameters", reset ? Vector{ 0, 0, 1, 1 } : env.focus);
			stage.Set("AdaptationParameters", env.adaptation);
			if (auto* params = stage.effect->GetVariableByName("Params01"); params->IsValid()) {
				D3DX11_EFFECT_TYPE_DESC type{};
				CheckResult(params->GetType()->GetDesc(&type));
				if (type.Type == D3D_SVT_FLOAT && type.Columns == 4 && type.Rows == 1 && type.Elements)
					CheckResult(params->SetRawValue(rows.data(), 0, std::min(type.Elements, 7u) * 16));
			}
			stage.Resource("TextureDepth", a_depth);
			stage.Resource("TextureOriginal", color);
			stage.Resource("TextureDownsampled", downsample ? downsample->srv.get() : nullptr);
			stage.Resource("TextureBloom", bloom);
			stage.Resource("TextureLens", lens);
			stage.Resource("TextureAdaptation", adaptation);
			const auto helper = [&](const char* name, const char* target, UINT size) -> View* {
				const auto it = stage.helpers.find(name);
				if (it == stage.helpers.end())
					return nullptr;
				auto& surface = Target(target, size, DXGI_FORMAT_R32_FLOAT);
				DrawTechnique(stage, it->second, surface);
				return surface.srv.get();
			};
			stage.Resource("TextureColor", color);
			if (stage.file == "enbdepthoffield.fx") {
				stage.Resource("TexturePrevious", history(_swap ? "Aperture0" : "Aperture1", 0));
				aperture = helper("Aperture", _swap ? "Aperture1" : "Aperture0", 1);
				stage.Resource("TextureAperture", aperture);
				auto* focus = helper("ReadFocus", "FocusSample", 16);
				stage.Resource("TextureCurrent", focus);
				stage.Resource("TexturePrevious", history(_swap ? "Focus0" : "Focus1", 0));
				stage.Resource("TextureFocus", helper("Focus", _swap ? "Focus1" : "Focus0", 1));
			}
			stage.Resource("TextureAperture", aperture);
			if (meter) {
				stage.Resource("TextureCurrent", downsample->blurry.get());
				if (auto* current = helper("Downsample", "MeterSample", 16))
					stage.Resource("TextureCurrent", current);
				stage.Resource("TexturePrevious", adaptation);
			}
			const auto& choice = stage.choices.at(stage.selected);
			View* input = (glow || flare) ? downsample->srv.get() : color;
			Surface* output = nullptr;
			const auto format = meter ? DXGI_FORMAT_R32_FLOAT : sdr ? DXGI_FORMAT_R10G10B10A2_UNORM :
			                                                          DXGI_FORMAT_R16G16B16A16_FLOAT;
			const UINT size = glow ? 1024 : meter ? 1 :
			                                        0;
			const char* key = meter ? (_swap ? "Adapt1" : "Adapt0") : glow ? "Bloom" :
			                                                      flare    ? "Lens" :
			                                                      sdr      ? "SDR" :
			                                                                 "HDR";
			const char* alternate = meter ? "MeterTemp" : glow ? "BloomTemp" :
			                                          flare    ? "LensTemp" :
			                                          sdr      ? "SDRTemp" :
			                                                     "HDRTemp";
			for (const auto& draw : choice.draws) {
				if (!stage.Enabled(draw))
					continue;
				Surface* side = nullptr;
				if (draw.output) {
					const auto& spec = kSideTargets[*draw.output];
					auto& cached = _sides[*draw.output];
					if (!cached)
						cached = &Target(spec.name, spec.size, spec.format);
					side = cached;
				}
				// Effects11 retains variable values between passes. A previous input can now be the output.
				for (const auto& [index, variable] : draw.sideBindings) {
					const auto* source = _sides[index];
					CheckResult(variable->SetResource(source && source != side ? source->srv.get() : nullptr));
				}
				stage.Resource("TextureColor", input);
				if (!draw.target.empty()) {
					if (!side)
						throw std::runtime_error("Unsupported RenderTarget " + draw.target);
					DrawTechnique(stage, draw, *side);
					continue;
				}
				auto& first = Target(key, size, format);
				// A later pass may still sample the stage's original input.
				output = &first;
				if (first.srv.get() == input || first.srv.get() == color)
					output = &Target(alternate, size, format);
				if (output->srv.get() == input || output->srv.get() == color)
					output = &Target(sdr ? "SDROriginalTemp" : "HDROriginalTemp", size, format);
				DrawTechnique(stage, draw, *output);
				input = output->srv.get();
			}
			stage.Resource("TextureDepth", nullptr);
			stage.Resource("TextureBloom", nullptr);
			stage.Resource("TextureAdaptation", nullptr);
			if (!output && !meter) {
				if (stage.file == "enbeffect.fx")
					throw std::runtime_error("The selected enbeffect.fx technique has no colour output.");
				continue;
			}
			if (meter) {
				auto& final = Target(key, size, format);
				if (output != &final) {
					winrt::com_ptr<ID3D11Resource> src, dst;
					// A disabled meter keeps the previous exposure when the history buffers swap.
					(output ? output->srv.get() : adaptation)->GetResource(src.put());
					final.srv->GetResource(dst.put());
					_commands->CopyResource(dst.get(), src.get());
				}
				adaptation = final.srv.get();
			} else if (glow) {
				bloom = input;
			} else if (flare) {
				lens = input;
			} else {
				color = input;
			}
		}
		winrt::com_ptr<ID3D11CommandList> list;
		CheckResult(_commands->FinishCommandList(FALSE, list.put()));
		a_context->ExecuteCommandList(list.get(), TRUE);
		_swap = !_swap;
		_lastFrame = a_frame.number;
		_lastOutput = color;
		return color;
	}
}
