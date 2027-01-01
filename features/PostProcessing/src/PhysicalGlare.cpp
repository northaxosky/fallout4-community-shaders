#include "PhysicalGlare.h"

#include "Render/Annotation.h"
#include "Render/SubstrateSlots.h"
#include "Utils/ShaderCompile.h"

#include <cmath>
#include <numbers>
#include <optional>
#include <stdexcept>

namespace cs::features::post_processing
{
	namespace
	{
		using Microsoft::WRL::ComPtr;
		using Shader = ComPtr<ID3D11ComputeShader>;
		using View = ID3D11ShaderResourceView;
		using Target = ID3D11UnorderedAccessView;

		void Check(HRESULT hr)
		{
			if (FAILED(hr))
				throw std::runtime_error("Physical glare D3D11 error " + std::to_string(hr));
		}

		// Matches the b1 layout in the shared aperture shader.
		struct GlareCB
		{
			float Threshold;
			float Intensity;
			float ScatterStrength;
			unsigned ApertureMode;
			int ApertureBlades;
			float ApertureRotation;
			float AdaptSpeed;
			float DeltaTime;
			unsigned FFTResolution;
			float PaddingRatio;
			float ScreenWidth;
			float ScreenHeight;
			unsigned ChannelIndex;
			float FresnelExponent;
			float ChromaticSpread;
			float ApertureSize;
			float PSFSharpness;
			float PSFNoiseFloor;
			unsigned EnableEyelashes;
			float EyelashCurvature;
			unsigned EyelashCount;
			float EyelashLength;
			unsigned ParticleCount;
			float ParticleSize;
			unsigned GratingCount;
			float GratingStrength;
			float TearFilmStrength;
			float TearFilmSpeed;
			unsigned TearFilmComplexity;
			float TearFilmTime;
			unsigned SutureBranches;
			float SutureStrength;
			float SutureWidth;
			unsigned StarburstCount;
			float StarburstStrength;
			float StarburstIrregularity;
			unsigned DustCount;
			float DustSize;
			unsigned BladeRoughnessFreq;
			float BladeRoughnessAmp;
			unsigned ScratchCount;
			float ScratchOpacity;
			float ScratchLength;
			float ScratchWidth;
			float SphericalAberration;
			unsigned UseAP1;
			float KernelScale;
			float padding;

			bool operator==(const GlareCB&) const = default;
		};
		static_assert(sizeof(GlareCB) == 192 && offsetof(GlareCB, KernelScale) == 184);

		GlareCB Constants(const Settings& s, const CameraOptics& camera, UINT width, UINT height)
		{
			const bool link = s.FollowGameCamera && s.ApertureMode == 0;
			return {
				.Threshold = std::exp2(s.GlareThresholdEV - 3.f),
				.Intensity = s.GlareIntensity,
				.ScatterStrength = s.ScatterStrength,
				.ApertureMode = s.ApertureMode,
				.ApertureBlades = static_cast<int>(link ? camera.blades : s.ApertureBlades),
				.ApertureRotation = (link ? camera.rotationDegrees : s.ApertureRotation) * std::numbers::pi_v<float> / 180.f,
				.AdaptSpeed = 0,
				.DeltaTime = 0,
				.FFTResolution = s.FFTResolution,
				.PaddingRatio = s.PaddingRatio,
				.ScreenWidth = static_cast<float>(width),
				.ScreenHeight = static_cast<float>(height),
				.ChannelIndex = 0,
				.FresnelExponent = s.FresnelExponent,
				.ChromaticSpread = s.ChromaticSpread,
				.ApertureSize = 1.f / (link ? camera.fNumber : s.FStop),
				.PSFSharpness = s.PSFSharpness,
				.PSFNoiseFloor = s.PSFNoiseFloor,
				.EnableEyelashes = s.EnableEyelashes ? 1u : 0u,
				.EyelashCurvature = s.EyelashCurvature,
				.EyelashCount = s.EyelashCount,
				.EyelashLength = s.EyelashLength,
				.ParticleCount = s.ParticleCount,
				.ParticleSize = s.ParticleSize,
				.GratingCount = s.GratingCount,
				.GratingStrength = s.GratingStrength,
				.TearFilmStrength = s.TearFilmStrength,
				.TearFilmSpeed = s.TearFilmSpeed,
				.TearFilmComplexity = s.TearFilmComplexity,
				.TearFilmTime = 0,
				.SutureBranches = s.SutureBranches,
				.SutureStrength = s.SutureStrength,
				.SutureWidth = s.SutureWidth,
				.StarburstCount = s.StarburstCount,
				.StarburstStrength = s.StarburstStrength,
				.StarburstIrregularity = s.StarburstIrregularity,
				.DustCount = s.DustCount,
				.DustSize = s.DustSize,
				.BladeRoughnessFreq = s.BladeRoughnessFreq,
				.BladeRoughnessAmp = s.BladeRoughnessAmp,
				.ScratchCount = s.ScratchCount,
				.ScratchOpacity = s.ScratchOpacity,
				.ScratchLength = s.ScratchLength,
				.ScratchWidth = s.ScratchWidth,
				.SphericalAberration = s.SphericalAberration,
				.UseAP1 = 0,
				.KernelScale = s.KernelScale,
				.padding = 0,

			};
		}

