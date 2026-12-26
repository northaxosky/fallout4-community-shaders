#pragma once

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
		BeginFrame(frameNumber);
		effects.frameCount = values.at("seed");
		auto& world = GetWorld();
		if (api) {
			const auto prefix = (renderFolder / a_preset).string();
			api->SetCaptureFilePathTemplate(prefix.c_str());
			api->StartFrameCapture(world.device.get(), nullptr);
			if (!api->IsFrameCapturing())
				throw std::runtime_error("RenderDoc could not start the capture");
			api->SetCaptureTitle(a_preset.c_str());
		}
		const bool drawn = effects.ExecuteEffects(scene.view.get(), depth.view.get(), bloom.view.get(), avg.view.get());
		if (api && !api->EndFrameCapture(world.device.get(), nullptr))
			throw std::runtime_error("RenderDoc failed to save the capture");
		PrintLog("  draw: ");
		if (!drawn || !effects.textureOutput.texture)
			throw std::runtime_error("Replay produced no output");

		const auto save = [&](ID3D11Texture2D* a_target, const std::string& a_name, DXGI_FORMAT a_format, UINT a_stride) {
			DirectX::ScratchImage captured;
			winrt::check_hresult(DirectX::CaptureTexture(world.device.get(), world.context.get(), a_target, captured));
			const auto* image = captured.GetImage(0, 0, 0);
			if (!image || image->format != a_format || image->width != width || image->height != height)
				throw std::runtime_error("Unexpected replay output format for " + a_name);
			std::ofstream out(renderFolder / (a_name + ".bin"), std::ios::binary);
			for (UINT row = 0; row < height; ++row)
				out.write(reinterpret_cast<const char*>(image->pixels + row * image->rowPitch), width * a_stride);
			out.close();
			if (!out)
				throw std::runtime_error("Could not write the replay output");
		};
		save(effects.textureOutput.texture.get(), a_preset, DXGI_FORMAT_R10G10B10A2_UNORM, 4);
		if (Environment(L"FO4CS_E11_STAGES") == L"1") {
			save(effects.textureOriginal.texture.get(), "corrected", DXGI_FORMAT_R16G16B16A16_FLOAT, 8);
			auto& textures = TextureManager::GetSingleton();
			for (const auto& [key, name] : { std::pair{ "TextureSDRTemp", "post" }, std::pair{ "TextureSDRTemp2", "other" } }) {
				auto* texture = textures.FindCommonTexture(key);
				if (!texture || !texture->texture)
					throw std::runtime_error("Missing SDR intermediate");
				save(texture->texture.get(), name, DXGI_FORMAT_R10G10B10A2_UNORM, 4);
			}
		}
		std::cout << a_preset << " frame " << frameNumber << " seed " << effects.frameCount << " " << effects.enbEffect.GetImageTechnique()
				  << " + " << effects.enbEffectPostPass.GetSelectedTechnique() << '\n';
	}
};
