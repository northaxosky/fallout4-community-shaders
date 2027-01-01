#include "FlareConvolution.h"

#include "Utils/ShaderCompile.h"

#include <optional>
#include <stdexcept>
#include <winrt/base.h>

namespace cs::features::post_processing
{
	FlareParameters FlareParameters::From(const Settings& s, const CameraOptics& camera, UINT width, UINT height)
	{
		FlareParameters data{
			.threshold = std::exp2(s.ThresholdEV - 3),
			.range = s.ThresholdRange,
			.ghosts = s.GhostStrength,
			.chroma = s.GhostChromaShift,
			.halo = s.HaloStrength,
			.radius = s.HaloRadius,
			.width = s.HaloWidth,
			.compression = s.HaloCompression,
			.haloChroma = s.HaloChromaShift,
			.intensity = s.Intensity,
			.resolution = s.FlareResolution,
			.mask = s.GLocalMask ? 1u : 0u,
			.tint = s.Tint,
			.kernel = s.FlareKernelScale,
			.aspect = float(width) / float(height),
			.blades = int(s.FollowGameCamera ? camera.blades : s.FlareBlades),
			.rotation = (s.FollowGameCamera ? camera.rotationDegrees : s.FlareRotation) * std::numbers::pi_v<float> / 180.f,
			.enabled = s.GhostMask,
			.aperture = 1.f / std::max(1.f, s.FollowGameCamera ? camera.fNumber : s.FlareFStop),
			.disableThreshold = s.FlareThreshold ? 0u : 1u,
			.scales = s.ghost_scales
		};
		float largest = 0;
		for (unsigned i = 0; i < data.colors.size(); ++i) {
			data.colors[i] = s.*kGhostColors[i];
			data.kernels[i] = data.kernel * s.ghost_kernels[i];
			if (s.GhostModeInt == 2 && (data.enabled & (1u << i)))
				largest = std::max(largest, data.kernels[i]);
		}
		data.padScale = std::clamp(1.f - (largest > 0 ? largest : data.kernel), .1f, 1.f);
		return data;
	}

	struct FlareConvolution::Pipeline
	{
		static void Check(HRESULT hr)
		{
			if (FAILED(hr))
				throw std::runtime_error("Flare D3D11 error " + std::to_string(hr));
		}

		using Shader = winrt::com_ptr<ID3D11ComputeShader>;
		using View = ID3D11ShaderResourceView;
		using Target = ID3D11UnorderedAccessView;
		struct Texture
		{
			winrt::com_ptr<View> srv;
			winrt::com_ptr<Target> uav;
		};
		struct Aperture
		{
			float scale, size, rotation;
			int blades;
			bool operator==(const Aperture&) const = default;
		};
		struct Kernel
		{
			Texture texture;
			std::optional<Aperture> key;
		};
		std::array<Kernel, 8> cache;
		Texture ping, pong, scene;
		Shader row, column, inverseRow, inverseColumn, prepare, convert, multiply, first, add;
		winrt::com_ptr<ID3D11Buffer> buffer;
		UINT size;

		Texture Create(ID3D11Device* device) const
		{
			D3D11_TEXTURE2D_DESC desc{ size, size, 1, 1, DXGI_FORMAT_R32G32_FLOAT, { 1, 0 }, D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS };
			winrt::com_ptr<ID3D11Texture2D> resource;
			Check(device->CreateTexture2D(&desc, nullptr, resource.put()));
			Texture result;
			Check(device->CreateShaderResourceView(resource.get(), nullptr, result.srv.put()));
			Check(device->CreateUnorderedAccessView(resource.get(), nullptr, result.uav.put()));
			return result;
		}

