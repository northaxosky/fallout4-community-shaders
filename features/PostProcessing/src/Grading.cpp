#include "Grading.h"

#include "GradePreset.h"
#include "HDRDisplay.h"
#include "Log.h"
#include "Render/Annotation.h"
#include "Render/ComputeScope.h"
#include "Render/FrameState.h"
#include "Render/ShaderInjection.h"
#include "Render/SharedData.h"
#include "Render/SubstrateSlots.h"
#include "Utils/Bitmap.h"
#include "Utils/ShaderCompile.h"

#include <DirectXPackedVector.h>
#include <DirectXTex.h>
#include <filesystem>
#include <stdexcept>

namespace cs::features::post_processing
{
	Grading::Grading(ID3D11Device* a_device)
	{
		std::string error;
		const auto blob = util::CompileShaderToBlob(L"Data\\Shaders\\FO4\\PostProcessing\\GradingLUT.cs.hlsl", {}, "cs_5_0", "main", &error);
		if (!blob)
			throw std::runtime_error("Grading LUT compilation failed. " + error);

		DX::ThrowIfFailed(a_device->CreateComputeShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr, shader.put()));
		constexpr UINT size = 64;
		const D3D11_TEXTURE3D_DESC desc{
			.Width = size,
			.Height = size,
			.Depth = size,
			.MipLevels = 1,
			.Format = DXGI_FORMAT_R16G16B16A16_FLOAT,
			.Usage = D3D11_USAGE_DEFAULT,
			.BindFlags = D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_SHADER_RESOURCE
		};
		winrt::com_ptr<ID3D11Texture3D> texture;

		DX::ThrowIfFailed(a_device->CreateTexture3D(&desc, nullptr, texture.put()));
		DX::ThrowIfFailed(a_device->CreateUnorderedAccessView(texture.get(), nullptr, output.put()));
		DX::ThrowIfFailed(a_device->CreateShaderResourceView(texture.get(), nullptr, lut.put()));
		render::annotation::SetName(texture.get(), "PostProcessing/Grade");
		render::annotation::SetName(lut.get(), "PostProcessing/Grade.SRV");

