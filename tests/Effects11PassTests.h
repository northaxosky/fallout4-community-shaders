#pragma once

// Included beside the synthetic preset helpers in Effects11Tests.cpp.
void TestPassOutputs()
{
	ResetWorld();
	auto& presets = PresetManager::GetSingleton();
	auto* context = GetWorld().context.get();
	const auto scene = Flat(8, .125f);
	const std::string common = std::string(CommonFxh) + R"(
float4 Colour() : SV_Target0 { return .75; }
float4 Other() : SV_Target1 { return .5; }
struct VertexOut { float4 p : SV_Position; };
[maxvertexcount(3)]
void Hide(triangle VertexOut v[3], inout TriangleStream<VertexOut> outStream)
{
	if (v[0].p.w < 0)
		for (int i = 0; i < 3; ++i)
			outStream.Append(v[i]);
}
)";
	const std::string valid = common + R"(
technique11 Draw {
	PASS(Colour)
	pass Inherited { SetVertexShader(CompileShader(vs_5_0, Vertex())); }
}
technique11 Draw1 { pass Next { SetVertexShader(CompileShader(vs_5_0, Vertex())); } }
)";
	WritePreset("PassOutputs", "[GLOBAL]\nUseEffect=true\n", { { "enbeffect.fx", valid } });
	CHECK(Activate("PassOutputs"));
	const auto original = Render(&scene);
	CHECK(original.drawn && Near(First(original).r, .75f));
	const auto file = PresetRoot("PassOutputs") / "enbseries/enbeffect.fx";
	for (const auto* shader : {
			 "SetPixelShader(NULL);",
			 "SetPixelShader(CompileShader(ps_5_0, Other()));",
			 "SetGeometryShader(CompileShader(gs_5_0, Hide())); SetPixelShader(CompileShader(ps_5_0, Colour()));",
			 "" }) {
		Write(file, common + "technique11 Draw { pass Bad { SetVertexShader(CompileShader(vs_5_0, Vertex())); " + shader + " } }");
		const bool accepted = presets.ReloadActive();
		const auto frame = Render(&scene);
		CHECK_MSG(!accepted && presets.GetSwitchError().contains("pass 0"), "Accepted an unsupported pass or failed for the wrong reason.");
		CHECK(frame.drawn && Near(First(frame).r, .75f));
		winrt::com_ptr<ID3D11GeometryShader> leaked;
		context->GSGetShader(leaked.put(), nullptr, nullptr);
		CHECK_MSG(!leaked, "The effect left a geometry shader on the engine context.");
		// A following engine-style VS/PS draw does not set GS. It must overwrite
		// the entire output even after a rejected pass with a geometry shader.
		auto& effects = EffectManager::GetSingleton();
		CHECK(effects.CopyTexture(scene.view.get(), effects.textureOutput.rtv.get(), false));
		context->OMSetRenderTargets(0, nullptr, nullptr);
		const auto copied = Read(&effects.textureOutput);
		CHECK(!copied.pixels.empty() && std::ranges::all_of(copied.pixels, [](const auto& pixel) { return Near(pixel.r, .125f); }));
		if (leaked)
			context->GSSetShader(nullptr, nullptr, 0);

		Write(file, valid);
		CHECK(presets.ReloadActive());
		CHECK(Near(First(Render(&scene)).r, .75f));
	}

	// Inheritance belongs to the current sequence, even after a binding changes.
	Write(file, common + R"(
bool Seed <string UIName="Seed";> = true;
technique11 Draw <string UIBinding0="Seed";> { PASS(Colour) }
technique11 Draw1 { pass Inherit { SetVertexShader(CompileShader(vs_5_0, Vertex())); } }
)");
	CHECK(presets.ReloadActive() && Near(First(Render(&scene)).r, .75f));
	auto* seed = Control(EffectManager::GetSingleton().enbEffect, "Seed");
	CHECK(seed != nullptr);
	if (seed) {
		seed->boolValue = false;
		const auto missing = Render(&scene);
		CHECK(!missing.drawn && !missing.threw);
		seed->boolValue = true;
		CHECK(Near(First(Render(&scene)).r, .75f));
	}
	// An invalid, disabled follow-up must not reject a usable preset.
	Write(file, common + R"(
bool Extra <string UIName="Extra";> = false;
technique11 Draw { PASS(Colour) }
technique11 Draw1 <string UIBinding0="Extra";> { PASS(Other) }
)");
	CHECK(presets.ReloadActive() && Near(First(Render(&scene)).r, .75f));
	auto* extra = Control(EffectManager::GetSingleton().enbEffect, "Extra");
	CHECK(extra != nullptr);
	if (extra) {
		extra->boolValue = true;
		const auto invalid = Render(&scene);
		CHECK(!invalid.drawn && !invalid.threw);
		CHECK(!Overlays::Manager::GetSingleton().SavePreset());
		CHECK(!fs::exists(UserOverrides("PassOutputs")));
		extra->boolValue = false;
		CHECK(Overlays::Manager::GetSingleton().SavePreset() && !fs::exists(UserOverrides("PassOutputs")));
		CHECK(Near(First(Render(&scene)).r, .75f));
	}
	for (const auto* assignment : {
			 "SetVertexShader(NULL); SetPixelShader(CompileShader(ps_5_0, Colour()));",
			 "SetVertexShader(CompileShader(vs_5_0, Vertex())); SetPixelShader(CompileShader(ps_5_0, Colour())); SetBlendState(NULL, float4(1,1,1,1), 0);",
			 "SetVertexShader(CompileShader(vs_5_0, Vertex())); SetPixelShader(NULL);" }) {
		Write(file, common + "bool Live <string UIName=\"Live\";> = true;\ntechnique11 Draw <string UIBinding0=\"Live\";> { pass Bad { " + assignment + " } }");
		CHECK(!presets.ReloadActive() && presets.GetSwitchError().contains("pass 0"));
		CHECK(Near(First(Render(&scene)).r, .75f));
	}
	Write(file, common + R"(
technique11 Draw <string UIName="Output";> { PASS(Colour) }
technique11 Unused { PASS(Other) }
)");
	CHECK(presets.ReloadActive() && Near(First(Render(&scene)).r, .75f));
	// FX11 exposes the applied target write mask only on the context.
	for (const auto mask : { "15", "0", "15" }) {
		Write(file, common + "BlendState Blend { RenderTargetWriteMask[0] = " + mask + R"(; };
technique11 Draw {
	pass Output {
		SetVertexShader(CompileShader(vs_5_0, Vertex()));
		SetPixelShader(CompileShader(ps_5_0, Colour()));
		SetBlendState(Blend, float4(1,1,1,1), 0xffffffff);
	}
}
)");
		CHECK(presets.ReloadActive());
		const auto frame = Render(&scene);
		CHECK(!frame.threw);
		if (*mask == '0')
			CHECK(!frame.drawn);
		else
			CHECK(frame.drawn && Near(First(frame).r, .75f));
	}
	RemovePreset("PassOutputs");
	ResetWorld();
}