		struct Texture
		{
			ComPtr<View> srv;
			ComPtr<Target> uav;

			void Create(ID3D11Device* device, UINT width, UINT height, DXGI_FORMAT format = DXGI_FORMAT_R32G32_FLOAT)
			{
				D3D11_TEXTURE2D_DESC desc{ width, height, 1, 1, format, { 1, 0 }, D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS };
				ComPtr<ID3D11Texture2D> texture;
				Check(device->CreateTexture2D(&desc, nullptr, &texture));
				Check(device->CreateShaderResourceView(texture.Get(), nullptr, srv.ReleaseAndGetAddressOf()));
				Check(device->CreateUnorderedAccessView(texture.Get(), nullptr, uav.ReleaseAndGetAddressOf()));
			}
		};
	}

	struct PhysicalGlare::Pipeline
	{
		ComPtr<ID3D11DeviceContext> commands;
		ComPtr<ID3D11Buffer> buffer;
		ComPtr<ID3D11SamplerState> wrap;
		Shader aperture, film, psf, threshold, multiply, pack, composite;
		Shader row, column, inverseRow, inverseColumn;
		Texture ping[3], pong[3], kernel[3], base, packed, output;
		UINT size;
		std::optional<GlareCB> previous;

		Pipeline(ID3D11Device* device, const std::filesystem::path& root, Compiler compiler, UINT resolution, bool reference) : size(resolution)
		{
			Check(device->CreateDeferredContext(0, &commands));
			D3D11_BUFFER_DESC desc{ sizeof(GlareCB), D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER };
			Check(device->CreateBuffer(&desc, nullptr, &buffer));
			D3D11_SAMPLER_DESC sampler{};
			sampler.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
			sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
			sampler.ComparisonFunc = D3D11_COMPARISON_NEVER;
			Check(device->CreateSamplerState(&sampler, &wrap));

			const auto compile = [&](Shader& shader, const char* file, const char* entry,
									 const util::ShaderDefines& defines = {}) {
				const std::string_view name{ file };
				const bool translated = !reference && (name == "threshold.cs.hlsl" || name == "composite.cs.hlsl");
				const auto path = root / (translated ? "FO4/PostProcessing/PhysicalGlare" : "PostProcessing/PhysicalGlare") / file;
				if (compiler) {
					shader.Attach(compiler(path.c_str(), defines, entry).detach());
					if (!shader)
						throw std::runtime_error(std::string("Physical glare shader compilation failed. ") + entry);
					return;
				}
				std::string error;
				const auto blob = util::CompileShaderToBlob(path.c_str(), defines, "cs_5_0", entry, &error, root);
				if (!blob)
					throw std::runtime_error("Physical glare shader compilation failed. " + error);
				Check(device->CreateComputeShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr, &shader));
			};
			compile(aperture, "aperture.cs.hlsl", "CS_Aperture");
			compile(film, "tearfilm.cs.hlsl", "CS_TearFilm");
			compile(psf, "psf.cs.hlsl", "CS_ChromaticBlur");
			compile(threshold, "threshold.cs.hlsl", "CS_Threshold");
			compile(multiply, "multiply.cs.hlsl", "CS_Multiply");
			compile(pack, "pack.cs.hlsl", "CS_Pack");
			compile(composite, "composite.cs.hlsl", "CS_Composite");
			const auto n = std::to_string(size);
			for (bool inverse : { false, true }) {
				const auto* direction = inverse ? "INVERSE" : "FORWARD";
				compile(inverse ? inverseRow : row, "fft.cs.hlsl", "CS_FFT", { { "ROW_PASS", "1" }, { direction, "1" }, { "FFT_SIZE", n.c_str() } });
				compile(inverse ? inverseColumn : column, "fft.cs.hlsl", "CS_FFT", { { "COL_PASS", "1" }, { direction, "1" }, { "FFT_SIZE", n.c_str() } });
			}
			for (UINT i = 0; i < 3; ++i) {
				ping[i].Create(device, size, size);
				pong[i].Create(device, size, size);
				kernel[i].Create(device, size, size);
			}
			base.Create(device, size, size);
			packed.Create(device, size, size, DXGI_FORMAT_R32G32B32A32_FLOAT);
		}