		Pipeline(ID3D11Device* device, UINT n, const std::filesystem::path& root) : size(n)
		{
			const auto file = root / "PostProcessing/LensFlare/lensflare_fft.cs.hlsl";
			const auto compile = [&](Shader& shader, const char* entry, const std::vector<std::pair<const char*, const char*>>& defines = {}) {
				std::string error;
				const auto blob = util::CompileShaderToBlob(file.c_str(), defines, "cs_5_0", entry, &error, root);
				if (!blob)
					throw std::runtime_error("Flare shader compilation failed. " + error);
				Check(device->CreateComputeShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr, shader.put()));
			};
			const auto length = std::to_string(n);
			for (bool inverse : { false, true }) {
				const auto* direction = inverse ? "INVERSE" : "FORWARD";
				compile(inverse ? inverseRow : row, "CS_FFT", { { "ROW_PASS", "1" }, { direction, "1" }, { "FFT_SIZE", length.c_str() } });
				compile(inverse ? inverseColumn : column, "CS_FFT", { { "COL_PASS", "1" }, { direction, "1" }, { "FFT_SIZE", length.c_str() } });
			}
			compile(prepare, "CSBokehPrepare");
			compile(convert, "CSFFTThreshold");
			compile(multiply, "CS_Multiply");
			compile(first, "CSFFTGhostCompose", { { "FIRST_GROUP", "1" } });
			compile(add, "CSFFTGhostCompose");
			const D3D11_BUFFER_DESC desc{ sizeof(FlareParameters), D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER };
			Check(device->CreateBuffer(&desc, nullptr, buffer.put()));
			ping = Create(device);
			pong = Create(device);
			scene = Create(device);
		}
	};

	FlareConvolution::FlareConvolution(ID3D11Device* device, UINT n, const std::filesystem::path& root) :
		pipeline(std::make_unique<Pipeline>(device, n, root))
	{}
	FlareConvolution::~FlareConvolution() = default;

	ID3D11ShaderResourceView* FlareConvolution::Convolved() const noexcept
	{
		// The last inverse column pass writes here before ghost composition.
		return pipeline->pong.srv.get();
	}

	unsigned FlareConvolution::Draw(ID3D11DeviceContext* ctx, ID3D11ShaderResourceView* bright,
		ID3D11UnorderedAccessView* output, FlareParameters data, bool ultra)
	{
		auto& p = *pipeline;
		const auto n = p.size;
		const auto width = UINT(data.outputWidth), height = UINT(data.outputHeight);
		struct Group
		{
			float scale;
			unsigned mask;
		};
		std::array<Group, 8> groups{};
		unsigned count = 0;
		if (ultra) {
			for (unsigned i = 0; i < groups.size(); ++i) {
				if (!(data.enabled & (1u << i)))
					continue;
				unsigned index = 0;
				while (index < count && std::abs(groups[index].scale - data.kernels[i]) >= .001f)
					++index;
				if (index == count)
					groups[count++] = { data.kernels[i], 0 };
				groups[index].mask |= 1u << i;
			}
		}
		if (!count)
			groups[count++] = { data.kernel, data.enabled };
		for (auto i = count; i < p.cache.size(); ++i)
			p.cache[i] = {};

		// SceneEffects preserves the game's b1, s0-s1, t0-t1 and u0 for this sequence.
		using View = Pipeline::View;
		using Target = Pipeline::Target;
		const auto run = [&](const Pipeline::Shader& shader, View* src, Target* dst, UINT x, UINT y, View* second = nullptr) {
			View* inputs[]{ src, second };
			ctx->CSSetShaderResources(0, 2, inputs);
			ctx->CSSetUnorderedAccessViews(0, 1, &dst, nullptr);
			ctx->CSSetShader(shader.get(), nullptr, 0);
			ctx->Dispatch(x, y, 1);
			View* empty[2]{};
			dst = nullptr;
			ctx->CSSetShaderResources(0, 2, empty);
			ctx->CSSetUnorderedAccessViews(0, 1, &dst, nullptr);
		};
		auto* cb = p.buffer.get();
		ctx->CSSetConstantBuffers(1, 1, &cb);
		data.outputWidth = data.outputHeight = float(n);
		data.inputWidth = float(width);
		data.inputHeight = float(height);
		ctx->UpdateSubresource(cb, 0, nullptr, &data, 0, 0);
		const auto forward = [&](Pipeline::Texture& result) {
			run(p.row, p.ping.srv.get(), p.pong.uav.get(), n, 1);
			run(p.column, p.pong.srv.get(), result.uav.get(), n, 1);
		};
		run(p.convert, bright, p.ping.uav.get(), n / 8, n / 8);
		forward(p.scene);
		data.outputWidth = float(width);
		data.outputHeight = float(height);
		data.inputWidth = data.inputHeight = float(n);
		for (unsigned i = 0; i < count; ++i) {
			data.kernel = groups[i].scale;
			data.enabled = groups[i].mask;
			if (i)
				data.halo = 0;
			ctx->UpdateSubresource(cb, 0, nullptr, &data, 0, 0);
			auto& entry = p.cache[i];
			const Pipeline::Aperture key{ data.kernel, data.aperture, data.rotation, data.blades };
			if (entry.key != key) {
				if (!entry.texture.srv) {
					winrt::com_ptr<ID3D11Device> device;
					ctx->GetDevice(device.put());
					entry.texture = p.Create(device.get());
				}
				run(p.prepare, nullptr, p.ping.uav.get(), n / 8, n / 8);
				forward(entry.texture);
				entry.key = key;
			}
			run(p.multiply, p.scene.srv.get(), p.pong.uav.get(), n / 8, n / 8, entry.texture.srv.get());
			run(p.inverseRow, p.pong.srv.get(), p.ping.uav.get(), n, 1);
			run(p.inverseColumn, p.ping.srv.get(), p.pong.uav.get(), n, 1);
			run(i ? p.add : p.first, p.pong.srv.get(), output, (width + 7) / 8, (height + 7) / 8);
		}
		return count;
	}
}