void TestAdaptationMask()
{
	ResetWorld();
	auto& world = GetWorld();
	auto& camera = world.camera.emplace();
	using namespace DirectX;
	const auto view = XMMatrixTranslation(-100.0f, 12.0f, -8.0f);
	const auto projection = XMMatrixPerspectiveFovLH(XM_PIDIV2, 1.0f, 1.0f, 1000.0f);
	XMStoreFloat4x4(&camera.View, view);
	XMStoreFloat4x4(&camera.Projection, projection);
	XMStoreFloat4x4(&camera.ViewProjection, XMMatrixMultiply(view, projection));
	camera.ViewProjectionUnjittered = camera.PreviousViewProjectionUnjittered = camera.ViewProjection;
	CHECK(cs::engine::PrepareWorldCameraRecord(camera));
	world.resolution.widthRatio = .5f;
	world.resolution.heightRatio = .75f;
	const float unit = 1.0f / std::sqrt(21.0f);
	const std::array<float, 3> direction{ 2 * unit, unit, 4 * unit };
	world.sunDirection = direction;
	world.sunVisibility = 1.0f;

	// A translated camera sees the disc at (192, 96) in the resolved scene, off both axes.
	const auto scene = MakeTexture(256, 256, DXGI_FORMAT_R16G16B16A16_FLOAT, [](auto x, auto y) {
		const bool disk = x >= 188 && x < 196 && y >= 92 && y < 100;
		return Pixel{ disk ? .875f : .125f, .25f, .5f, 1 };
	});
	const auto meter = std::string(CommonFxh) + R"(
Texture2D TextureCurrent;
float4 SampleDisk() : SV_Target { return TextureCurrent.Load(int3(192,96,0)).rrrr; }
)";
	const auto effect = std::string(CommonFxh) + R"(
