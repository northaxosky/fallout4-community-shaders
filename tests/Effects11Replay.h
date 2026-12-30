#pragma once

#include "Effects11Trace.h"

// Optional offline fixture. The source is an archived cinematic pass, before
// the game's LUT, temporal AA and UI. Only the test process loads RenderDoc.
struct RecordedFrame
{
	fs::path source;
	nlohmann::json values;
	RENDERDOC_API_1_7_0* api = nullptr;
	bool hardware = false;

	void Initialize()
	{
		const auto manifest = ReadFile(source / "frame.json");
		if (manifest.empty())
			throw std::runtime_error("Missing replay frame.json");
		values = nlohmann::json::parse(manifest);
		const auto width = values.at("width").get<UINT>();
		const auto height = values.at("height").get<UINT>();
		if (width < 2 || height < 2 || width > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION || height > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION)
			throw std::runtime_error("Invalid replay dimensions");
		if (!source.is_absolute() || !renderFolder.is_absolute() || fs::weakly_canonical(source) == fs::weakly_canonical(renderFolder))
			throw std::runtime_error("Use separate absolute input and output folders for replay");
		fs::create_directories(renderFolder);
		hardware = Environment(L"FO4CS_E11_HARDWARE") == L"1";
		const auto path = Environment(L"FO4CS_E11_RENDERDOC");
		if (!path.empty()) {
			if (!hardware || !path.is_absolute() || path.filename() != L"renderdoc.dll" || !fs::is_regular_file(path))
				throw std::runtime_error("Choose hardware and an absolute RenderDoc DLL path");
			auto dll = LoadLibraryExW(path.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
			auto get = dll ? reinterpret_cast<pRENDERDOC_GetAPI>(GetProcAddress(dll, "RENDERDOC_GetAPI")) : nullptr;
			if (!get || get(eRENDERDOC_API_Version_1_7_0, reinterpret_cast<void**>(&api)) != 1 || !api)
				throw std::runtime_error("Cannot load the RenderDoc API");
			api->MaskOverlayBits(eRENDERDOC_Overlay_None, eRENDERDOC_Overlay_None);
			api->SetCaptureKeys(nullptr, 0);
		}
		CreateEngine(width, height, hardware);
		auto adapterDevice = GetWorld().device.as<IDXGIDevice>();
		winrt::com_ptr<IDXGIAdapter> adapter;
		winrt::check_hresult(adapterDevice->GetAdapter(adapter.put()));
		DXGI_ADAPTER_DESC desc{};
		winrt::check_hresult(adapter->GetDesc(&desc));
		std::cout << "Replay adapter " << winrt::to_string(desc.Description) << ", " << width << " x " << height << '\n';
	}

	Texture Load(const char* a_file, DXGI_FORMAT a_format, UINT a_width, UINT a_height) const
	{
		const auto path = source / a_file;
		if (fs::file_size(path) != std::uint64_t(a_width) * a_height * 4)
			throw std::runtime_error(std::string("Wrong payload size for ") + a_file);
		const auto data = ReadFile(path);
		if (data.size() != std::uint64_t(a_width) * a_height * 4)
			throw std::runtime_error("Incomplete texture read");
		const D3D11_TEXTURE2D_DESC desc{ a_width, a_height, 1, 1, a_format, { 1, 0 }, D3D11_USAGE_IMMUTABLE, D3D11_BIND_SHADER_RESOURCE };
		const D3D11_SUBRESOURCE_DATA pixels{ data.data(), 4 * a_width };
		Texture result;
		auto* device = GetWorld().device.get();
		winrt::check_hresult(device->CreateTexture2D(&desc, &pixels, result.texture.put()));
		winrt::check_hresult(device->CreateShaderResourceView(result.texture.get(), nullptr, result.view.put()));
		return result;
	}

	void SetWorld() const
	{
		ResetWorld();
		auto& world = GetWorld();
		world.currentWeather = values.at("weather");
		world.previousWeather = values.at("previous");
		world.hour = values.at("hour").get<float>();
		world.transition = values.at("transition");
		world.interior = !values.at("exterior").get<bool>();
		world.sunDirection = values.at("sun").get<std::array<float, 3>>();
		world.sunVisibility = values.at("visibility");
		world.hasCell = true;
		world.worldSpace = values.at("world");
		world.location = values.at("location");
		world.frame.resets = static_cast<cs::render::ResetMask>(cs::render::ResetReason::kLoad);
		auto matrix = [&](const char* key) { return DirectX::XMFLOAT4X4(values.at(key).get<std::array<float, 16>>().data()); };
		auto& camera = world.camera.emplace();
		camera.View = matrix("view");
		camera.Projection = matrix("projection");
		camera.ViewProjection = matrix("viewProjection");
		camera.ViewProjectionUnjittered = matrix("viewProjectionUnjittered");
		camera.PreviousViewProjectionUnjittered = matrix("prevViewProjectionUnjittered");
		camera.PosAdjust = DirectX::XMFLOAT4(values.at("position").get<Vector>().data());
		camera.PreviousPosAdjust = DirectX::XMFLOAT4(values.at("previousPosition").get<Vector>().data());
		if (!cs::engine::PrepareWorldCameraRecord(camera))
			throw std::runtime_error("Invalid camera record");
		const auto params = values.at("imageSpace").get<std::array<float, 14>>();
		const ImageSpace imageSpace{ params[0], params[1], params[2], params[3], params[4], params[5], params[6], params[7], params[8], params[9], { params[10], params[11], params[12] }, params[13] };
		SetImageSpace(&imageSpace);
		SetFieldOfView(values.at("fov"));
		timer = values.at("timer").get<Vector>();
		frameNumber = values.at("frame");
		SetEngineFrame(frameNumber);
		ENBHelper::Update();
	}

	// Seed only the recorded history pixels. Let the preset redraw its own
	// measurement grids, swap the real textures and handle a final load.
	template <class Draw>
	void CheckHistory(const nlohmann::json& a_config, Draw a_draw) const
	{
		const auto count = a_config.at("frames").get<UINT>();
		const auto seconds = a_config.at("seconds").get<float>();
		if (!count || count > 256 || !std::isfinite(seconds) || seconds <= 0)
			throw std::runtime_error("Invalid history interval");
		auto& effects = EffectManager::GetSingleton();
		auto& world = GetWorld();
		const bool adapt = a_config.contains("adapt");
		const auto output = [&](bool a_meter) {
			winrt::com_ptr<ID3D11ShaderResourceView> srv;
			if (a_meter) {
				srv.copy_from(effects.enbAdaptation.GetOutputSRV());
			} else if (auto* focus = effects.enbDepthOfField.GetCachedVariable("TextureFocus")) {
				winrt::check_hresult(focus->AsShaderResource()->GetResource(srv.put()));
			}
			if (!srv)
				throw std::runtime_error("Missing focus or adaptation output");
			winrt::com_ptr<ID3D11Resource> resource;
			srv->GetResource(resource.put());
			auto texture = resource.as<ID3D11Texture2D>();
			D3D11_TEXTURE2D_DESC desc{};
			texture->GetDesc(&desc);
			if (desc.Width != 1 || desc.Height != 1 || desc.Format != DXGI_FORMAT_R32_FLOAT || desc.Usage != D3D11_USAGE_DEFAULT)
				throw std::runtime_error("Expected a one-pixel R32 history");
			return texture;
		};
		const auto seed = [&](bool a_meter) {
			const auto value = a_config.at(a_meter ? "adapt" : "focus").get<float>();
			if (!std::isfinite(value))
				throw std::runtime_error("Non-finite history seed");
			const auto texture = output(a_meter);
			world.context->UpdateSubresource(texture.get(), 0, nullptr, &value, sizeof(value), 0);
			if (Read(texture.get()).At(0, 0).r != value)
				throw std::runtime_error("Could not seed the active history");
		};
		seed(false);
		if (adapt)
			seed(true);

		for (UINT i = 0; i <= count; ++i) {
			world.frame.resets = i == count ? static_cast<cs::render::ResetMask>(cs::render::ResetReason::kLoad) : 0;
			BeginFrame(++frameNumber);
			effects.frameCount = values.at("seed");
			effects.commonData.timer[3] = seconds;
			if (!a_draw())
				throw std::runtime_error("History frame did not render");
			const auto sample = [&](bool a_meter) {
				const auto input = Read(a_meter ? effects.enbAdaptation.textureCurrent.texture.get() :
												  effects.enbDepthOfField.effectTextureCache.at("TextureReadFocus").texture.get());
				if (input.width != 16 || input.height != 16)
					throw std::runtime_error("Expected a 16x16 history input");
				std::array<float, 256> grid{};
				for (size_t j = 0; j < grid.size(); ++j)
					grid[j] = input.pixels[j].r;
				const auto weights = a_meter ? Variable(effects.enbAdaptation, "AdaptationParameters") : Variable(effects.enbDepthOfField, "DofParameters");
				return nlohmann::json{ { "weight", weights[3] }, { "grid", grid }, { "output", Read(output(a_meter).get()).At(0, 0).r } };
			};
			nlohmann::json stage{ { "focus", sample(false) } };
			if (adapt)
				stage["adapt"] = sample(true);
			std::cout << "History " << stage.dump() << '\n';
		}
	}

	void Run(const std::string& a_preset) const
	{
		const auto width = values.at("width").get<UINT>();
		const auto height = values.at("height").get<UINT>();
		const auto scene = Load("scene.bin", DXGI_FORMAT_R11G11B10_FLOAT, width, height);
		const auto depth = Load("canonical.bin", DXGI_FORMAT_R32_FLOAT, width, height);
		const auto bloom = Load("bloom.bin", DXGI_FORMAT_R11G11B10_FLOAT, width / 2, height / 2);
		const auto avg = Load("avg.bin", DXGI_FORMAT_R11G11B10_FLOAT, 1, 1);
		SetWorld();
		auto& manager = PresetManager::GetSingleton();
		manager.DiscoverPresets();
		if (!manager.SetActivePreset(a_preset))
			throw std::runtime_error("Cannot select the requested replay preset");
		auto& effects = EffectManager::GetSingleton();
		effects.Initialize();
		PrintLog("  load: ");
		if (!effects.IsInitialized() || !effects.IsPresetLoaded() || effects.GetFailedEffectCount() || manager.GetActivePresetId() != a_preset)
			throw std::runtime_error("Failed to initialise the complete preset");
		if (const auto controls = Environment(L"FO4CS_E11_MANUAL"); !controls.empty()) {
			std::istringstream valuesIn(controls.string());
			float brightness{}, gamma{};
			if (!(valuesIn >> brightness >> gamma) || !std::isfinite(brightness) || !std::isfinite(gamma))
				throw std::runtime_error("Expected brightness and gamma for replay.");
			auto& settings = SettingManager::GetSingleton();
			settings.SetValue<float>(effects.ids.brightness, brightness);
			settings.SetValue<float>(effects.ids.gammaCurve, gamma);
		}
		if (Environment(L"FO4CS_E11_FORCE_CS") == L"1") {
			if (!effects.colorCorrectionComputeShader)
				throw std::runtime_error("No typed FP16 UAV support for the compute check.");
			effects.colorCorrectionPixelShader = nullptr;
		}
		BeginFrame(frameNumber);
		effects.frameCount = values.at("seed");
		auto& world = GetWorld();
		DrawTrace trace;
		const bool observe = Environment(L"FO4CS_E11_TRACE") == L"1";
		if (observe)
			world.observePass = [&](std::string_view name) noexcept { trace.Observe(name); };
		const REX::TScopeExit clear{ [&] { world.observePass = {}; } };
		if (api) {
			const auto prefix = (renderFolder / a_preset).string();
			api->SetCaptureFilePathTemplate(prefix.c_str());
			api->StartFrameCapture(world.device.get(), nullptr);
			if (!api->IsFrameCapturing())
				throw std::runtime_error("RenderDoc could not start the capture");
			api->SetCaptureTitle(a_preset.c_str());
		}
		const auto draw = [&] { return effects.ExecuteEffects(scene.view.get(), depth.view.get(), bloom.view.get(), avg.view.get()); };
		const bool drawn = draw();
		if (api && !api->EndFrameCapture(world.device.get(), nullptr))
			throw std::runtime_error("RenderDoc failed to save the capture");
		PrintLog("  draw: ");
		if (!drawn || !effects.textureOutput.texture)
			throw std::runtime_error("Replay produced no output");

		const auto save = [&](ID3D11Texture2D* a_target, const std::string& a_name, DXGI_FORMAT a_format, UINT a_stride, nlohmann::json* a_hashes) {
			if (!a_target)
				throw std::runtime_error("Missing replay target for " + a_name);
			DirectX::ScratchImage captured;
			winrt::check_hresult(DirectX::CaptureTexture(world.device.get(), world.context.get(), a_target, captured));
			const auto* image = captured.GetImage(0, 0, 0);
			if (!image || image->format != a_format || image->width != width || image->height != height)
				throw std::runtime_error("Unexpected replay output format for " + a_name);
			if (a_hashes) {
				cs::bcrypt_hash::Stream hash(cs::bcrypt_hash::Algorithm::kSha256);
				for (UINT row = 0; row < height; ++row)
					if (!hash.Update(image->pixels + row * image->rowPitch, width * a_stride))
						throw std::runtime_error("Cannot hash replay row");
				cs::sha256::Sha256Result digest;
				if (!hash.Finish(digest.bytes))
					throw std::runtime_error("Cannot finish replay hash");
				(*a_hashes)[a_name] = cs::sha256::Sha256ToHex(digest);
				return;
			}
			std::ofstream out(renderFolder / (a_name + ".bin"), std::ios::binary);
			for (UINT row = 0; row < height; ++row)
				out.write(reinterpret_cast<const char*>(image->pixels + row * image->rowPitch), width * a_stride);
			out.close();
			if (!out)
				throw std::runtime_error("Could not write the replay output");
		};
		const auto stages = [&](nlohmann::json* a_hashes) {
			save(effects.textureOutput.texture.get(), a_preset, DXGI_FORMAT_R10G10B10A2_UNORM, 4, a_hashes);
			if (Environment(L"FO4CS_E11_STAGES") == L"1") {
				save(effects.textureOriginal.texture.get(), "corrected", DXGI_FORMAT_R16G16B16A16_FLOAT, 8, a_hashes);
				auto& textures = TextureManager::GetSingleton();
				for (const auto& [key, name] : { std::pair{ "TextureSDRTemp", "post" }, std::pair{ "TextureSDRTemp2", "other" } }) {
					auto* texture = textures.FindCommonTexture(key);
					if (!texture || !texture->texture)
						throw std::runtime_error("Missing SDR intermediate");
					save(texture->texture.get(), name, DXGI_FORMAT_R10G10B10A2_UNORM, 4, a_hashes);
				}
			}
		};
		stages(nullptr);
		// Keep the preset and GPU resources alive across edits. Advance only
		// the host frame. Hold the recorded timer and dither seed constant.
		if (const auto series = Environment(L"FO4CS_E11_SERIES"); !series.empty()) {
			if (api || observe || !Environment(L"FO4CS_E11_MANUAL").empty() || Environment(L"FO4CS_E11_STAGES") != L"1")
				throw std::runtime_error("Use a separate stage replay for the edit sequence");
			if (!effects.colorCorrectionPixelShader && Environment(L"FO4CS_E11_FORCE_CS") != L"1")
				throw std::runtime_error("Missing correction pixel shader");
			auto& settings = SettingManager::GetSingleton();
			const auto edits = nlohmann::json::parse(series.string());
			if (!edits.is_array() || edits.empty())
				throw std::runtime_error("Expected a sequence of brightness and gamma values");
			world.frame.resets = {};
			for (const auto& entry : edits) {
				if (!entry.is_array() || entry.size() != 2)
					throw std::runtime_error("Expected brightness and gamma for each edit");
				const auto [brightness, gamma] = entry.get<std::array<float, 2>>();
				if (!std::isfinite(brightness) || !std::isfinite(gamma))
					throw std::runtime_error("Non-finite replay edit");
				settings.SetValue<float>(effects.ids.brightness, brightness);
				settings.SetValue<float>(effects.ids.gammaCurve, gamma);
				BeginFrame(++frameNumber);
				effects.frameCount = values.at("seed");
				if (!draw())
					throw std::runtime_error("Edit did not advance the scene");
				nlohmann::json hashes;
				stages(&hashes);
				std::cout << "Adjustment " << hashes.dump() << '\n';
			}
		}
		if (const auto history = Environment(L"FO4CS_E11_HISTORY"); !history.empty()) {
			if (api || observe || !Environment(L"FO4CS_E11_SERIES").empty() || !Environment(L"FO4CS_E11_MANUAL").empty())
				throw std::runtime_error("Use a separate replay for the history test");
			CheckHistory(nlohmann::json::parse(history.string()), draw);
		}
		if (observe)
			trace.Save();
		std::cout << a_preset << " frame " << frameNumber << " seed " << effects.frameCount << " " << effects.enbEffect.GetImageTechnique()
				  << " + " << effects.enbEffectPostPass.GetSelectedTechnique() << '\n';
	}
};
