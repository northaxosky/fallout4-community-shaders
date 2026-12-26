#include "../features/Effects11/src/Rays.h"
#include "Render/SharedDataLayout.h"
#include "Render/SubstrateSlots.h"
#include "ShaderPass.h"

#include <cmath>
#include <cstdio>
#include <limits>
#include <string_view>

namespace
{
	using namespace cs::shader_test;
	using namespace cs::features::effects;
	namespace render = cs::render;
	using Pixel = std::array<float, 4>;
	constexpr Pixel base{ .0625f, .125f, .25f, .625f };

	void Require(bool condition, const char* detail)
	{
		if (!condition)
			throw std::runtime_error(std::string("Effects11 rays: ") + detail);
	}

	void Expect(const char* name, const Pixel& pixel, float red, float green, float blue)
	{
		const Pixel expected{ base[0] + red, base[1] + green, base[2] + blue, base[3] };
		for (int i = 0; i < 4; ++i) {
			const float tolerance = i == 3 ? 0.0f : .003f;
			if (!std::isfinite(pixel[i]) || std::abs(pixel[i] - expected[i]) > tolerance)
				throw std::runtime_error(std::string("Effects11 rays ") + name + " channel " + std::to_string(i) +
				                         " expected " + std::to_string(expected[i]) + " got " + std::to_string(pixel[i]));
		}
	}

	struct Fixture
	{
		ComPtr<ID3D11Device> device;
		ComPtr<ID3D11DeviceContext> context;
		ComPtr<ID3D11VertexShader> vertex;
		ComPtr<ID3D11Buffer> quad;
		ComPtr<ID3D11InputLayout> layout;
		ComPtr<ID3D11RasterizerState> raster;
		ComPtr<ID3D11SamplerState> linear;
		cs::engine::WorldCameraRecord camera;
		render::SharedDataCB& shared;
		render::SharedFeatureDataCB& features;
		Rays renderer;
		Rays::Compiler compiler;
		RayFrame frame;
		Rays::Result result;
		const std::filesystem::path root;
		int draws = 0;

		Fixture(const std::filesystem::path& shaderRoot, render::SharedDataCB& frameData, render::SharedFeatureDataCB& featureData) :
			shared(frameData), features(featureData), root(shaderRoot)
		{
			using namespace DirectX;
			Verify(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr, 0,
				D3D11_SDK_VERSION, &device, nullptr, &context));
			compiler.pixel = [this](const wchar_t* path, const Defines& defs) {
				winrt::com_ptr<ID3D11PixelShader> shader;
				shader.attach(Passes{ device.Get(), context.Get() }.Pixel(root, path, "main", defs).Detach());
				return shader;
			};
			compiler.compute = [this](const wchar_t* path, const Defines& defs) {
				winrt::com_ptr<ID3D11ComputeShader> shader;
				shader.attach(Passes{ device.Get(), context.Get() }.Compute(root, path, "main", defs).Detach());
				return shader;
			};