		D3D11_BUFFER_DESC buffer{ .ByteWidth = sizeof(ColorCB), .Usage = D3D11_USAGE_DEFAULT, .BindFlags = D3D11_BIND_CONSTANT_BUFFER };
		DX::ThrowIfFailed(a_device->CreateBuffer(&buffer, nullptr, gradeBuffer.put()));
		buffer.ByteWidth = sizeof(GradeOutput);
		DX::ThrowIfFailed(a_device->CreateBuffer(&buffer, nullptr, outputBuffer.put()));
		render::annotation::SetName(shader.get(), "PostProcessing/GradingLUT");
		render::annotation::SetName(gradeBuffer.get(), "PostProcessing/ColorCB");
		render::annotation::SetName(outputBuffer.get(), "PostProcessing/Output");
	}

	void Grading::Load(ID3D11DeviceContext* a_context, const std::string& a_path)
	{
		external = nullptr;
		lutType = -1;
		path = a_path;
		if (path.empty())
			return;
		const std::filesystem::path file{ std::u8string(reinterpret_cast<const char8_t*>(path.data()), path.size()) };
		const auto ext = file.extension().wstring();
		DirectX::ScratchImage image;
		DirectX::TexMetadata info{};
		if (_wcsicmp(ext.c_str(), L".dds") == 0)
			DX::ThrowIfFailed(DirectX::LoadFromDDSFile(file.c_str(), DirectX::DDS_FLAGS_NONE, &info, image));
		else if (_wcsicmp(ext.c_str(), L".png") == 0 || _wcsicmp(ext.c_str(), L".bmp") == 0) {
			image = util::DecodeBitmap(file);
			info = image.GetMetadata();
		} else
			throw std::runtime_error("Use a DDS, PNG or BMP file.");
		int type = -1;
		if (info.arraySize == 1 && info.dimension == DirectX::TEX_DIMENSION_TEXTURE2D && info.width > 1) {
			if (info.height == 1)
				type = 0;
			else if (info.width % info.height == 0 && info.width > info.height)
				type = 2;
		}
		if (info.dimension == DirectX::TEX_DIMENSION_TEXTURE3D && info.width > 1 && info.height > 1 && info.depth > 1)
			type = 3;
		if (type < 0)
			throw std::runtime_error("Expected a single row, a horizontal strip of square slices or a volume.");
		winrt::com_ptr<ID3D11Device> device;
		a_context->GetDevice(device.put());
		UINT support = 0;
		DX::ThrowIfFailed(device->CheckFormatSupport(info.format, &support));
		if (!(support & D3D11_FORMAT_SUPPORT_SHADER_SAMPLE))
			throw std::runtime_error("The LUT format does not support filtering.");
		DX::ThrowIfFailed(DirectX::CreateShaderResourceView(device.get(), image.GetImages(), image.GetImageCount(), info, external.put()));
		render::annotation::SetName(external.get(), "PostProcessing/ExternalLUT");
		lutType = type;
	}

	bool Grading::CanLoadLut(const std::string& name) const
	try {
		Volume test;
		return RefreshVolume(test, name, true);
	} catch (const std::exception& e) {
		cs::log::Get("cs.feature.postprocessing")->warn("Skipping grade volume '{}' during import. {}", name, e.what());
		return false;
	}

	bool Grading::RefreshVolume(Volume& volume, const std::string& name, bool force) const
	{
		static const std::filesystem::path root{ "Data/F4SE/Plugins/FO4CommunityShaders" };
		const auto file = ResolveGradeLut(name, root);
		std::error_code ec;
		const auto stamp = file.empty() ? std::filesystem::file_time_type{} : std::filesystem::last_write_time(file, ec);
		if (!force && name == volume.name && file == volume.source && stamp == volume.modified)
			return false;

		// Keep the attempted key, even on failure. Retry only after a file change or manual reload.
		volume = { .name = name, .source = file, .modified = stamp };
		if (file.empty() || ec)
			throw std::runtime_error("File unavailable. Use a relative DDS, PNG or BMP path under LUTs.");
		DirectX::ScratchImage image;
		if (_wcsicmp(file.extension().c_str(), L".dds") == 0)
			DX::ThrowIfFailed(DirectX::LoadFromDDSFile(file.c_str(), DirectX::DDS_FLAGS_NONE, nullptr, image));
		else
			image = util::DecodeBitmap(file);
		const auto data = GradeVolume(std::move(image));
		const auto& info = data.GetMetadata();
		winrt::com_ptr<ID3D11Device> device;
		shader->GetDevice(device.put());
		UINT support = 0;
		DX::ThrowIfFailed(device->CheckFormatSupport(info.format, &support));
		if (!(support & D3D11_FORMAT_SUPPORT_SHADER_SAMPLE) || !(support & D3D11_FORMAT_SUPPORT_TEXTURE3D))
			throw std::runtime_error("The LUT format does not support volume sampling.");
		DX::ThrowIfFailed(DirectX::CreateShaderResourceView(device.get(), data.GetImages(), data.GetImageCount(), info, volume.view.put()));
		volume.size = { static_cast<float>(info.width), static_cast<float>(info.height), static_cast<float>(info.depth) };
		render::annotation::SetName(volume.view.get(), "PostProcessing/GradeVolume");
		return true;
	}

	void Grading::Bind(ID3D11DeviceContext* a_context, const Settings& s) noexcept
	{
		const bool force = reload.exchange(false);
		if (force || path != s.LutPath) {
			try {
				Load(a_context, s.LutPath);
			} catch (const std::exception& e) {
				cs::log::Get("cs.feature.postprocessing")->warn("Cannot load LUT '{}'. {}", s.LutPath, e.what());
			}
		}
		const auto* display = HDRDisplay::GetSingleton();
		const bool active = display->IsHdrActive() && !render::GetFrameState().mainOrLoading;
		const auto outputSettings = display->GetOutputSettings();
		auto data = MakeGrade(s, active ? outputSettings.paperWhite : 0.f, outputSettings.peakNits);
		const auto now = std::chrono::steady_clock::now();
		const bool probe = now >= nextProbe;
		if (probe)
			nextProbe = now + std::chrono::seconds(1);
		bool changed = false;
		LutDimensions sizes{};
		for (std::size_t i = 0; i < volumes.size(); ++i) {
			const auto& slot = kGradeSlots[i % kGradeSlots.size()];
			const auto& name = s.*(i < kGradeSlots.size() ? slot.display : slot.finishing);
			auto& volume = volumes[i];
			if (name.empty() || LutWeight(s, i) <= kLutWeightEpsilon) {
				if (!volume.name.empty())
					volume = {};
				continue;
			}
			if (force || probe || volume.name != name) {
				try {
					if (RefreshVolume(volume, name, force)) {
						++volumeUpdates;
						changed = true;
					}
				} catch (const std::exception& e) {
					volume.view = nullptr;
					volume.size = {};
					cs::log::Get("cs.feature.postprocessing")->warn("Cannot load grade volume '{}'. {}", name, e.what());
				}
			}
			sizes[i] = volume.size;
		}
		const auto sources = ResolveGradeLuts(data, s, sizes);
		displayCount.store(data.displayLutCount, std::memory_order_relaxed);
		finishingCount.store(data.finishingLutCount, std::memory_order_relaxed);
		const bool any = data.displayLutCount || data.finishingLutCount;
		const bool expand = active && ExpandGrade(s, data);
		static_assert(render::kDisplayLutSlot.last() + 1 == render::kFinishingLutSlot.first);
		static_assert(render::kDisplayLutSlot.count + render::kFinishingLutSlot.count == kLutCount);
		std::array<ID3D11ShaderResourceView*, kLutCount> views{};
		if (any)
			for (std::size_t i = 0; i < sources.size(); ++i)
				if (sources[i] < volumes.size())
					views[i] = volumes[sources[i]].view.get();
		if (changed || !previous || *previous != data) {
			a_context->UpdateSubresource(gradeBuffer.get(), 0, nullptr, &data, 0, 0);
			if (!data.skipLUT) {
				// FO4 keeps t62 across draws. Unbind through the draw cache before writing the same texture.
				ID3D11ShaderResourceView* empty = nullptr;
				engine::BindInjectionShaderResources(a_context, render::kGradingLutSlot, 1, &empty);
				const ComputeScope scope{ a_context, 0, 0, 1, 2 };
				auto* buffer = gradeBuffer.get();
				a_context->CSSetConstantBuffers(1, 1, &buffer);
				auto* uav = output.get();
				a_context->CSSetUnorderedAccessViews(0, 1, &uav, nullptr);
				a_context->CSSetShader(shader.get(), nullptr, 0);
				// ComputeScope owns only low SRV slots. Preserve the engine's high slots and s0 explicitly.
				std::array<ID3D11ShaderResourceView*, kLutCount> saved{};
				winrt::com_ptr<ID3D11SamplerState> sampler;
				if (any) {
					a_context->CSGetShaderResources(render::kDisplayLutSlot, kLutCount, saved.data());
					a_context->CSGetSamplers(0, 1, sampler.put());
					auto* linear = render::GetLinearClampSampler();
					a_context->CSSetSamplers(0, 1, &linear);
					a_context->CSSetShaderResources(render::kDisplayLutSlot, kLutCount, views.data());
				}
				a_context->Dispatch(8, 8, 8);
				if (any) {
					a_context->CSSetShaderResources(render::kDisplayLutSlot, kLutCount, saved.data());
					auto* old = sampler.get();
					a_context->CSSetSamplers(0, 1, &old);
					for (auto* srv : saved)
						if (srv)
							srv->Release();
				}
				++generations;
			}
			previous = data;
		}
		if (!data.skipLUT && (pending || requested.exchange(false)))
			ReadCurve(a_context);
		auto* color = gradeBuffer.get();
		engine::BindInjectionConstantBuffers(a_context, render::kGradeCurveSlot, 1, &color);
		auto type = LutType();
		if (type == 0 && s.lut_per_channel)
			type = 1;
		const GradeOutput pixel{ s.InputMin, s.input_gamma, s.InputMax, type, s.gameCinematicBlend, s.gameFadeBlend, static_cast<unsigned>(data.cinematic[1]), expand, s.lut_strength };
		auto* constants = outputBuffer.get();
		if (!lastOutput || *lastOutput != pixel) {
			a_context->UpdateSubresource(constants, 0, nullptr, &pixel, 0, 0);
			lastOutput = pixel;
			lutStrength = type < 0 ? 0.f : s.lut_strength;
		}
		engine::BindInjectionConstantBuffers(a_context, render::kPostGradeSlot, 1, &constants);
		const bool direct = data.skipLUT && any;
		// The cinematic hook bypasses the ordinary replacement shader's sampler setup.
		if (direct) {
			auto* linear = render::GetLinearClampSampler();
			engine::BindInjectionSamplers(a_context, render::kLinearClampSamplerSlot, 1, &linear);
		}
		if (direct || pixelLuts) {
			if (!direct)
				views.fill(nullptr);
			engine::BindInjectionShaderResources(a_context, render::kDisplayLutSlot, kLutCount, views.data());
			pixelLuts = direct;
		}
		auto* view = data.skipLUT ? nullptr : lut.get();
		engine::BindInjectionShaderResources(a_context, render::kGradingLutSlot, 1, &view);
		ID3D11ShaderResourceView* extra[]{ type >= 0 && type < 3 ? external.get() : nullptr, type == 3 ? external.get() : nullptr };
		engine::BindInjectionShaderResources(a_context, render::kExternalLutSlot, 2, extra);
	}

	std::optional<Grading::Curves> Grading::Preview()
	{
		requested = true;
		const std::scoped_lock lock(curveMutex);
		return curves;
	}

	void Grading::ReadCurve(ID3D11DeviceContext* ctx) noexcept
	{
		// Read the neutral diagonal only while the plot is open. Never wait for the GPU.
		if (pending) {
			D3D11_MAPPED_SUBRESOURCE mapped{};
			const auto hr = ctx->Map(staging.get(), 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &mapped);
			if (hr == DXGI_ERROR_WAS_STILL_DRAWING)
				return;
			if (SUCCEEDED(hr)) {
				Curves values{};
				using namespace DirectX::PackedVector;
				for (size_t i = 0; i < values[0].size(); ++i) {
					const auto* row = static_cast<const std::byte*>(mapped.pData) + i * (mapped.DepthPitch + mapped.RowPitch);
					const auto* pixel = reinterpret_cast<const HALF*>(row) + i * 4;
					for (size_t c = 0; c < values.size(); ++c)
						values[c][i] = XMConvertHalfToFloat(pixel[c]);
				}
				ctx->Unmap(staging.get(), 0);
				const std::scoped_lock lock(curveMutex);
				displayed = pending;
				curves = values;
			}
			pending = 0;
		}
		const unsigned current = generations.load();
		if (current == displayed)
			return;
		winrt::com_ptr<ID3D11Resource> source;
		lut->GetResource(source.put());
		if (!staging) {
			const auto volume = source.try_as<ID3D11Texture3D>();
			if (!volume)
				return;
			D3D11_TEXTURE3D_DESC desc{};
			volume->GetDesc(&desc);
			desc.Usage = D3D11_USAGE_STAGING;
			desc.BindFlags = 0;
			desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
			winrt::com_ptr<ID3D11Device> device;
			ctx->GetDevice(device.put());
			if (FAILED(device->CreateTexture3D(&desc, nullptr, staging.put())))
				return;
		}
		ctx->CopyResource(staging.get(), source.get());
		pending = current;
	}

	void Grading::CollectTelemetry(telemetry::Sink& a_sink) const
	{
		a_sink.Field("grading_lut_updates", generations.load());
		a_sink.Field("display_lut_count", displayCount.load());
		a_sink.Field("finishing_lut_count", finishingCount.load());
		a_sink.Field("grade_volume_updates", volumeUpdates.load());
		a_sink.Field("external_lut_type", LutType());
		a_sink.Field("external_lut_strength", double(lutStrength.load()));
	}
}