float4 Show() : SV_Target { return float4(TextureAdaptation.Load(int3(0,0,0)).r, TextureColor.Load(int3(192,96,0)).r, 0, 1); }
technique11 Draw { PASS(Show) }
)";
	const auto setPreset = [&](bool a_downsample) {
		const auto adaptation = meter + (a_downsample ? R"(
float4 SampleReduced() : SV_Target { return TextureCurrent.Load(int3(0,0,0)).rrrr; }
technique11 Downsample { PASS(SampleDisk) }
technique11 Draw { PASS(SampleReduced) }
)" :
														"technique11 Draw { PASS(SampleDisk) }");
		WritePreset("SunMask", "[GLOBAL]\nUseEffect=true\n[EFFECT]\nEnableAdaptation=true\nEnableProceduralSun=true\n[SKY]\nEnable=true\n",
			{ { "common.fxh", CommonFxh }, { "enbadaptation.fx", adaptation }, { "enbeffect.fx", effect } });
		CHECK(Activate("SunMask"));
	};
	setPreset(false);
	cs::render::ENBSettings settings{};
	settings.Enable = settings.EnableProceduralSun = 1;
	settings.SunBillboardTan = .25f;
	settings.ProceduralSunDiskCos = std::cos(XMConvertToRadians(2.0f));
	auto& adaptation = EffectManager::GetSingleton().enbAdaptation;
	const auto confirm = [&]() {
		adaptation.SetSunMask(frameNumber + 1, settings);
		adaptation.ConfirmSunMask(frameNumber + 1);
	};
	const auto measure = [&](float a_expected, const char* a_message) {
		const auto frame = Render(&scene);
		const auto pixel = First(frame);
		CHECK_MSG(frame.drawn && Near(pixel.r, a_expected, .02f) && Near(pixel.g, .875f), a_message);
		return pixel.r;
	};

	adaptation.SetSunMask(frameNumber + 1, settings);
	const auto pending = measure(.875f, "A frame upload without a matching sky draw masked the disc.");
	confirm();
	const auto masked = measure(.125f, "The confirmed disc was not excluded from metering or changed the original scene.");
	measure(.875f, "The previous frame's mask survived a skipped sky draw.");
	confirm();
	adaptation.ClearSunMask();
	measure(.875f, "Late injection disable left the mask active.");
	settings.EnableProceduralSun = 0;
	confirm();
	measure(.875f, "The non-procedural sun was masked.");
	settings.EnableProceduralSun = 1;
	world.skyHidden = true;
	confirm();
	measure(.875f, "A hidden sky changed metering.");
	world.skyHidden = false;
	world.sunVisibility = 0.0f;
	confirm();
	measure(.875f, "An invisible disc changed metering.");
	world.sunVisibility = 1.0f;
	world.sunDirection = std::array<float, 3>{ -2 * unit, -unit, -4 * unit };
	confirm();
	measure(.875f, "A sun behind the camera changed metering.");
	world.sunDirection = direction;
	confirm();
	setPreset(true);
	measure(.875f, "A preset reload retained an earlier draw's mask.");
	confirm();
	const auto reduced = measure(.125f, "Downsample did not receive the masked texture.");
	world.camera.reset();
	confirm();
	measure(.875f, "A missing camera retained an earlier draw's mask.");
	std::cout << "  Adaptation disc, pending " << pending << ", confirmed " << masked << ", with Downsample " << reduced << '\n';
	RemovePreset("SunMask");
}

void TestPassInputs()
{
	std::cout << "Effects11 pass inputs\n";
	TestAdaptationMask();
	ResetWorld();
	auto& effects = EffectManager::GetSingleton();
	const auto adaptation = std::string(CommonFxh) + R"(
Texture2D<float> TextureDepth;
bool ReadMeter <string UIName="ReadMeter";> = false;
float4 Meter() : SV_Target { return TextureDepth.Load(int3(0, 0, 0)); }
technique11 Draw <string UIBinding0="ReadMeter";> { PASS(Meter) }
)";
	const auto effect = std::string(CommonFxh) + R"(