			auto code = Passes::Code(root, "Effects11/QuadVS.hlsl", "vs_5_0", "main", {});
			Verify(device->CreateVertexShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &vertex));
			const D3D11_INPUT_ELEMENT_DESC elements[]{
				{ "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
				{ "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0 }
			};
			Verify(device->CreateInputLayout(elements, 2, code->GetBufferPointer(), code->GetBufferSize(), &layout));
			const float corners[][5]{ { -1, -1, 0, 0, 1 }, { -1, 1, 0, 0, 0 }, { 1, -1, 0, 1, 1 }, { 1, 1, 0, 1, 0 } };
			const D3D11_BUFFER_DESC bufferDesc{ sizeof(corners), D3D11_USAGE_IMMUTABLE, D3D11_BIND_VERTEX_BUFFER };
			const D3D11_SUBRESOURCE_DATA vertices{ corners };
			Verify(device->CreateBuffer(&bufferDesc, &vertices, &quad));
			D3D11_RASTERIZER_DESC rs{};
			rs.FillMode = D3D11_FILL_SOLID;
			rs.CullMode = D3D11_CULL_NONE;
			rs.DepthClipEnable = TRUE;
			Verify(device->CreateRasterizerState(&rs, &raster));
			D3D11_SAMPLER_DESC sampler{};
			sampler.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
			sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
			sampler.ComparisonFunc = D3D11_COMPARISON_NEVER;
			Verify(device->CreateSamplerState(&sampler, &linear));
			frame.vertex = vertex.Get();
			frame.layout = layout.Get();
			frame.quad = quad.Get();
			frame.raster = raster.Get();
			frame.linear = linear.Get();
			frame.camera = &camera;
			shared.SunColor = { .5f, .25f, .125f, 1 };
			shared.SunDirection = { 0, 0, 1, 0 };
			auto& enb = features.enbSettings;
			enb.EnableVolumetricRays = 1;
			enb.VolumetricRaysSampleCount = 8;
			enb.VolumetricRaysDensity = 1;
			enb.VolumetricRaysIntensity = 2;
			frame.light.direction = { 0, 0, 1 };
			frame.light.color = { 1, 1, 1 };
			frame.light.billboardTan = .025f;
			// A translated view makes a position mistaken for a direction miss the disc.
			const auto view = XMMatrixTranslation(-1800.0f, 100.0f, -50.0f);
			const auto projection = XMMatrixPerspectiveFovLH(XM_PIDIV2, 1, 1000, 200000);
			XMStoreFloat4x4(&camera.View, view);
			XMStoreFloat4x4(&camera.Projection, projection);
			XMStoreFloat4x4(&camera.ViewProjection, XMMatrixMultiply(view, projection));
			camera.ViewProjectionUnjittered = camera.PreviousViewProjectionUnjittered = camera.ViewProjection;
			Require(cs::engine::PrepareWorldCameraRecord(camera), "synthetic camera");
			shared.CameraData = cs::engine::GetCameraDepthParameters(camera);
		}

		std::vector<Pixel> Draw(render::Extent size, render::Extent active, const std::vector<float>& depth, bool failure = false)
		{
			Require(depth.size() == size.width * size.height, "depth allocation");
			frame.size = { size, active };
			const auto width = float(size.width), height = float(size.height);
			shared.BufferDim = { width, height, 1 / width, 1 / height };
			const D3D11_SUBRESOURCE_DATA data{ depth.data(), size.width * UINT(sizeof(float)) };
			Surface z(device.Get(), size.width, size.height, DXGI_FORMAT_R32_FLOAT, 0, &data);
			Surface target(device.Get(), size.width, size.height, DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_RENDER_TARGET);
			context->ClearRenderTargetView(target.rtv.Get(), base.data());
			frame.target = target.rtv.Get();
			frame.depth = z.srv.Get();
			Passes passes{ device.Get(), context.Get() };
			passes.Constants(render::kSharedDataSlot, shared);
			passes.Constants(render::kFeatureDataSlot, features);
			result = renderer.Draw(context.Get(), frame, compiler);
			Require(result.failed == failure, "unexpected draw status");
			++draws;
			frame.target = nullptr;
			frame.depth = nullptr;
			return target.Read<Pixel>(context.Get());
		}

		Pixel Centre(float depth = 1, bool failure = false)
		{
			return Draw({ 1, 1 }, { 1, 1 }, { depth }, failure).front();
		}
	};

	ComPtr<ID3D11ShaderResourceView> OpaqueCloudCube(ID3D11Device* device)
	{
		const std::uint8_t opaque = 255;
		D3D11_SUBRESOURCE_DATA faces[6]{};
		for (auto& face : faces)
			face = { &opaque, 1 };
		const D3D11_TEXTURE2D_DESC desc{ 1, 1, 1, 6, DXGI_FORMAT_R8_UNORM, { 1, 0 }, D3D11_USAGE_IMMUTABLE,
			D3D11_BIND_SHADER_RESOURCE, 0, D3D11_RESOURCE_MISC_TEXTURECUBE };
		ComPtr<ID3D11Texture2D> cube;
		Verify(device->CreateTexture2D(&desc, faces, &cube));
		ComPtr<ID3D11ShaderResourceView> view;
		D3D11_SHADER_RESOURCE_VIEW_DESC descView{};
		descView.Format = desc.Format;
		descView.ViewDimension = D3D11_SRV_DIMENSION_TEXTURECUBE;
		descView.TextureCube.MipLevels = 1;
		Verify(device->CreateShaderResourceView(cube.Get(), &descView, &view));
		return view;
	}

	// The middle blur weights a uniform mask by the average of 1 - (i+1-noise)/N.
	float Weight(unsigned count, unsigned frame)
	{
		const float time = float(frame % 16) / 16;
		const float dot = (.5f + time * 4.7526f) * .06711056f + (.5f + time * 3.1914f) * .00583715f;
		const float noise = std::fmod(52.9829189f * std::fmod(dot, 1.f), 1.f);
		return (float(count) - 1 + 2 * noise) / (2 * float(count));
	}
}