		void Run(const Shader& shader, std::initializer_list<View*> inputs, std::initializer_list<Target*> outputs, UINT x, UINT y)
		{
			const auto reads = static_cast<UINT>(inputs.size());
			const auto writes = static_cast<UINT>(outputs.size());
			commands->CSSetShader(shader.Get(), nullptr, 0);
			if (reads)
				commands->CSSetShaderResources(0, reads, inputs.begin());
			commands->CSSetUnorderedAccessViews(0, writes, outputs.begin(), nullptr);
			commands->Dispatch(x, y, 1);
			static constexpr View* clearReads[6]{};
			static constexpr Target* clearWrites[3]{};
			if (reads)
				commands->CSSetShaderResources(0, reads, clearReads);
			commands->CSSetUnorderedAccessViews(0, writes, clearWrites, nullptr);
		}

		void Transform(Texture& src, Texture& temporary, Texture& dest, bool inverse = false)
		{
			Run(inverse ? inverseRow : row, { src.srv.Get() }, { temporary.uav.Get() }, size, 1);
			Run(inverse ? inverseColumn : column, { temporary.srv.Get() }, { dest.uav.Get() }, size, 1);
		}

		View* Draw(ID3D11DeviceContext* context, ID3D11Device* device, ID3D11Buffer* shared, View* scene,
			const Settings& s, const CameraOptics& camera, UINT width, UINT height, float phase)
		{
			auto cb = Constants(s, camera, width, height);
			if (!previous || previous->ScreenWidth != cb.ScreenWidth || previous->ScreenHeight != cb.ScreenHeight)
				output.Create(device, width, height, DXGI_FORMAT_R16G16B16A16_FLOAT);

			// Exposure and padding affect the source, never the diffraction kernel.
			auto key = cb;
			key.Threshold = key.Intensity = key.PaddingRatio = 0;
			const bool rebuild = !previous || *previous != key;
			const bool animated = AnimatedPupil(s);
			const UINT groups = size / 8;
			commands->CSSetConstantBuffers(render::kSharedDataSlot, 1, &shared);
			commands->CSSetConstantBuffers(1, 1, buffer.GetAddressOf());
			if (rebuild) {
				// Cache static geometry even when the pupil's tear film animates.
				auto geometry = cb;
				geometry.TearFilmStrength = 0;
				commands->UpdateSubresource(buffer.Get(), 0, nullptr, &geometry, 0, 0);
				Run(aperture, {}, { base.uav.Get() }, groups, groups);
			}
			if (animated)
				cb.TearFilmTime = phase;
			commands->UpdateSubresource(buffer.Get(), 0, nullptr, &cb, 0, 0);
			if (rebuild || animated) {
				if (animated)
					Run(film, { base.srv.Get() }, { ping[0].uav.Get() }, groups, groups);
				Transform(animated ? ping[0] : base, pong[0], ping[0]);
				commands->CSSetSamplers(0, 1, wrap.GetAddressOf());
				Run(psf, { ping[0].srv.Get() }, { pong[0].uav.Get(), pong[1].uav.Get(), pong[2].uav.Get() }, groups, groups);
				for (UINT i = 0; i < 3; ++i)
					Transform(pong[i], ping[i], kernel[i]);
			}
			Run(threshold, { scene }, { ping[0].uav.Get(), ping[1].uav.Get(), ping[2].uav.Get() }, groups, groups);
			for (UINT i = 0; i < 3; ++i)
				Transform(ping[i], pong[i], ping[i]);
			Run(multiply, { ping[0].srv.Get(), kernel[0].srv.Get(), ping[1].srv.Get(), kernel[1].srv.Get(), ping[2].srv.Get(), kernel[2].srv.Get() },
				{ pong[0].uav.Get(), pong[1].uav.Get(), pong[2].uav.Get() }, groups, groups);
			for (UINT i = 0; i < 3; ++i)
				Transform(pong[i], ping[i], pong[i], true);
			Run(pack, { pong[0].srv.Get(), pong[1].srv.Get(), pong[2].srv.Get() }, { packed.uav.Get() }, groups, groups);
			Run(composite, { scene, packed.srv.Get() }, { output.uav.Get() }, (width + 7) / 8, (height + 7) / 8);

			ComPtr<ID3D11CommandList> list;
			Check(commands->FinishCommandList(FALSE, &list));
			{
				const render::annotation::ScopedEvent event(kPassName);
				context->ExecuteCommandList(list.Get(), TRUE);
			}
			previous = key;
			return output.srv.Get();
		}
	};

	PhysicalGlare::PhysicalGlare(Compiler compile) : root(util::kDefaultShaderRoot), compiler(compile) {}
	PhysicalGlare::PhysicalGlare(std::filesystem::path shaderRoot, bool skyrim) : root(std::move(shaderRoot)), reference(skyrim) {}
	PhysicalGlare::~PhysicalGlare() = default;

	View* PhysicalGlare::Packed() const
	{
		return pipeline ? pipeline->packed.srv.Get() : nullptr;
	}

	void PhysicalGlare::ReleaseTargets() noexcept
	{
		pipeline.reset();
	}

	View* PhysicalGlare::Draw(ID3D11DeviceContext* context, View* scene, const Settings& s,
		const CameraOptics& camera, UINT width, UINT height, float frameSeconds)
	{
		if (!context || !scene || !s.physical_glare || !width || !height)
			return nullptr;
		// Both threshold and composite read PreExposure from the frame's shared constants.
		ComPtr<ID3D11Buffer> shared;
		context->PSGetConstantBuffers(render::kSharedDataSlot, 1, &shared);
		if (!shared)
			return nullptr;

		// Skyrim advances the pupil even at zero intensity. The clock survives FFT target changes.
		if (AnimatedPupil(s) && frameSeconds > 0 && std::isfinite(frameSeconds))
			filmSeconds += frameSeconds;
		if (s.GlareIntensity <= 0)
			return nullptr;

		ComPtr<ID3D11Device> device;
		context->GetDevice(&device);
		if (!pipeline || pipeline->size != s.FFTResolution) {
			pipeline.reset();
			pipeline = std::make_unique<Pipeline>(device.Get(), root, compiler, s.FFTResolution, reference);
		}
		return pipeline->Draw(context, device.Get(), shared.Get(), scene, s, camera, width, height, filmSeconds);
	}
}