Texture2D RenderTargetRGBA64F;
float4 Seed() : SV_Target { return float4(.25, 0, 0, 1); }
float4 AddPixel() : SV_Target { return RenderTargetRGBA64F.Load(int3(0, 0, 0)) + float4(.125, 0, 0, 0); }
struct Sampled { float4 position : SV_Position; float value : TEXCOORD0; };
Sampled ReadVertex(float3 position : POSITION, float2 uv : TEXCOORD0)
{
	Sampled output;
	output.position = float4(position, 1);
	output.value = RenderTargetRGBA64F.Load(int3(0, 0, 0)).r;
	return output;
}
float4 AddVertex(Sampled input) : SV_Target { return float4(input.value + .125, 0, 0, 1); }
float4 Show() : SV_Target
{
	return float4(RenderTargetRGBA64F.Load(int3(0, 0, 0)).r,
		TextureColor.Load(int3(0, 0, 0)).r, TextureAdaptation.Load(int3(0, 0, 0)).r, 1);
}
technique11 Draw <string UIName="Draw"; string RenderTarget="RenderTargetRGBA64F";> { PASS(Seed) }
technique11 Draw1 <string RenderTarget="RenderTargetRGBA64F";> {
	PASS(AddPixel)
	pass VertexRead { SetVertexShader(CompileShader(vs_5_0, ReadVertex())); SetPixelShader(CompileShader(ps_5_0, AddVertex())); }
}
technique11 Draw2 { PASS(Show) }
)";
	WritePreset("PassInputs", "[GLOBAL]\nUseEffect=true\n[EFFECT]\nEnableAdaptation=true\n[COLORCORRECTION]\nBrightness=0.5\nGammaCurve=2\n",
		{ { "common.fxh", CommonFxh }, { "enbadaptation.fx", adaptation }, { "enbeffect.fx", effect } });
	CHECK(Activate("PassInputs"));
	CHECK(effects.IsPresetLoaded());
	const auto scene = Flat(11, -.5f, .25f, 5);
	const auto first = Render(&scene);
	CHECK_MSG(!effects.NeedsDepth() && first.drawn, "An inactive adaptation helper required depth.");
	CHECK_MSG(Near(First(first).r, .5f), "Named target feedback lost the pixel pass, vertex pass or final restored binding.");
	CHECK_MSG(Near(First(first).g, .125f), "A side pass replaced the chain input.");
	if (auto* control = Control(effects.enbAdaptation, "ReadMeter")) {
		control->boolValue = true;
		CHECK_MSG(effects.NeedsDepth() && !Render(&scene).drawn, "The enabled adaptation helper did not require depth.");
		const auto depth = MakeTexture(11, 5, DXGI_FORMAT_R32_FLOAT, [](auto, auto) { return Pixel{ .625f, 0, 0, 1 }; });
		const auto metered = Render(&scene, &depth);
		CHECK_MSG(metered.drawn && Near(First(metered).b, .625f), "The adaptation helper did not read the supplied depth.");
		control->boolValue = false;
		CHECK_MSG(!effects.NeedsDepth(), "A disabled helper kept a stale depth requirement.");
	} else {
		FAIL("Missing adaptation helper control.");
	}

	// Exercise the alternate path even when this WARP version supports typed loads.
	const auto native = Read(&effects.textureOriginal);
	struct RestoreCorrection
	{
		EffectManager& owner;
		winrt::com_ptr<ID3D11ComputeShader> shader;
		~RestoreCorrection() { owner.colorCorrectionComputeShader = std::move(shader); }
	} restore{ effects, std::move(effects.colorCorrectionComputeShader) };
	CHECK(effects.colorCorrectionPixelShader);
	const auto fallback = Render(&scene);
	const auto corrected = Read(&effects.textureOriginal);
	CHECK_MSG(fallback.drawn && Near(First(fallback).r, .5f) && Near(First(fallback).g, .125f), "SRV correction failed.");
	CHECK(corrected.width == 11 && corrected.height == 5 && Finite(corrected));
	CHECK(native.pixels.size() == corrected.pixels.size());
	float peakCorrectionError = 0.0f;
	for (std::size_t i = 0; i < std::min(native.pixels.size(), corrected.pixels.size()); ++i) {
		const auto& ref = native.pixels[i];
		const auto& pixel = corrected.pixels[i];
		peakCorrectionError = std::max({ peakCorrectionError, std::abs(pixel.r - ref.r), std::abs(pixel.g - ref.g), std::abs(pixel.b - ref.b) });
		CHECK_MSG(Near(pixel.r, .125f, .0011f) && Near(pixel.g, .045f, .0011f) && Near(pixel.b, .08f, .0011f) && pixel.a == 1,
			"SRV correction changed gamma, brightness, dither range or converted alpha.");
		CHECK_MSG(Near(pixel.r, ref.r, .00015f) && Near(pixel.g, ref.g, .00015f) && Near(pixel.b, ref.b, .00015f),
			"SRV and native colour correction differ.");
	}
	std::cout << "  Colour correction path " << (restore.shader ? "typed FP16 UAV" : "separate SRV and RTV")
			  << ", peak RGB difference from forced SRV " << peakCorrectionError << '\n';
	const auto resized = MakeTexture(9, 7, DXGI_FORMAT_R16G16B16A16_FLOAT, [](auto, auto) { return Pixel{ .5f, .5f, .5f, .25f }; });
	const auto second = Render(&resized);
	CHECK_MSG(second.drawn && Near(First(second).r, .5f) && !effects.textureOriginalUAV, "The fallback required a UAV after resize.");
	const auto half = Read(&effects.textureOriginal);
	CHECK_MSG(half.width == 9 && half.height == 7 && !half.pixels.empty() && half.pixels.front().a == .25f, "FP16 alpha was lost.");
	RemovePreset("PassInputs");
	ResetWorld();
}
