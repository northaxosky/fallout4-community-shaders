#include "Check.h"
#include "Effect.h"

namespace
{
	constexpr std::string_view kEffect = R"(
Texture2D<float4> TextureColor;
Texture2D<float4> TextureBloom;
Texture2D<float4> TextureAdaptation;

float4 Grade(float4 position : SV_Position) : SV_Target0
{
    int3 pixel = int3(position.xy, 0);
    float3 scene = TextureColor.Load(pixel).rgb;
    float bloom = TextureBloom.Load(pixel).r;
    float meter = TextureAdaptation.Load(pixel).r;
    return float4(scene.g, scene.r + bloom, scene.b * meter, 1);
}

technique11 GradeScene
{
    pass Draw { SetPixelShader(CompileShader(ps_5_0, Grade())); }
}
)";
}

int main()
{
	using winrt::com_ptr;
	com_ptr<ID3D11Device> device;
	com_ptr<ID3D11DeviceContext> context;
	CHECK_HR(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr, 0,
		D3D11_SDK_VERSION, device.put(), nullptr, context.put()));
	if (!device || !context)
		return 1;

	cs::features::effects11::Effect effect;
	std::string error;
	const auto load = [&](std::string_view a_source) {
		return effect.LoadFXFile(device.get(), { reinterpret_cast<const std::uint8_t*>(a_source.data()), a_source.size() }, error);
	};
	const auto& custom = effect.Select(false);
	const auto& original = effect.Select(true);
	CHECK(!load("") && !custom.pass);
	CHECK(load(kEffect) && error.empty());
	CHECK(!load("broken") && !error.empty());
	auto extra = std::string(kEffect);
	extra.insert(extra.rfind('}'), "pass Other { SetPixelShader(CompileShader(ps_5_0, Grade())); }");
	CHECK(!load(extra) && custom.pass);
	CHECK(!original.pass);
	const auto both = std::string(kEffect) + R"(
float4 Stock() : SV_Target0 { return float4(0.25, 0.5, 0.75, 1); }
technique11 ORIGINALPOSTPROCESS
{
    pass Draw { SetPixelShader(CompileShader(ps_5_0, Stock())); }
}
)";
	CHECK(load(both) && custom.pass && original.pass && custom.pass != original.pass);
	auto invalid = both;
	invalid.replace(invalid.rfind("SV_Target0"), 10, "SV_Target1");
	CHECK(!load(invalid) && custom.pass && original.pass);
	invalid = both;
	invalid.replace(invalid.find("ORIGINALPOSTPROCESS"), 19, "Other");
	CHECK(!load(invalid) && custom.pass && original.pass);
	auto wrong = std::string(kEffect);
	wrong.replace(wrong.find("SV_Target0"), 10, "SV_Target1");
	CHECK(!load(wrong) && custom.pass);

	const auto view = [&](DXGI_FORMAT a_format, UINT a_width) {
		D3D11_TEXTURE2D_DESC desc{ a_width, 1, 1, 1, a_format, { 1, 0 }, D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE };
		com_ptr<ID3D11Texture2D> texture;
		com_ptr<ID3D11ShaderResourceView> srv;
		CHECK_HR(device->CreateTexture2D(&desc, nullptr, texture.put()));
		CHECK_HR(device->CreateShaderResourceView(texture.get(), nullptr, srv.put()));
		return srv;
	};
	auto scene = view(DXGI_FORMAT_R11G11B10_FLOAT, 4);
	auto bloom = view(DXGI_FORMAT_R16G16B16A16_FLOAT, 2);
	auto meter = view(DXGI_FORMAT_R16_FLOAT, 1);
	auto integer = view(DXGI_FORMAT_R32_UINT, 1);
	if (!scene || !bloom || !meter || !integer)
		return 1;

	for (bool og : { false, true }) {
		ID3D11ShaderResourceView* views[]{ og ? bloom.get() : scene.get(), og ? scene.get() : bloom.get(), nullptr };
		context->PSSetShaderResources(0, 3, views);
		CHECK(!custom.ReadInputs(context.get(), og, false, nullptr).size.IsValid());
		CHECK(original.ReadInputs(context.get(), og, true, nullptr).size.width == 4);
		views[2] = integer.get();
		context->PSSetShaderResources(0, 3, views);
		CHECK(!custom.ReadInputs(context.get(), og, false, nullptr).size.IsValid());
		views[2] = meter.get();
		context->PSSetShaderResources(0, 3, views);
		auto inputs = custom.ReadInputs(context.get(), og, false, nullptr);
		CHECK(inputs.size.width == 4 && inputs.size.height == 1);
		CHECK(inputs.views[0] == scene && inputs.views[1] == bloom && inputs.views[2] == meter);
		CHECK(!custom.ReadInputs(context.get(), og, true, nullptr).size.IsValid());
		com_ptr<ID3D11Resource> output;
		scene->GetResource(output.put());
		CHECK(!custom.ReadInputs(context.get(), og, false, output.get()).size.IsValid());
		CHECK(!custom.ReadInputs(context.get(), og, false, nullptr, output.get()).size.IsValid());
	}
	CHECK(load(kEffect) && custom.pass && !original.pass);
	const auto loadPost = [&](std::string_view a_source) {
		return effect.LoadFXFile(device.get(), { reinterpret_cast<const std::uint8_t*>(a_source.data()), a_source.size() }, error,
			cs::features::effects11::Effect::Stage::kPost);
	};
	CHECK(!loadPost(kEffect));  // Bloom and luminance belong to the cinematic pass.
	constexpr std::string_view post = R"(
Texture2D<float4> TextureOriginal;
float4 Grade() : SV_Target0 { return TextureOriginal.Load(int3(0, 0, 0)); }
technique11 GradeScene { pass Draw { SetPixelShader(CompileShader(ps_5_0, Grade())); } }
)";
	CHECK(loadPost(post) && !custom.textures[0] && custom.textures[1]);
	CHECK(!loadPost(std::string(post) + "technique11 Other { pass Draw { SetPixelShader(CompileShader(ps_5_0, Grade())); } }"));
	CHECK(!load(post));
	constexpr std::string_view withDepth = R"(
Texture2D<float4> TextureColor;
Texture2D<float> TextureDepth;
float4 Grade() : SV_Target0 { return TextureColor.Load(int3(0, 0, 0)) * TextureDepth.Load(int3(0, 0, 0)); }
technique11 GradeScene { pass Draw { SetPixelShader(CompileShader(ps_5_0, Grade())); } }
)";
	CHECK(load(withDepth) && custom.depth);
	CHECK(!custom.Draw(context.get(), { { 4, 1 }, { scene, {}, {} } }, nullptr));
	CHECK(loadPost(withDepth) && custom.depth);
	auto badDepth = std::string(withDepth);
	badDepth.replace(badDepth.find("<float>"), 7, "<uint>");
	CHECK(!load(badDepth) && custom.depth);
	CHECK(load(kEffect) && !custom.depth);
	return cs::tests::failures != 0;
}