void CheckRays(const std::filesystem::path& root)
{
	render::SharedDataCB shared{};
	render::SharedFeatureDataCB features{};
	Fixture test(root, shared, features);
	auto& frame = test.frame;
	auto& data = test.features.enbSettings;
	Expect("disabled", test.Centre(), 0, 0, 0);
	Require(!test.result.volume && !test.result.shafts, "disabled draw");
	frame.volume = true;
	for (const UINT count : { 8u, 12u, 16u, 24u }) {
		data.VolumetricRaysSampleCount = count;
		Expect("full distance", test.Centre(), 1, .5f, .25f);
	}
	const auto cube = OpaqueCloudCube(test.device.Get());
	frame.clouds = cube.Get();
	test.features.cloudShadowsSettings.Opacity = .5f;
	Expect("cloud visibility", test.Centre(), .5f, .25f, .125f);
	data.VolumetricRaysDensity = 2;
	Expect("high density", test.Centre(), .25f, .125f, .0625f);
	data.VolumetricRaysDensity = .5f;
	Expect("low density", test.Centre(), .75f, .375f, .1875f);
	data.VolumetricRaysDensity = 1;

	auto& field = test.features.terraOccSettings;
	field.EnableTerrainShadow = 1;
	field.Offset[0] = field.Offset[1] = .5f;
	field.ZRange[1] = 500000;
	const std::uint32_t above = 0xffffffffu;
	const D3D11_SUBRESOURCE_DATA height{ &above, sizeof(above) };
	Surface terrain(test.device.Get(), 1, 1, DXGI_FORMAT_R16G16_UNORM, 0, &height);
	frame.terrain = terrain.srv.Get();
	Expect("terrain and cloud", test.Centre(), 0, 0, 0);
	frame.clouds = nullptr;
	Expect("terrain only", test.Centre(), 0, 0, 0);
	frame.terrain = nullptr;
	Expect("missing terrain", test.Centre(), 1, .5f, .25f);

	frame.volume = false;
	frame.light.multiplier = 2.0f / 3.0f;
	constexpr UINT steps[5]{ 7, 6, 6, 5, 4 };
	for (int quality = 0; quality < 5; ++quality) {
		frame.light.quality = quality - 2;
		frame.light.type = quality;
		test.shared.FrameCount = UINT(quality);
		const float value = Weight(steps[quality], test.shared.FrameCount);
		Expect("sun blur", test.Centre(), value, value, value);
	}
	test.shared.FrameCount = 0;
	const float w = Weight(4, 0);
	Expect("near occluder", test.Centre(.99999f), 0, 0, 0);
	frame.clouds = cube.Get();
	Expect("cloud mask", test.Centre(), 0, 0, 0);
	frame.clouds = nullptr;
	frame.light.direction[2] = -1;
	Expect("light behind eye", test.Centre(), 0, 0, 0);
	Require(!test.result.shafts, "rear light submitted");
	frame.light.direction[2] = std::numeric_limits<float>::quiet_NaN();
	Expect("invalid light", test.Centre(), 0, 0, 0);
	frame.light.direction[2] = 1;
	frame.light.multiplier = 1;
	frame.light.sun = false;
	frame.light.color = { 1, .5f, .25f };
	Expect("moon transfer", test.Centre(), w, w * .21404114f, w * .05087609f);
	frame.light.sun = true;
	frame.light.linearMath = true;
	frame.light.multiplier = .5f;
	frame.light.horizon = { 1, .5f, .25f };
	frame.light.skyAmount = 1;
	frame.volume = true;
	Expect("combined rays", test.Centre(), 1 + w, .5f + w * .21404114f, .25f + w * .05087609f);

	// Cross the 232-pixel workgroup boundary in both axes, and leave the
	// remainder of the output allocation untouched at a non-even render size.
	frame.light.multiplier = 0;
	for (const bool vertical : { false, true }) {
		const render::Extent size = vertical ? render::Extent{ 4, 501 } : render::Extent{ 501, 4 };
		const render::Extent active = vertical ? render::Extent{ 1, 487 } : render::Extent{ 487, 1 };
		std::vector<float> z(size.width * size.height);
		const UINT stride = vertical ? size.width : 1;
		for (UINT i = 240; i < 487; ++i)
			z[i * stride] = 1;
		const auto pixels = test.Draw(size, active, z);
		Require(pixels[239 * stride][0] < base[0] + .03f && pixels[240 * stride][0] > base[0] + .8f &&
		        pixels[486 * stride][0] > base[0] + .8f, "depth edge or final blur workgroup");
		Expect("outside active region", pixels[487 * stride], 0, 0, 0);
	}
	Expect("resized", test.Centre(), 1, .5f, .25f);
	test.renderer.Reset();
	const auto compile = test.compiler.pixel;
	test.compiler.pixel = [compile](const wchar_t* path, const Defines& defs) {
		return std::wstring_view(path).ends_with(L"SunRaysPS.hlsl") ? winrt::com_ptr<ID3D11PixelShader>{} : compile(path, defs);
	};
	frame.light.multiplier = 1;
	Expect("failed shaft shader", test.Centre(1, true), 1, .5f, .25f);
	Require(test.result.volume && !test.result.shafts, "failed shader suppressed the other pass");
	std::printf("Effects11 ray WARP checks passed (%d frames)\n", test.draws);
}
