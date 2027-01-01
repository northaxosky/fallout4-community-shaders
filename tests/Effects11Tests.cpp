#include "Check.h"
#include "Effects11TestEngine.h"

#include "DropScene.h"
#include "ENBExtender.h"
#include "ENBHelper.h"
#include "Editor/SettingAccess.h"
#include "EffectManager.h"
#include "LightingSettings.h"
#include "MaterialSettings.h"
#include "Overlays/PresetOverlays.h"
#include "PresetManager.h"
#include "RE/N/NVGodrays.h"
#include "SceneHandoff.h"
#include "SettingManager.h"
#include "TextureManager.h"
#include "Utils/BCryptHash.h"
#include "Utils/CSBuffer.h"
#include "Utils/CSSha256.h"
#include "Utils/FileSystem.h"
#include "WeatherManager.h"
#include "WorldSettings.h"

#include <DirectXTex.h>
#include <REX/TScopeExit.h>
#include <RenderDoc/include/renderdoc_app.h>
#include <d3d11_1.h>
#include <winioctl.h>

#include <bit>
#include <chrono>
#include <cstdlib>
#include <d3d11shader.h>
#include <d3dcompiler.h>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <map>
#include <sstream>

namespace
{
	using namespace cs::tests::effects11;
	namespace fs = std::filesystem;

	struct Pixel
	{
		float r, g, b, a;
	};

	struct Image
	{
		std::uint32_t width = 0;
		std::uint32_t height = 0;
		std::vector<Pixel> pixels;

		const Pixel& At(std::uint32_t a_x, std::uint32_t a_y) const { return pixels[static_cast<std::size_t>(a_y) * width + a_x]; }
		bool operator==(const Image& a_other) const
		{
			return width == a_other.width && height == a_other.height &&
			       std::memcmp(pixels.data(), a_other.pixels.data(), pixels.size() * sizeof(Pixel)) == 0;
		}
	};

	struct Texture
	{
		winrt::com_ptr<ID3D11Texture2D> texture;
		winrt::com_ptr<ID3D11ShaderResourceView> view;
	};

	using Vector = std::array<float, 4>;
	using PixelSource = std::function<Pixel(std::uint32_t, std::uint32_t)>;

	fs::path gameRoot;
	fs::path presetLibrary;
	fs::path renderFolder;
	std::uint32_t frameNumber = 1000;

	int differences = 0;

	// A behaviour of the earlier host that the port does not have. The check holds the port to what it does now; the line names both.
	void Difference(bool a_portBehaviour, std::string_view a_text, int a_line)
	{
		++differences;
		std::cout << "  PORT_DIFFERS: " << a_text << '\n';
		if (!a_portBehaviour)
			cs::tests::Fail(std::string("The port no longer behaves as recorded: ") + std::string(a_text), a_line);
	}
#define PORT_DIFFERS(a_portBehaviour, a_text) Difference(static_cast<bool>(a_portBehaviour), a_text, __LINE__)

	bool Near(float a_value, float a_expected, float a_tolerance = 0.005f)
	{
		return std::abs(a_value - a_expected) <= a_tolerance;
	}

	bool Near(const Vector& a_value, const Vector& a_expected, float a_tolerance = 1e-4f)
	{
		return Near(a_value[0], a_expected[0], a_tolerance) && Near(a_value[1], a_expected[1], a_tolerance) &&
		       Near(a_value[2], a_expected[2], a_tolerance) && Near(a_value[3], a_expected[3], a_tolerance);
	}

	std::string Text(const Vector& a_value)
	{
		return std::format("{{{}, {}, {}, {}}}", a_value[0], a_value[1], a_value[2], a_value[3]);
	}

	std::string Text(const Pixel& a_value)
	{
		return std::format("({:.4f}, {:.4f}, {:.4f}, {:.4f})", a_value.r, a_value.g, a_value.b, a_value.a);
	}

	fs::path ExecutableDirectory()
	{
		wchar_t buffer[MAX_PATH]{};
		const auto size = GetModuleFileNameW(nullptr, buffer, MAX_PATH);
		if (!size || size >= MAX_PATH)
			throw std::runtime_error("Cannot locate the Effects11 test folder");
		return fs::path(buffer).parent_path();
	}

	fs::path Environment(const wchar_t* a_name)
	{
		std::wstring value(32768, L'\0');
		value.resize(GetEnvironmentVariableW(a_name, value.data(), static_cast<DWORD>(value.size())));
		return value;
	}

	void Write(const fs::path& a_path, std::string_view a_text)
	{
		fs::create_directories(a_path.parent_path());
		std::ofstream file(a_path, std::ios::binary | std::ios::trunc);
		file.write(a_text.data(), static_cast<std::streamsize>(a_text.size()));
	}

	std::string ReadFile(const fs::path& a_path)
	{
		std::ifstream file(a_path, std::ios::binary);
		return { std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>() };
	}

	// Every file under a folder with a hash of its bytes, to show that a preset is left as its author shipped it.
	std::map<std::string, std::uint64_t> HashTree(const fs::path& a_root)
	{
		std::map<std::string, std::uint64_t> result;
		for (const auto& entry : fs::recursive_directory_iterator(a_root)) {
			if (!entry.is_regular_file())
				continue;
			std::uint64_t hash = 14695981039346656037ull;
			for (const unsigned char byte : ReadFile(entry.path()))
				hash = (hash ^ byte) * 1099511628211ull;
			result[fs::relative(entry.path(), a_root).generic_string()] = hash;
		}
		return result;
	}

	Texture MakeTexture(std::uint32_t a_width, std::uint32_t a_height, DXGI_FORMAT a_format, const PixelSource& a_pixel, UINT a_extraBindings = 0)
	{
		std::vector<Pixel> source(static_cast<std::size_t>(a_width) * a_height);
		for (std::uint32_t y = 0; y < a_height; ++y)
			for (std::uint32_t x = 0; x < a_width; ++x)
				source[static_cast<std::size_t>(y) * a_width + x] = a_pixel(x, y);

		DirectX::Image image{ a_width, a_height, DXGI_FORMAT_R32G32B32A32_FLOAT, a_width * sizeof(Pixel), source.size() * sizeof(Pixel), reinterpret_cast<std::uint8_t*>(source.data()) };
		DirectX::ScratchImage converted;
		const DirectX::Image* upload = &image;
		if (a_format != DXGI_FORMAT_R32G32B32A32_FLOAT) {
			winrt::check_hresult(DirectX::Convert(image, a_format, DirectX::TEX_FILTER_FORCE_NON_WIC, DirectX::TEX_THRESHOLD_DEFAULT, converted));
			upload = converted.GetImage(0, 0, 0);
		}

		Texture result;
		D3D11_TEXTURE2D_DESC desc{};
		desc.Width = a_width;
		desc.Height = a_height;
		desc.MipLevels = 1;
		desc.ArraySize = 1;
		desc.Format = a_format;
		desc.SampleDesc.Count = 1;
		desc.Usage = D3D11_USAGE_DEFAULT;
		desc.BindFlags = D3D11_BIND_SHADER_RESOURCE | a_extraBindings;
		const D3D11_SUBRESOURCE_DATA data{ upload->pixels, static_cast<UINT>(upload->rowPitch), 0 };
		auto* device = GetWorld().device.get();
		winrt::check_hresult(device->CreateTexture2D(&desc, &data, result.texture.put()));
		winrt::check_hresult(device->CreateShaderResourceView(result.texture.get(), nullptr, result.view.put()));
		return result;
	}

	// The earlier suite's scene: one colour, 4 pixels high.
	Texture Flat(std::uint32_t a_width, float a_red = 0.2f, float a_alpha = 1.0f, std::uint32_t a_height = 4)
	{
		return MakeTexture(a_width, a_height, DXGI_FORMAT_R32G32B32A32_FLOAT, [=](std::uint32_t, std::uint32_t) { return Pixel{ a_red, 0.3f, 0.4f, a_alpha }; });
	}

	Image Read(ID3D11Texture2D* a_texture)
	{
		Image result;
		if (!a_texture)
			return result;
		DirectX::ScratchImage captured;
		winrt::check_hresult(DirectX::CaptureTexture(GetWorld().device.get(), GetWorld().context.get(), a_texture, captured));
		DirectX::ScratchImage converted;
		const DirectX::Image* image = captured.GetImage(0, 0, 0);
		if (image->format != DXGI_FORMAT_R32G32B32A32_FLOAT) {
			winrt::check_hresult(DirectX::Convert(*image, DXGI_FORMAT_R32G32B32A32_FLOAT, DirectX::TEX_FILTER_FORCE_NON_WIC, DirectX::TEX_THRESHOLD_DEFAULT, converted));
			image = converted.GetImage(0, 0, 0);
		}
		result.width = static_cast<std::uint32_t>(image->width);
		result.height = static_cast<std::uint32_t>(image->height);
		result.pixels.resize(image->width * image->height);
		for (std::size_t y = 0; y < image->height; ++y)
			std::memcpy(&result.pixels[y * image->width], image->pixels + y * image->rowPitch, image->width * sizeof(Pixel));
		return result;
	}

	Image Read(const TextureManager::Texture* a_texture)
	{
		return Read(a_texture ? a_texture->texture.get() : nullptr);
	}

	// Raw 32-bit float RGBA with a two-integer header, for the comparison against the earlier host.
	void Save(const Image& a_image, const std::string& a_name)
	{
		if (renderFolder.empty() || a_image.pixels.empty())
			return;
		fs::create_directories(renderFolder);
		std::ofstream file(renderFolder / (a_name + ".f32"), std::ios::binary | std::ios::trunc);
		file.write(reinterpret_cast<const char*>(&a_image.width), sizeof(a_image.width));
		file.write(reinterpret_cast<const char*>(&a_image.height), sizeof(a_image.height));
		file.write(reinterpret_cast<const char*>(a_image.pixels.data()), static_cast<std::streamsize>(a_image.pixels.size() * sizeof(Pixel)));
		file.close();
		CHECK_MSG(file, "Could not write an Effects11 comparison image.");
	}

	bool Finite(const Image& a_image)
	{
		return !a_image.pixels.empty() && std::ranges::all_of(a_image.pixels, [](const Pixel& a_pixel) {
			return std::isfinite(a_pixel.r) && std::isfinite(a_pixel.g) && std::isfinite(a_pixel.b) && std::isfinite(a_pixel.a);
		});
	}

	Pixel Mean(const Image& a_image)
	{
		double sum[4]{};
		for (const auto& pixel : a_image.pixels) {
			sum[0] += pixel.r;
			sum[1] += pixel.g;
			sum[2] += pixel.b;
			sum[3] += pixel.a;
		}
		const double count = a_image.pixels.empty() ? 1.0 : static_cast<double>(a_image.pixels.size());
		return { static_cast<float>(sum[0] / count), static_cast<float>(sum[1] / count), static_cast<float>(sum[2] / count), static_cast<float>(sum[3] / count) };
	}

	float MaxDifference(const Image& a_left, const Image& a_right)
	{
		if (a_left.width != a_right.width || a_left.height != a_right.height)
			return 1e9f;
		float result = 0;
		for (std::size_t i = 0; i < a_left.pixels.size(); ++i) {
			result = std::max({ result, std::abs(a_left.pixels[i].r - a_right.pixels[i].r), std::abs(a_left.pixels[i].g - a_right.pixels[i].g),
				std::abs(a_left.pixels[i].b - a_right.pixels[i].b) });
		}
		return result;
	}

	std::vector<std::string> PrintLog(std::string_view a_prefix, bool a_all = false)
	{
		auto lines = TakeLog();
		for (const auto& line : lines) {
			if (a_all || line.starts_with("error") || line.starts_with("warning") || line.starts_with("critical"))
				std::cout << a_prefix << line << '\n';
		}
		return lines;
	}

	bool Logged(const std::vector<std::string>& a_lines, std::string_view a_text)
	{
		return std::ranges::any_of(a_lines, [&](const std::string& a_line) { return a_line.contains(a_text); });
	}

	Vector Variable(Effect& a_effect, const char* a_name)
	{
		Vector value{ -999, -999, -999, -999 };
		if (auto* effect = a_effect.GetEffect()) {
			auto* variable = effect->GetVariableByName(a_name);
			if (variable && variable->IsValid())
				variable->GetRawValue(value.data(), 0, sizeof(value));
		}
		return value;
	}

	Effect::UIVariable* Control(Effect& a_effect, std::string_view a_name)
	{
		const auto found = std::ranges::find_if(a_effect.uiVariables, [&](const Effect::UIVariable& a_variable) { return a_variable.name == a_name; });
		return found == a_effect.uiVariables.end() ? nullptr : &*found;
	}

	fs::path UserOverrides(std::string_view a_preset)
	{
		const auto root = GetWorld().userDirectory / "FO4CommunityShaders" / "Effects11" / "Overrides";
		return a_preset.empty() ? root / "Data.ini" : root / "Effects11" / (std::string(a_preset) + ".ini");
	}

	// A fixture preset: enbseries.ini and the files of enbseries. An empty name is the Legacy install under Data.
	fs::path PresetRoot(std::string_view a_name)
	{
		return a_name.empty() ? gameRoot / "Data" : presetLibrary / a_name;
	}

	void WritePreset(std::string_view a_name, std::string_view a_ini, const std::map<std::string, std::string>& a_files)
	{
		const auto root = PresetRoot(a_name);
		fs::remove_all(root / "enbseries");
		fs::remove(root / "enbseries.ini");
		fs::remove(UserOverrides(a_name));
		Write(root / "enbseries.ini", a_ini);
		fs::create_directories(root / "enbseries");
		for (const auto& [file, text] : a_files)
			Write(root / "enbseries" / file, text);
	}

	void RemovePreset(std::string_view a_name)
	{
		const auto root = PresetRoot(a_name);
		fs::remove_all(root / "enbseries");
		fs::remove(root / "enbseries.ini");
		if (!a_name.empty())
			fs::remove_all(root);
		PresetManager::GetSingleton().DiscoverPresets();
	}

	// Selects a preset and loads it from disk, as a new host did in the earlier suite.
	bool Activate(const std::string& a_name)
	{
		auto& presets = PresetManager::GetSingleton();
		presets.DiscoverPresets();
		if (presets.GetActivePresetId() == a_name)
			return presets.ReloadActive();
		return presets.SwitchPreset(a_name, false);
	}

	void ResetWorld()
	{
		auto& world = GetWorld();
		world.camera.reset();
		world.frame = {};
		world.resolution = {};
		world.currentWeather = world.previousWeather = 0;
		world.transition = 1.0f;
		world.hour = 13.0f;
		world.interior = world.skylessInterior = world.skyHidden = false;
		world.sunDirection.reset();
		world.sunVisibility = 0.0f;
		world.hasCell = false;
		world.worldSpace = world.location = world.lightingTemplate = 0;
		SetImageSpace(nullptr);
		SetFieldOfView(70.0f);
	}

	constexpr Vector FixedTimer{ 0.1f, 60.0f, 1.0f, 1.0f / 60.0f };
	Vector timer = FixedTimer;

	// What Effects11::CheckCommonData does once a frame before the cinematic draw. The wall-clock timer and the dither seed are replaced by fixed values.
	void BeginFrame(std::uint32_t a_frame)
	{
		SetEngineFrame(a_frame);
		GetWorld().frame.engineFrame = a_frame;
		auto& effects = EffectManager::GetSingleton();
		effects.UpdateCommonData();
		std::ranges::copy(timer, effects.commonData.timer);
		effects.frameCount = 1;
		const auto& common = effects.GetCommonData();
		auto& settings = SettingManager::GetSingleton();
		settings.SetTimeOfDayData(common.timeOfDay1, common.timeOfDay2);
		settings.SetWeatherBlendFactors(effects.currentWeatherID, effects.previousWeatherID, common.weather[2]);
	}

	struct Frame
	{
		bool drawn = false;
		bool threw = false;
		Image output;
	};

	Frame Render(const Texture* a_scene, const Texture* a_depth = nullptr, const Texture* a_bloom = nullptr, const Texture* a_adaptation = nullptr, bool a_sameFrame = false)
	{
		if (!a_sameFrame)
			++frameNumber;
		BeginFrame(frameNumber);
		auto& effects = EffectManager::GetSingleton();
		Frame result;
		try {
			result.drawn = effects.ExecuteEffects(a_scene ? a_scene->view.get() : nullptr, a_depth ? a_depth->view.get() : nullptr,
				a_bloom ? a_bloom->view.get() : nullptr, a_adaptation ? a_adaptation->view.get() : nullptr);
		} catch (const std::exception& error) {
			result.threw = true;
			std::cout << "  frame " << frameNumber << " threw: " << error.what() << '\n';
		} catch (const winrt::hresult_error& error) {
			result.threw = true;
			std::cout << "  frame " << frameNumber << " threw HRESULT 0x" << std::hex << static_cast<std::uint32_t>(error.code()) << std::dec << '\n';
		}
		if (result.drawn)
			result.output = Read(effects.textureOutput.texture.get());
		return result;
	}

	Pixel First(const Frame& a_frame)
	{
		return a_frame.output.pixels.empty() ? Pixel{ -1, -1, -1, -1 } : a_frame.output.pixels.front();
	}

	const char* const CommonFxh = R"(
float4 Vertex(float3 position : POSITION, float2 uv : TEXCOORD0) : SV_Position { return float4(position, 1); }
#define PASS(fn) pass P { SetVertexShader(CompileShader(vs_5_0, Vertex())); SetPixelShader(CompileShader(ps_5_0, fn())); }
Texture2D TextureColor;
Texture2D TextureAdaptation;
)";

	// Stock REACTOR 1.8.0, as the earlier suite's TestReactor ran it.
	void TestReactor(const fs::path& a_source)
	{
		std::cout << "REACTOR\n";
		ResetWorld();
		const auto root = PresetRoot("REACTOR");
		const auto before = HashTree(root);
		CHECK_MSG(before == HashTree(a_source), "The REACTOR copy differs from the stock preset.");

		auto& presets = PresetManager::GetSingleton();
		presets.DiscoverPresets();
		CHECK_MSG(presets.SetActivePreset("REACTOR"), "Library preset discovery failed.");

		auto& effects = EffectManager::GetSingleton();
		auto& settings = SettingManager::GetSingleton();
		const auto loadStart = std::chrono::steady_clock::now();
		effects.Initialize();
		const auto loadTime = std::chrono::duration<double>(std::chrono::steady_clock::now() - loadStart).count();
		const auto loadLog = PrintLog("  load: ");
		std::cout << "  first load " << loadTime << " s\n";
		CHECK_MSG(effects.IsInitialized(), "EffectManager did not initialise its common resources.");
		CHECK_MSG(effects.IsPresetLoaded(), "Stock REACTOR enbeffect.fx did not compile.");
		CHECK_MSG(!Logged(loadLog, "D3DCompile failed"), "A stock REACTOR file needed a second compile attempt.");

		const auto stages = effects.AllEffects();
		std::size_t compiled = 0;
		constexpr std::size_t draws[]{ 1, 10, 17, 6, 1, 1, 7 };
		std::size_t tessellated = 0, passes = 0;
		for (std::size_t i = 0; i < stages.size(); ++i) {
			auto* effect = stages[i];
			compiled += effect->IsFilePresent() && effect->IsCompiled();
			const auto technique = effect == &effects.enbDepthOfField ? effects.enbDepthOfField.GetImageTechnique() :
			                       effect == &effects.enbAdaptation   ? std::string("Draw") :
			                                                            effect->GetSelectedTechnique();
			const auto sequence = effect->techniques.find(technique);
			const std::size_t count = sequence == effect->techniques.end() ? 0 : sequence->second.size();
			std::cout << "  " << effect->GetName() << ": " << technique << ", " << count << " draws, " << effect->uiVariables.size() << " controls\n";
			for (const auto& error : effect->GetErrors())
				std::cout << "    error: " << error << '\n';
			for (const auto& warning : effect->GetWarnings())
				std::cout << "    warning: " << warning << '\n';
			CHECK_MSG(count == draws[i], "REACTOR technique or follow-up draw mismatch.");

			// The preset host accepts fullscreen vertex and pixel shaders.
			for (const auto& [name, infos] : effect->techniques)
				for (const auto& info : infos) {
					D3DX11_TECHNIQUE_DESC desc{};
					info.technique->GetDesc(&desc);
					for (UINT pass = 0; pass < desc.Passes; ++pass) {
						++passes;
						auto* effectPass = info.technique->GetPassByIndex(pass);
						D3DX11_PASS_SHADER_DESC shaders[3]{};
						effectPass->GetGeometryShaderDesc(&shaders[0]);
						effectPass->GetHullShaderDesc(&shaders[1]);
						effectPass->GetDomainShaderDesc(&shaders[2]);
						for (const auto& shader : shaders) {
							D3DX11_EFFECT_SHADER_DESC shaderDesc{};
							if (shader.pShaderVariable && shader.pShaderVariable->IsValid() &&
								SUCCEEDED(shader.pShaderVariable->GetShaderDesc(shader.ShaderIndex, &shaderDesc)) && shaderDesc.pBytecode)
								++tessellated;
						}
					}
				}
		}
		std::cout << "  " << passes << " passes, " << tessellated << " geometry, hull or domain shaders\n";
		CHECK_MSG(compiled == 7, "Expected all seven REACTOR 1.8.0 stages.");
		CHECK(effects.GetFailedEffectCount() == 0);
		CHECK_MSG(tessellated == 0, "A stock REACTOR pass sets a geometry, hull or domain shader.");
		CHECK_MSG(std::ranges::any_of(effects.enbEffect.GetWarnings(), [](const std::string& a_warning) { return a_warning.contains("NVOverlay5.png"); }),
			"A missing texture was not reported.");

		// Every visible control holds the value its stage ini gives it.
		std::size_t mismatches = 0, missing = 0, checkedControls = 0;
		for (auto* effect : stages) {
			auto section = effect->GetName();
			std::ranges::transform(section, section.begin(), [](char c) { return static_cast<char>(std::toupper(static_cast<unsigned char>(c))); });
			const auto ini = (root / "enbseries" / (effect->GetName() + ".ini")).string();
			for (const auto& control : effect->uiVariables) {
				if (control.isLabel || control.isReadOnly || control.isHidden || control.isDefine || !control.effectVariable)
					continue;
				const auto key = Effect::GetVariableIniKey(control);
				const int components = Effect::GetComponentCount(control.type);
				const auto read = [&](const std::string& a_key, std::string& a_out) {
					char buffer[512]{};
					const auto length = GetPrivateProfileStringA(section.c_str(), a_key.c_str(), "", buffer, sizeof(buffer), ini.c_str());
					a_out.assign(buffer, length);
					return length != 0;
				};
				std::string text;
				++checkedControls;
				if (control.type == Effect::UIVariableType::Bool) {
					if (!read(key, text)) {
						++missing;
						continue;
					}
					std::ranges::transform(text, text.begin(), [](char c) { return static_cast<char>(std::tolower(static_cast<unsigned char>(c))); });
					mismatches += (text == "true" || text == "1") != control.boolValue;
				} else if (control.type == Effect::UIVariableType::Int) {
					if (!read(key, text)) {
						++missing;
						continue;
					}
					mismatches += std::atoi(text.c_str()) != control.intValue;
				} else if (control.type == Effect::UIVariableType::Float) {
					if (!read(key, text)) {
						++missing;
						continue;
					}
					mismatches += static_cast<float>(std::atof(text.c_str())) != control.floatValue;
				} else if (Effect::IsPerComponentVector(control)) {
					for (int c = 0; c < components; ++c) {
						if (!read(key + Effect::kComponentSuffixes[c], text)) {
							++missing;
							continue;
						}
						mismatches += static_cast<float>(std::atof(text.c_str())) != control.vectorValue[c];
					}
				} else {
					if (!read(key, text)) {
						++missing;
						continue;
					}
					std::ranges::replace(text, ',', ' ');
					std::istringstream values(text);
					for (int c = 0; c < components; ++c) {
						float value = -999;
						values >> value;
						mismatches += value != control.vectorValue[c];
					}
				}
			}
		}
		std::cout << "  controls checked " << checkedControls << ", without an ini key " << missing << ", mismatched " << mismatches << '\n';
		CHECK_MSG(mismatches == 0, "REACTOR control mismatch.");
		CHECK_MSG(missing == 0, "A REACTOR control has no setting in its stage ini.");

		CHECK_MSG(effects.NeedsDepth(), "REACTOR did not request cinematic depth.");
		CHECK_MSG(!settings.GetValue<bool>("UseOriginalColorFilter", "EFFECT"), "REACTOR must opt out of the game LUT.");
		CHECK_MSG(settings.GetValue<bool>("DisableGameDepthOfField", "EFFECT"), "REACTOR requested suppression of native depth of field.");
		CHECK(settings.GetValue<bool>("UseEffect", "GLOBAL"));
		CHECK(!settings.GetValue<bool>("EnableDithering", "EFFECT"));

		const auto scene = Flat(32);
		const auto depth = MakeTexture(32, 4, DXGI_FORMAT_R32_FLOAT, [](std::uint32_t, std::uint32_t) { return Pixel{ 0.95f, 0, 0, 1 }; });
		auto& world = GetWorld();
		world.currentWeather = 0x1B9FD;
		world.previousWeather = 0x1D670E;
		world.hour = 13.0f;
		world.camera.emplace();
		DirectX::XMStoreFloat4x4(&world.camera->Projection, DirectX::XMMatrixPerspectiveFovLH(1.2f, 16.0f / 9.0f, 15.0f, 300000.0f));

		// A reset on every frame gives each frame the same histories, as the earlier suite did.
		world.frame.resets = static_cast<cs::render::ResetMask>(cs::render::ResetReason::kLoad);
		const auto original = Render(&scene, &depth);
		PrintLog("  draw: ");
		CHECK_MSG(original.drawn, "ExecuteEffects did not write the output for stock REACTOR.");
		CHECK_MSG(Finite(original.output), "The chain output holds a value that is not finite.");
		CHECK(original.output.width == 32 && original.output.height == 4);
		const Vector enbWeather{ effects.commonData.enbWeather[0], effects.commonData.enbWeather[1], effects.commonData.enbWeather[2], effects.commonData.enbWeather[3] };
		std::cout << "  weather " << Text(enbWeather) << ", output " << Text(First(original)) << '\n';
		CHECK_MSG(Near(enbWeather, { 32, 1, 1, 13 }), "Unexpected REACTOR weather mapping.");
		const Vector time1{ effects.commonData.timeOfDay1[0], effects.commonData.timeOfDay1[1], effects.commonData.timeOfDay1[2], effects.commonData.timeOfDay1[3] };
		const Vector time2{ effects.commonData.timeOfDay2[0], effects.commonData.timeOfDay2[1], effects.commonData.timeOfDay2[2], effects.commonData.timeOfDay2[3] };
		const auto amounts = Variable(effects.enbEffect, "ENBParams01");
		CHECK_MSG(Near(time1, { 0, 0, 1, 0 }) && Near(time2, { 0, 0, 0, 0 }) && Near(effects.commonData.eNightDayFactor, 1.0f, 1e-4f) && Near(amounts, { 1, 1, 0, 0 }),
			"Wrong REACTOR daylight or bloom and lens amounts.");
		CHECK_MSG(Near(Variable(effects.enbAdaptation, "AdaptationParameters"), { 0, 65535, 0, 1 }) && Near(Variable(effects.enbDepthOfField, "DofParameters"), { 0, 0, 1, 1 }),
			"Focus, aperture or exposure interpolated from an empty history.");

		// Without a reset the histories blend at the preset's own rates.
		world.frame.resets = 0;
		const auto second = Render(&scene, &depth);
		const auto adaptation = Variable(effects.enbAdaptation, "AdaptationParameters");
		const auto focus = Variable(effects.enbDepthOfField, "DofParameters");
		std::cout << "  adaptation " << Text(adaptation) << ", focus " << Text(focus) << '\n';
		// REACTOR has no Aperture technique, so there is no aperture history to blend with.
		CHECK_MSG(second.drawn && Near(adaptation, { 0, 65535, 0, timer[3] / 0.35f }) && Near(focus, { 0, 0, 1, timer[3] / 0.12f }),
			"Wrong REACTOR adaptation or focus timing.");
		world.frame.resets = static_cast<cs::render::ResetMask>(cs::render::ResetReason::kLoad);

		world.currentWeather = world.previousWeather = 0x14F4E;
		BeginFrame(++frameNumber);
		CHECK_MSG(effects.commonData.enbWeather[0] == 38, "Expected storm group 38.");
		world.currentWeather = 0x1B9FD;
		world.previousWeather = 0x1D670E;

		world.interior = true;
		world.currentWeather = world.previousWeather = 0;
		world.hour = 1.0f;
		BeginFrame(++frameNumber);
		{
			const auto& common = effects.commonData;
			const Vector indoorWeather{ common.enbWeather[0], common.enbWeather[1], common.enbWeather[2], common.enbWeather[3] };
			const Vector indoor1{ common.timeOfDay1[0], common.timeOfDay1[1], common.timeOfDay1[2], common.timeOfDay1[3] };
			const Vector indoor2{ common.timeOfDay2[0], common.timeOfDay2[1], common.timeOfDay2[2], common.timeOfDay2[3] };
			std::cout << "  indoor weather " << Text(indoorWeather) << ", time " << Text(indoor1) << ' ' << Text(indoor2) << ", night-day " << common.eNightDayFactor << '\n';
			CHECK_MSG(Near(indoor1, { 0, 0, 0, 0 }) && Near(indoor2, { 0, 0, 0, 1 }) && Near(common.eNightDayFactor, 0.0f, 1e-4f) && Near(indoorWeather, { 0, 0, 1, 1 }),
				"Wrong indoor REACTOR fallback without weather.");
		}
		world.interior = false;
		world.currentWeather = 0x1B9FD;
		world.previousWeather = 0x1D670E;
		world.hour = 13.0f;

		const auto repeat = Render(&scene, &depth);
		std::cout << "  repeat differs from the first frame by " << MaxDifference(original.output, repeat.output) << '\n';
		CHECK_MSG(repeat.output == original.output, "Two reset frames with the same inputs differ.");

		// The render ratio only scales the game's bloom; REACTOR draws its own.
		world.resolution.widthRatio = 0.75f;
		world.resolution.heightRatio = 0.5f;
		CHECK_MSG(Render(&scene, &depth).output == original.output, "Scene scaling changed custom REACTOR bloom.");
		world.resolution = {};

		ImageSpace imageSpace{ 1, 1, 1, 0, 1, 1, 1, 1, 1, 0, { 0, 0, 0 }, 0 };
		SetImageSpace(&imageSpace);
		const auto neutral = Render(&scene, &depth);
		CHECK_MSG(neutral.output == original.output, "Neutral image-space data changed the frame.");
		imageSpace.fadeAmount = 2.0f / 255;
		SetImageSpace(&imageSpace);
		const auto nightEye = Render(&scene, &depth);
		imageSpace.fadeAmount = 0.5f;
		SetImageSpace(&imageSpace);
		const auto fade = Render(&scene, &depth);
		SetImageSpace(nullptr);

		// The user's edit of one control, kept outside the preset folder.
		Write(UserOverrides("REACTOR"), "[enbeffect.fx]\r\n|- tm1: exposure bias (ev) (day)=-4\r\n");
		CHECK(Activate("REACTOR"));
		PrintLog("  reload: ");
		const auto reduced = Render(&scene, &depth);
		fs::remove(UserOverrides("REACTOR"));
		const auto reloadStart = std::chrono::steady_clock::now();
		CHECK(Activate("REACTOR"));
		const auto reloadTime = std::chrono::duration<double>(std::chrono::steady_clock::now() - reloadStart).count();
		PrintLog("  reload: ");
		const auto restored = Render(&scene, &depth);
		std::cout << "  red channel: original " << First(original).r << ", reduced exposure " << First(reduced).r << ", Night Eye " << First(nightEye).r
				  << ", ordinary fade " << First(fade).r << ", restored " << First(restored).r << "; reload " << reloadTime << " s\n";
		CHECK_MSG(First(original).r > First(reduced).r + 0.05f, "Day exposure override had no effect.");
		CHECK_MSG(std::abs(First(original).r - First(nightEye).r) > 0.05f, "Night Eye ignored its image-space marker.");
		CHECK_MSG(fade.output == original.output, "An ordinary fade leaked into the preset or history survived reset.");
		CHECK_MSG(restored.output == original.output, "Original preset was not restored.");

		CHECK_MSG(HashTree(root) == before, "Loading, drawing or overriding changed the author's REACTOR files.");
		ResetWorld();
	}

	const char* const SyntheticIni =
		"[GLOBAL]\nUseEffect=true\n[effect]\nEnableAdaptation=1\nEnablePostPassShader=true\nEnableDepthOfField=true\nEnableBloom=true\nEnableLens=true\n"
		"[WEATHER]\nEnableMultipleWeathers=true\n[TIMEOFDAY]\nDayTime=12\n";

	std::map<std::string, std::string> SyntheticFiles()
	{
		return {
			{ "_weatherlist.ini", "[WEATHER007]\nFileName=Sun.ini\nWeatherIDs=0x12345, 00ABCDEF\n[weather002]\nFileName=Fog.ini\nWeatherIDs=99\n" },
			{ "Sun.ini", "[LENS]\nAmountDay=2\n" },
			{ "Fog.ini", "[LENS]\nAmountDay=0.5\n" },
			{ "common.fxh", CommonFxh },
			{ "enbdepthoffield.fx", R"(
#include "common.fxh"
Texture2D TextureCurrent, TextureAperture, TextureFocus;
float4 DofParameters;
float4 AperturePS() : SV_Target { return 0.25; }
float4 ReadPS() : SV_Target { return 0.75; }
float4 FocusPS() : SV_Target { return TextureCurrent.Load(int3(0,0,0)).rrrr; }
float4 ColorPS() : SV_Target { return TextureColor.Load(int3(0,0,0)) * (TextureAperture.Load(int3(0,0,0)).r + TextureFocus.Load(int3(0,0,0)).r); }
technique11 Aperture { PASS(AperturePS) }
technique11 ReadFocus { PASS(ReadPS) }
technique11 Focus { PASS(FocusPS) }
technique11 Draw { PASS(ColorPS) }
)" },
			{ "enbbloom.fx", R"(
#include "common.fxh"
Texture2D TextureDownsampled;
float4 Bloom() : SV_Target { uint w, h; TextureDownsampled.GetDimensions(w,h); return w == 1024 ? 0.5 : 0; }
technique11 Draw { PASS(Bloom) }
)" },
			{ "enblens.fx", R"(
#include "common.fxh"
float4 Lens() : SV_Target { uint w, h; TextureColor.GetDimensions(w,h); return w == 1024 ? 0.5 : 0; }
technique11 Draw { PASS(Lens) }
)" },
			{ "enbadaptation.fx", R"(
#include "common.fxh"
Texture2D TextureCurrent, TexturePrevious;
float4 Measure() : SV_Target { uint w, h; TextureCurrent.GetDimensions(w,h); return w == 256 && TextureCurrent.Load(int3(0,0,0)).r > 0.1 ? 0.5 : 0; }
float4 AdaptationParameters;
float4 Meter() : SV_Target { return TexturePrevious.Load(int3(0,0,0)).rrrr * TextureCurrent.Load(int3(0,0,0)).r * step(0.01, AdaptationParameters.w); }
void MeterQuad(inout float4 pos : SV_POSITION, inout float2 uv : TEXCOORD0) { pos.w = 1; }
technique11 Downsample {
	pass P { SetVertexShader(CompileShader(vs_5_0, MeterQuad())); SetPixelShader(CompileShader(ps_5_0, Measure())); }
}
bool UpdateMeter <string UIName="UpdateMeter";> = true;
technique11 Draw <string UIBinding0="UpdateMeter";> { PASS(Meter) }
)" },
			{ "enbeffect.fx", R"(
#include "common.fxh"
Texture2D RenderTargetR16F;
float4 WeatherAndTime, Params01[7], ENBParams01;
Texture2D TextureBloom, TextureLens;
float ScaleValue <string UIName="Scale"; string UIGroup="Colour";> = 0.0;
float4 Black() : SV_Target { return 0; }
float4 Side() : SV_Target { return all(Params01[4] == 1) ? TextureColor.Load(int3(0,0,0)).rrrr * ScaleValue : 0; }
float4 Color() : SV_Target { return float4(RenderTargetR16F.Load(int3(0,0,0)).r, WeatherAndTime.x * ENBParams01.x * Params01[2].x * (TextureBloom.Load(int3(0,0,0)).r + TextureLens.Load(int3(0,0,0)).r), TextureAdaptation.Load(int3(0,0,0)).r, 1); }
float4 Extra() : SV_Target { return TextureColor.Load(int3(0,0,0)) + float4(0.1,0,0,0); }
technique11 Off <string UIName="Off";> { PASS(Black) }
technique11 On <string UIName="On"; string RenderTarget="RenderTargetR16F";> { PASS(Side) }
technique11 On1 { PASS(Color) }
technique11 On2 { PASS(Extra) }
)" },
			{ "enbeffect.fx.ini", "[ENBEFFECT.FX]\nTECHNIQUE=2\nColour.Scale=2.0\n" },
			{ "enbeffectpostpass.fx", R"(
#include "common.fxh"
float4 Post() : SV_Target { return TextureColor.Load(int3(0,0,0)) - float4(0,0.1,0,0); }
Texture2D TextureOriginal;
float4 Copy() : SV_Target { return TextureColor.Load(int3(0,0,0)); }
float4 VerifyOriginal() : SV_Target { float4 c = TextureColor.Load(int3(0,0,0)); c.g = TextureOriginal.Load(int3(0,0,0)).g - 0.1; return c; }
technique11 PostProcess { PASS(Post) }
technique11 PostProcess1 { PASS(Copy) }
technique11 PostProcess2 { PASS(VerifyOriginal) }
)" },
		};
	}

	// The earlier suite's seven-file fixture, installed as the Legacy preset under Data.
	void TestSynthetic()
	{
		std::cout << "Synthetic preset\n";
		ResetWorld();
		auto& presets = PresetManager::GetSingleton();
		auto& effects = EffectManager::GetSingleton();
		auto& settings = SettingManager::GetSingleton();

		// An incomplete Legacy install: the ini without enbeffect.fx.
		RemovePreset("");
		Write(PresetRoot("") / "enbseries.ini", "[GLOBAL]\nUseEffect=true\n");
		presets.DiscoverPresets();
		const auto legacy = [&] { return std::ranges::find_if(presets.GetPresets(), [](const auto& a_preset) { return a_preset.isLegacy; }); };
		std::cout << "  Legacy with an ini alone: valid " << (legacy() != presets.GetPresets().end() && legacy()->valid) << '\n';
		CHECK_MSG(legacy() != presets.GetPresets().end() && !legacy()->valid, "Incomplete preset was listed.");

		WritePreset("", SyntheticIni, SyntheticFiles());
		presets.DiscoverPresets();
		CHECK_MSG(legacy() != presets.GetPresets().end() && legacy()->valid, "Legacy preset discovery failed.");

		// A library preset that switches itself off.
		WritePreset("Disabled", "[GLOBAL]\nUseEffect=false\n", { { "enbeffect.fx", std::string(CommonFxh) + "float4 P() : SV_Target { return 0.5; }\ntechnique11 Draw { PASS(P) }\n" } });
		presets.DiscoverPresets();
		CHECK_MSG(std::ranges::any_of(presets.GetPresets(), [](const auto& a_preset) { return a_preset.id == "Disabled" && a_preset.valid; }), "Library preset discovery failed.");
		CHECK(Activate("Disabled"));
		TakeLog();
		CHECK_MSG(!settings.GetValue<bool>("UseEffect", "GLOBAL"), "UseEffect=false did not release ownership.");
		std::cout << "  disabled preset: UseEffect " << settings.GetValue<bool>("UseEffect", "GLOBAL") << ", loaded " << effects.IsPresetLoaded() << '\n';

		CHECK(Activate(""));
		const auto loadLog = PrintLog("  load: ");
		CHECK_MSG(effects.IsPresetLoaded(), "The synthetic preset did not load.");
		for (auto* effect : effects.AllEffects())
			for (const auto& error : effect->GetErrors())
				std::cout << "    " << effect->GetName() << " error: " << error << '\n';
		CHECK_MSG(effects.enbAdaptation.IsCompiled(), "Missing adaptation stage.");
		CHECK(!effects.enbEffectPrePass.IsFilePresent());
		std::cout << "  enbeffect.fx selected '" << effects.enbEffect.GetSelectedTechnique() << "'\n";

		auto& world = GetWorld();
		world.currentWeather = 0x03012345;
		world.previousWeather = 0x01000099;
		world.transition = 0.25f;
		world.hour = 12.0f;
		BeginFrame(++frameNumber);
		{
			const auto& common = effects.commonData;
			const Vector weather{ common.enbWeather[0], common.enbWeather[1], common.enbWeather[2], common.enbWeather[3] };
			const float lens = settings.GetInterpolatedTimeOfDayValue("Amount", "LENS");
			std::cout << "  weather " << Text(weather) << ", day " << common.timeOfDay1[2] << ", lens amount " << lens << '\n';
			CHECK_MSG(Near(weather, { 7, 2, 0.25f, 12 }) && Near(common.timeOfDay1[2], 1.0f, 1e-4f) && Near(lens, 0.875f, 1e-4f), "Weather or time mapping failed.");
		}
		world.previousWeather = 0;
		BeginFrame(++frameNumber);
		{
			const auto& common = effects.commonData;
			const Vector weather{ common.enbWeather[0], common.enbWeather[1], common.enbWeather[2], common.enbWeather[3] };
			std::cout << "  unfinished transition without an outgoing weather " << Text(weather) << '\n';
			CHECK_MSG(Near(weather, { 7, 2, 0.25f, 12 }) || Near(weather, { 7, 0, 0.25f, 12 }), "An unfinished transition lost its base weather.");
		}
		world.transition = 1.0f;
		BeginFrame(++frameNumber);
		{
			const auto& common = effects.commonData;
			const Vector weather{ common.enbWeather[0], common.enbWeather[1], common.enbWeather[2], common.enbWeather[3] };
			CHECK_MSG(Near(weather, { 7, 7, 1, 12 }), "A settled weather kept a stale outgoing shader group.");
		}
		world.interior = true;
		BeginFrame(++frameNumber);
		{
			const auto& common = effects.commonData;
			CHECK_MSG(common.timeOfDay1[0] + common.timeOfDay1[1] + common.timeOfDay1[2] + common.timeOfDay1[3] == 0 && Near(common.timeOfDay2[2], 1.0f, 1e-4f), "Interior weights failed.");
		}
		world.interior = false;
		world.previousWeather = 0x01000099;
		world.transition = 0.25f;

		auto scene = Flat(8);
		auto* context = GetWorld().context.get();
		context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_LINELIST);
		auto* bound = scene.view.get();
		context->PSSetShaderResources(0, 1, &bound);
		timer[3] = 0.25f;
		world.resolution.widthRatio = 0.75f;
		world.resolution.heightRatio = 0.5f;

		const auto render = [&](std::uint32_t a_width, float a_expected, float a_blend = 1.0f, bool a_sameFrame = false) {
			const auto frame = Render(&scene, nullptr, nullptr, nullptr, a_sameFrame);
			PrintLog("  draw: ");
			CHECK_MSG(frame.drawn, "The synthetic preset did not draw.");
			const auto focus = Variable(effects.enbDepthOfField, "DofParameters");
			CHECK_MSG(Near(focus, { 0, 0, a_blend, a_blend }), "Focus or aperture interpolated from an empty history.");
			const auto meter = Variable(effects.enbAdaptation, "AdaptationParameters");
			CHECK_MSG(Near(meter[3], a_blend, 1e-4f), "Exposure used an empty history or ignored the preset timing.");
			const auto pixel = First(frame);
			std::cout << "  frame " << frameNumber << ": " << Text(pixel) << ", focus " << Text(focus) << ", meter " << meter[3] << '\n';
			CHECK(frame.output.width == a_width);
			CHECK_MSG(Near(pixel.r, 0.5f) && Near(pixel.g, 0.6f) && Near(pixel.b, a_expected), "Unexpected colour, weather or adaptation output.");
			return frame;
		};
		render(8, 0.5f);
		render(8, 0.5f, 1.0f, true);
		D3D11_PRIMITIVE_TOPOLOGY topology{};
		context->IAGetPrimitiveTopology(&topology);
		winrt::com_ptr<ID3D11ShaderResourceView> restoredView;
		context->PSGetShaderResources(0, 1, restoredView.put());
		CHECK_MSG(topology == D3D11_PRIMITIVE_TOPOLOGY_LINELIST && restoredView.get() == bound, "Engine state was changed.");
		render(8, 0.25f, 0.25f);
		scene = Flat(16);
		render(16, 0.5f);
		world.frame.resets = static_cast<cs::render::ResetMask>(cs::render::ResetReason::kLoad);
		render(16, 0.5f);
		CHECK_MSG(!Render(nullptr, nullptr, nullptr, nullptr, true).drawn, "Null scene replayed an old image.");
		world.frame.resets = 0;

		if (auto* update = Control(effects.enbAdaptation, "UpdateMeter")) {
			update->boolValue = false;
			effects.enbAdaptation.UpdateUIVariables();
			render(16, 0.5f, 0.25f);
			update->boolValue = true;
			effects.enbAdaptation.UpdateUIVariables();
			render(16, 0.25f, 0.25f);
		} else {
			FAIL("The adaptation switch is not a control.");
		}
		timer = FixedTimer;
		world.resolution = {};

		const auto files = SyntheticFiles();
		Write(PresetRoot("") / "enbseries" / "enbeffect.fx", "invalid shader");
		const auto goodEffect = effects.enbEffect.effect;
		CHECK(!Activate(""));
		TakeLog();
		CHECK_MSG(effects.IsPresetLoaded() && effects.enbEffect.effect == goodEffect && Render(&scene).drawn,
			"A rejected shader lost the active effect.");
		Write(PresetRoot("") / "enbseries" / "enbeffect.fx", files.at("enbeffect.fx"));

		// UseOriginalPostProcessing: without ORIGINALPOSTPROCESS the game keeps the frame; with it that technique draws and the post pass still runs.
		std::string originalIni = SyntheticIni;
		originalIni.insert(originalIni.find("EnableAdaptation"), "UseOriginalPostProcessing=true\n");
		Write(PresetRoot("") / "enbseries.ini", originalIni);
		CHECK(Activate(""));
		TakeLog();
		CHECK_MSG(effects.IsPresetLoaded() && effects.enbEffect.LeavesFrameToGame(), "Original post-processing did not release ownership.");

		// The selected technique reads depth and ORIGINALPOSTPROCESS does not, so the chain draws without depth only under the switch.
		auto originalEffect = files.at("enbeffect.fx");
		const std::string extra = "float4 Extra() : SV_Target { return TextureColor.Load(int3(0,0,0)) + float4(0.1,0,0,0); }";
		CHECK(originalEffect.contains(extra));
		originalEffect.replace(originalEffect.find(extra), extra.size(), "Texture2D TextureDepth;\nfloat4 Extra() : SV_Target { return TextureColor.Load(int3(0,0,0)) + TextureDepth.Load(int3(0,0,0)).r; }");
		originalEffect += "float4 Original() : SV_Target { return float4(0.25, 0.5, 0.75, 1); }\ntechnique11 ORIGINALPOSTPROCESS <string UIName=\"Vanilla\";> { PASS(Original) }\n";
		Write(PresetRoot("") / "enbseries" / "enbeffect.fx", originalEffect);
		CHECK(Activate(""));
		TakeLog();
		CHECK_MSG(effects.IsPresetLoaded() && !effects.enbEffect.LeavesFrameToGame(), "Original post-processing released a frame its technique can draw.");
		const auto original = Render(&scene);
		std::cout << "  original post-processing: " << Text(First(original)) << ", selected '" << effects.enbEffect.GetSelectedTechnique() << "'\n";
		CHECK_MSG(original.drawn && Near(First(original).r, 0.25f) && Near(First(original).g, 0.4f) && Near(First(original).b, 0.75f), "ORIGINALPOSTPROCESS or the post pass after it did not draw.");
		CHECK_MSG(effects.enbEffect.GetSelectedTechnique() == "On", "Original post-processing changed the selected technique.");
		Write(PresetRoot("") / "enbseries.ini", SyntheticIni);
		CHECK(Activate(""));
		TakeLog();
		CHECK_MSG(!effects.enbEffect.LeavesFrameToGame() && !Render(&scene).drawn, "The selected technique drew without the depth it reads.");
		Write(PresetRoot("") / "enbseries" / "enbeffect.fx", files.at("enbeffect.fx"));
		RemovePreset("Disabled");
		ResetWorld();
	}

	// The earlier suite's TestLightWeather: light-plugin form IDs, repeated IDs, location weather and lighting templates.
	void TestWeatherList()
	{
		std::cout << "Weather list\n";
		ResetWorld();
		auto& effects = EffectManager::GetSingleton();
		WritePreset("LightWeather", "[GLOBAL]\nUseEffect=true\n[WEATHER]\nEnableMultipleWeathers=true\nEnableLocationWeather=true\n",
			{ { "enbeffect.fx", std::string(CommonFxh) + "float4 P() : SV_Target { return 0.5; }\ntechnique11 Draw { PASS(P) }\n" },
				{ "_weatherlist.ini",
					"[WEATHER001]\nFileName=full.ini\nWeatherIDs=00040CB5,00041CB5,CB5\n[WEATHER002]\nFileName=light.ini\nWeatherIDs=0xFE040CB5,00041CB5\n"
					"[WEATHER003]\nWeatherIDs=00050CB5\n" },
				{ "_locationweather.ini", "[FE021A57]\nFE077ABC=FE040CB5\n" } });
		CHECK(Activate("LightWeather"));
		PrintLog("  load: ");

		auto& world = GetWorld();
		world.currentWeather = 0xFE040CB5;
		world.previousWeather = 0x03040CB5;
		world.transition = 0.25f;
		world.hour = 13.0f;
		const auto weather = [&] {
			BeginFrame(++frameNumber);
			const auto& common = effects.commonData;
			return Vector{ common.enbWeather[0], common.enbWeather[1], common.enbWeather[2], common.enbWeather[3] };
		};
		const auto expect = [&](const Vector& a_expected, const char* a_message) {
			const auto value = weather();
			if (!Near(value, a_expected)) {
				std::cout << "  " << a_message << " Got " << Text(value) << ", expected " << Text(a_expected) << '\n';
				FAIL(a_message);
			}
		};
		expect({ 2, 1, 0.25f, 13 }, "Light and full weather IDs collided.");
		world.currentWeather = 0x03041CB5;
		expect({ 1, 1, 0.25f, 13 }, "A duplicate weather ID replaced its first group.");
		world.currentWeather = 0xFE041CB5;
		expect({ 0, 1, 0.25f, 13 }, "An unlisted light weather matched a local ID.");
		world.currentWeather = 0x00050CB5;
		expect({ 0, 1, 0.25f, 13 }, "A weather group without a file name was listed.");
		world.currentWeather = 0xFE040CB5;

		world.hasCell = true;
		world.worldSpace = 0xFE021A57;
		world.location = 0xFE077ABC;
		expect({ 2, 2, 0.25f, 13 }, "Light location weather lost its index.");
		world.worldSpace = 0x01021A57;
		world.currentWeather = 0xFE041CB5;
		expect({ 0, 1, 0.25f, 13 }, "A full world matched a light world.");
		world.worldSpace = 0xFE021A57;
		world.location = 0x02077ABC;
		expect({ 0, 1, 0.25f, 13 }, "A full location matched a light location.");
		world.location = 0;
		world.worldSpace = 0;

		world.lightingTemplate = 0xFE040CB5;
		expect({ 0, 1, 0.25f, 13 }, "An exterior used a lighting template.");
		world.interior = world.skylessInterior = true;
		expect({ 2, 2, 1, 13 }, "A lighting template blended with exterior weather.");
		world.lightingTemplate = 0xFE041CB5;
		expect({ 0, 1, 0.25f, 13 }, "An unmapped template selected a local ID.");
		// The location map keys an interior by world 0.
		Write(PresetRoot("LightWeather") / "enbseries" / "_locationweather.ini", "[FE021A57]\nFE077ABC=FE040CB5\n[0]\nFE077ABC=FE040CB5\n");
		CHECK(Activate("LightWeather"));
		TakeLog();
		world.lightingTemplate = 0x03040CB5;
		world.currentWeather = 0xFE041CB5;
		expect({ 1, 1, 1, 13 }, "A listed template was not used.");
		world.location = 0xFE077ABC;
		expect({ 2, 2, 0.25f, 13 }, "A template replaced explicit location weather.");

		// No weather at all: the template still selects the group, and time and transition still reach the preset.
		world.location = 0;
		world.currentWeather = world.previousWeather = 0;
		world.transition = 1.0f;
		expect({ 1, 1, 1, 13 }, "A lighting template needed a weather.");

		RemovePreset("LightWeather");
		ResetWorld();
	}

	void TestBufferUploads()
	{
		using cs::buffer::ConstantBuffer;
		using cs::buffer::ConstantBufferDesc;
		const auto rejected = [](auto a_call) {
			try {
				a_call();
			} catch (const DX::com_exception&) {
				return true;
			}
			return false;
		};
		CHECK(rejected([] { std::ignore = ConstantBufferDesc(0, false); }));
		CHECK(rejected([] { std::ignore = ConstantBufferDesc(17, false); }));

		// The batch renderer uploads one float4 for draws and seven for culling.
		auto& world = GetWorld();
		std::array<std::uint32_t, 33> data{};
		for (std::uint32_t i = 0; i < data.size(); ++i)
			data[i] = 0x01234567u + i;

		for (const auto size : { 16u, 112u }) {
			const auto desc = ConstantBufferDesc(size, false);
			CHECK(desc.ByteWidth == size);
			if (desc.ByteWidth != size)
				continue;

			const auto checkUpload = [&](ConstantBuffer& a_buffer) {
				a_buffer.Update(data.data(), size);
				D3D11_BUFFER_DESC staging{};
				a_buffer.CB()->GetDesc(&staging);
				staging.Usage = D3D11_USAGE_STAGING;
				staging.BindFlags = 0;
				staging.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
				winrt::com_ptr<ID3D11Buffer> readback;
				DX::ThrowIfFailed(world.device->CreateBuffer(&staging, nullptr, readback.put()));
				world.context->CopyResource(readback.get(), a_buffer.CB());
				D3D11_MAPPED_SUBRESOURCE mapped{};
				DX::ThrowIfFailed(world.context->Map(readback.get(), 0, D3D11_MAP_READ, 0, &mapped));
				CHECK(std::memcmp(mapped.pData, data.data(), size) == 0);
				world.context->Unmap(readback.get(), 0);
			};
			ConstantBuffer fixed(desc);
			checkUpload(fixed);
			CHECK(rejected([&] { fixed.Update(data.data(), size - 4); }));
			CHECK(rejected([&] { fixed.Update(data.data(), size + 4); }));

			const auto padded = ConstantBufferDesc(size);
			CHECK(padded.ByteWidth == (size == 16 ? 64u : 128u));
			ConstantBuffer dynamic(padded);
			checkUpload(dynamic);
			CHECK(rejected([&] { dynamic.Update(data.data(), padded.ByteWidth + 4); }));
		}
	}

	void TestPresetClock()
	{
		std::cout << "Preset clock\n";
		ResetWorld();
		const std::string effect = std::string(CommonFxh) + R"(
float4 TimeOfDay1, TimeOfDay2;
float EInteriorFactor, ENightDayFactor;
float4 Shade() : SV_Target
{
    if (abs(dot(TimeOfDay1, float4(1, 1, 1, 1)) + TimeOfDay2.x + TimeOfDay2.y - 1) > 0.0001 ||
        abs(TimeOfDay2.z + TimeOfDay2.w - EInteriorFactor) > 0.0001)
        return float4(1, 1, 1, 1);
    return float4(ENightDayFactor, TimeOfDay2.zw, 1);
}
technique11 Draw { PASS(Shade) }
)";
		WritePreset("Clock", "[GLOBAL]\nUseEffect=true\n", { { "enbeffect.fx", effect } });
		CHECK(Activate("Clock"));
		auto& world = GetWorld();
		auto& effects = EffectManager::GetSingleton();
		const auto scene = Flat(8);
		const auto check = [&](float a_hour, bool a_interior, float a_blend, const Vector& a_first, const Vector& a_second) {
			world.hour = a_hour;
			world.interior = a_interior;
			const auto frame = Render(&scene);
			const auto pixel = First(frame);
			std::cout << "  hour " << a_hour << (a_interior ? " inside " : " outside ") << Text(pixel) << '\n';
			CHECK_MSG(frame.drawn && Near(pixel.r, a_blend) && Near(pixel.g, a_second[2]) && Near(pixel.b, a_second[3]), "Incorrect FX day and night blend.");
			CHECK_MSG(Near(Variable(effects.enbEffect, "TimeOfDay1"), a_first) && Near(Variable(effects.enbEffect, "TimeOfDay2"), a_second), "Incorrect preset periods.");
		};

		// The same 01:00 exterior and interior as the FO4 SDK measurements, then back outside.
		check(1, false, 0, {}, { 0, 1, 0, 0 });
		check(1, true, 1, {}, { 0, 1, 0, 1 });
		check(1, false, 0, {}, { 0, 1, 0, 0 });
		check(10.25f, false, 1, { 0, 0.307788f, 0.692212f, 0 }, {});
		check(12, true, 1, { 0, 0.103622f, 0.896378f, 0 }, { 0, 0, 0.896378f, 0.103622f });
		const auto& host = effects.GetCommonData();
		CHECK_MSG(Near(host.timeOfDay1[2], 0) && Near(host.timeOfDay2[2], 11.0f / 12.0f), "FX periods leaked into interior lighting.");

		auto& settings = SettingManager::GetSingleton();
		const auto set = [&](const char* a_key, float a_value) { settings.SetValue<float>(settings.GetSettingID(a_key, "TIMEOFDAY"), a_value); };
		set("SunriseTime", 5.5f);
		set("DawnDuration", 1.5f);
		set("DayTime", 12);
		set("SunsetTime", 17.5f);
		set("DuskDuration", 1.5f);
		set("NightTime", 0);
		check(4.375f, false, 0.5f, { 0.5f, 0, 0, 0 }, { 0, 0.5f, 0, 0 });
		check(18.625f, false, 0.5f, {}, { 0.5f, 0.5f, 0, 0 });
		check(5.875f, true, 1, { 0, 0.81942f, 0.18058f, 0 }, { 0, 0, 0.18058f, 0.81942f });
		check(0, true, 1, {}, { 0, 1, 0, 1 });
		RemovePreset("Clock");
		ResetWorld();
	}

	// The earlier suite's TestTonemapInputs: the Fallout 4 cinematic rows, the game's bloom and luminance, the palette and procedural keys.
	void TestTonemapInputs()
	{
		std::cout << "Tonemap inputs\n";
		ResetWorld();
		auto& effects = EffectManager::GetSingleton();
		auto& settings = SettingManager::GetSingleton();
		const std::string ini = "[GLOBAL]\nUseEffect=true\n[EFFECT]\nUseOriginalBloom=true\nEnableBloom=true\nUseOriginalAdaptation=true\nEnableAdaptation=true\n";
		const std::string correction = "[COLORCORRECTION]\nUsePaletteTexture=true\nUseProceduralCorrection=true\n";
		const std::string effect = std::string(CommonFxh) + R"(
float4 Params01[7], tempF1, tempF2, tempF3;
#define Signal Params01 [ 5 ] . w
float4 OtherParams01[7];
float FieldOfView;
Texture2D TextureBloom, TexturePalette;
float4 Shade() : SV_Target
{
	if (any(Params01[4] != float4(0.75, 0.5, 0.75, 0.5)) || FieldOfView != 95 || tempF1.x + tempF2.x + tempF3.x != 3)
		return float4(0, 0, 0, 1);
	if (!(Signal > 0.2 && 0.2 < Params01[5].a) || !(Params01[5].w == 0.25) || !(OtherParams01[5].w <= 0))
		return float4(0, 0, 0, 0.5);
	float4 c = float4(TextureColor.Load(int3(0,0,0)).r, TextureBloom.Load(int3(0,0,0)).a, TextureAdaptation.Load(int3(0,0,0)).a, 1);
#ifdef E_CC_PROCEDURAL
	c.r *= Params01[1].x * Params01[2].z;
#endif
#ifdef E_CC_PALETTE
	c.g *= TexturePalette.Load(int3(0,0,0)).g;
#endif
	return float4(lerp(c.rgb, Params01[5].xyz, Params01[5].w), 1);
}
technique11 Draw { PASS(Shade) }
)";
		const std::map<std::string, std::string> files{ { "common.fxh", CommonFxh }, { "enbeffect.fx", effect },
			{ "enbbloom.fx", "broken" }, { "enbadaptation.fx", "broken" } };
		WritePreset("Tonemap", ini + correction, files);
		CHECK(Activate("Tonemap"));
		const auto loadLog = PrintLog("  load: ");
		CHECK_MSG(effects.IsPresetLoaded(), "The tonemap fixture did not load.");
		if (!effects.IsPresetLoaded())
			return;
		std::cout << "  stages handed to the game: enbbloom.fx compiled " << effects.enbBloom.IsCompiled() << " (errors " << effects.enbBloom.GetErrors().size()
				  << "), enbadaptation.fx compiled " << effects.enbAdaptation.IsCompiled() << " (errors " << effects.enbAdaptation.GetErrors().size() << ")\n";
		PORT_DIFFERS(effects.GetFailedEffectCount() == 2,
			"T-151 Original inputs still compiled custom stages. Earlier: enbbloom.fx and enbadaptation.fx are not loaded under UseOriginalBloom and "
			"UseOriginalAdaptation. Port: both are compiled and a broken one is reported as a failed effect, though it never runs.");

		ImageSpace imageSpace{ 2, 1, 0.18f, 0.02f, 0.3f, 0.6f, 0.8f, 1.2f, 1.5f, 0.4f, { 0.1f, 0.2f, 0.3f }, 0.25f };
		SetImageSpace(&imageSpace);
		SetFieldOfView(95.0f);
		auto& world = GetWorld();
		world.resolution.widthRatio = 0.75f;
		world.resolution.heightRatio = 0.5f;
		world.frame.resets = static_cast<cs::render::ResetMask>(cs::render::ResetReason::kLoad);

		const auto scene = Flat(8);
		const auto bloom = MakeTexture(4, 4, DXGI_FORMAT_R32G32B32A32_FLOAT, [](std::uint32_t, std::uint32_t) { return Pixel{ 0.2f, 0.3f, 0.4f, 0.6f }; });
		const auto adaptation = MakeTexture(1, 1, DXGI_FORMAT_R32G32B32A32_FLOAT, [](std::uint32_t, std::uint32_t) { return Pixel{ 0.2f, 0.3f, 0.4f, 0.7f }; });

		const auto render = [&](float a_red, float a_green, const char* a_case) {
			const auto frame = Render(&scene, nullptr, &bloom, &adaptation);
			PrintLog("  draw: ");
			CHECK_MSG(frame.drawn, "Native tonemap inputs were rejected.");
			const auto pixel = First(frame);
			std::cout << "  " << a_case << ": " << Text(pixel) << ", expected (" << a_red << ", " << a_green << ", 0.7)\n";
			CHECK_MSG(Near(pixel.r, a_red, 0.006f) && Near(pixel.g, a_green, 0.006f) && Near(pixel.b, 0.7f, 0.006f), "Incorrect scene, bloom, adaptation or correction bindings.");
		};

		render(0.6f, 0.6f, "procedural, palette file missing");
		{
			Vector rows[7]{};
			effects.enbEffect.GetEffect()->GetVariableByName("Params01")->GetRawValue(rows, 0, sizeof(rows));
			const Vector expected[7]{ {}, { 2, 1, 0.18f, 0.02f }, { 0.8f, 0, 1.5f, 1.2f }, { 0.1f, 0.2f, 0.3f, 0.4f }, { 0.75f, 0.5f, 0.75f, 0.5f }, {}, { 0.3f, 0.6f, 1, 1 } };
			bool equal = true;
			for (int row = 0; row < 7; ++row) {
				equal &= Near(rows[row], expected[row], 1e-6f);
				if (!Near(rows[row], expected[row], 1e-6f))
					std::cout << "  Params01[" << row << "] " << Text(rows[row]) << ", expected " << Text(expected[row]) << '\n';
			}
			CHECK_MSG(equal && Near(Variable(effects.enbEffect, "FO4FadeAmount")[0], 0.25f, 1e-6f), "Incorrect Fallout 4 cinematic rows or double fade.");
		}
		CHECK_MSG(!Render(&scene, nullptr, &bloom, nullptr, true).drawn, "Missing original input replayed a cached frame.");
		CHECK_MSG(!Render(&scene, nullptr, nullptr, &adaptation, true).drawn, "Missing original input replayed a cached frame.");

		// A 1x1 24-bit palette, green 128.
		{
			std::string bmp(58, '\0');
			const auto put = [&](std::size_t a_offset, std::uint32_t a_value, std::size_t a_size) { std::memcpy(bmp.data() + a_offset, &a_value, a_size); };
			bmp[0] = 'B';
			bmp[1] = 'M';
			put(2, 58, 4);
			put(10, 54, 4);
			put(14, 40, 4);
			put(18, 1, 4);
			put(22, 1, 4);
			put(26, 1, 2);
			put(28, 24, 2);
			put(34, 4, 4);
			bmp[55] = static_cast<char>(128);
			Write(PresetRoot("Tonemap") / "enbseries" / "enbpalette.bmp", bmp);
		}
		CHECK(Activate("Tonemap"));
		PrintLog("  load: ");
		render(0.6f, 0.6f * 128 / 255, "procedural and palette");

		Write(UserOverrides("Tonemap"), "[colorcorrection]\r\nusepalettetexture=false\r\nuseproceduralcorrection=false\r\n");
		CHECK(Activate("Tonemap"));
		PrintLog("  load: ");
		render(0.2f, 0.6f, "both switched off by the user's override");
		CHECK_MSG(!settings.GetValue<bool>("DisableGameDepthOfField", "EFFECT"), "A missing switch suppressed native depth of field.");
		CHECK_MSG(settings.GetValue<bool>("UseOriginalColorFilter", "EFFECT"), "A missing colour filter switch must preserve the game LUT.");

		Write(UserOverrides("Tonemap"),
			"[colorcorrection]\r\nusepalettetexture=false\r\nuseproceduralcorrection=false\r\ngammacurve=2\r\nbrightness=0.025\r\n"
			"[effect]\r\ndisablegamedepthoffield=true\r\nuseoriginalcolorfilter=false\r\n");
		CHECK(Activate("Tonemap"));
		PrintLog("  load: ");
		CHECK_MSG(settings.GetValue<bool>("DisableGameDepthOfField", "EFFECT"), "The INI override did not suppress native depth of field.");
		CHECK_MSG(!settings.GetValue<bool>("UseOriginalColorFilter", "EFFECT"), "The preset requested an unfiltered gamma pass.");
		float lowest = 1, highest = 0;
		for (int i = 0; i < 8; ++i) {
			BeginFrame(++frameNumber);
			effects.frameCount = 100 + i;
			if (effects.ExecuteEffects(scene.view.get(), nullptr, bloom.view.get(), adaptation.view.get())) {
				const auto output = Read(effects.textureOutput.texture.get());
				for (const auto& pixel : output.pixels) {
					lowest = std::min(lowest, pixel.r);
					highest = std::max(highest, pixel.r);
				}
			}
		}
		std::cout << "  dark uniform input 0.2^2 x 0.025 = 0.001: output red from " << lowest << " to " << highest << " (1/1023 is " << 1.0f / 1023 << ")\n";
		PORT_DIFFERS(lowest == 0 && Near(highest, 1.0f / 1023, 1e-4f),
			"T-155 Noise contaminated a uniform dark HDR input. Earlier: every pixel is 1/1023 on every frame. Port: Skyrim's "
			"colour correction adds a 1/1023 dither, so pixels vary between 0 and 1/1023.");

		RemovePreset("Tonemap");
		ResetWorld();
	}

	// The earlier suite's TestDepth: depth only when a technique reads it, and the cursor inputs.
	void TestDepthAndCursor()
	{
		std::cout << "Depth and cursor\n";
		ResetWorld();
		auto& effects = EffectManager::GetSingleton();
		const std::string effect = std::string(CommonFxh) + R"(
Texture2D<float> TextureDepth;
float4 tempInfo1, tempInfo2;
float4 ColourPS() : SV_Target { return float4(0.125, 0.125, 0.125, 1); }
float4 FocusPS() : SV_Target { uint w, h; TextureDepth.GetDimensions(w, h); return float4(TextureDepth.Load(int3(0,0,0)), TextureDepth.Load(int3(w-1,h-1,0)), w == 8 && h == 4, 1); }
float4 PositionPS() : SV_Target { return float4(tempInfo1.xy, tempInfo1.w / 7, 1); }
float4 ButtonsPS() : SV_Target { return float4(tempInfo2.x, tempInfo2.w, tempInfo1.z, 1); }
technique11 Colour <string UIName="Colour";> { PASS(ColourPS) }
technique11 Focus <string UIName="Focus";> { PASS(FocusPS) }
technique11 Position <string UIName="Position";> { PASS(PositionPS) }
technique11 Buttons <string UIName="Buttons";> { PASS(ButtonsPS) }
)";
		WritePreset("Depth", "[GLOBAL]\nUseEffect=true\n[EFFECT]\nDisableGameDepthOfField=true\n", { { "common.fxh", CommonFxh }, { "enbeffect.fx", effect } });
		CHECK(Activate("Depth"));
		PrintLog("  load: ");
		CHECK(effects.IsPresetLoaded());
		const auto scene = Flat(8);
		CHECK_MSG(!effects.NeedsDepth() && Render(&scene).drawn, "Unused depth blocked a colour-only draw.");
		effects.enbEffect.selectedTechniqueIndex = 1;
		CHECK_MSG(effects.NeedsDepth() && !Render(&scene).drawn, "A depth pass used a missing texture.");
		const auto depth = MakeTexture(8, 4, DXGI_FORMAT_R32_FLOAT, [](std::uint32_t a_x, std::uint32_t a_y) {
			return Pixel{ a_x == 0 && a_y == 0 ? 0.25f : a_x == 7 && a_y == 3 ? 0.75f :
																				0.5f,
				0, 0, 1 };
		});
		auto frame = Render(&scene, &depth, nullptr, nullptr, true);
		std::cout << "  depth corners " << Text(First(frame)) << '\n';
		CHECK_MSG(frame.drawn && Near(First(frame).r, 0.25f) && Near(First(frame).g, 0.75f) && Near(First(frame).b, 1.0f), "The preset could not read both corners of the output depth.");
		CHECK_MSG(!Render(&scene, nullptr, nullptr, nullptr, true).drawn, "Missing depth replayed a cached frame.");

		effects.enbEffect.selectedTechniqueIndex = 2;
		DMUI_PointerState pointer{};
		pointer.active = 1;
		pointer.position = { 25, 60 };
		pointer.viewport = { 100, 80 };
		pointer.down = 15;
		pointer.pressed = 1;
		effects.SetPointer(pointer);
		frame = Render(&scene);
		std::cout << "  cursor " << Text(First(frame)) << '\n';
		CHECK_MSG(Near(First(frame).r, 0.25f) && Near(First(frame).g, 0.75f) && Near(First(frame).b, 1.0f), "Wrong cursor coordinates or button mask.");
		effects.enbEffect.selectedTechniqueIndex = 3;
		pointer.position = { 120, 16 };
		pointer.down = 0;
		pointer.pressed = 2;
		effects.SetPointer(pointer);
		frame = Render(&scene);
		std::cout << "  clicks " << Text(First(frame)) << '\n';
		CHECK_MSG(Near(First(frame).r, 0.25f) && Near(First(frame).g, 0.2f) && Near(First(frame).b, 1.0f), "Independent click positions did not reach the shader.");
		pointer = {};
		pointer.down = 7;
		pointer.pressed = 3;
		effects.SetPointer(pointer);
		frame = Render(&scene);
		std::cout << "  cursor closed " << Text(First(frame)) << ", button mask " << effects.commonData.tempInfo1[3] << '\n';
		CHECK_MSG(Near(First(frame).r, 0.25f) && Near(First(frame).g, 0.2f) && First(frame).b == 0 && effects.commonData.tempInfo1[3] == 0,
			"Closing the cursor lost click history or left buttons pressed.");
		effects.SetPointer({});

		RemovePreset("Depth");
		ResetWorld();
	}

	// The earlier suite's TestBloomEdges: the game's bloom under a scaled render.
	void TestBloomEdges()
	{
		std::cout << "Bloom edges\n";
		ResetWorld();
		auto& effects = EffectManager::GetSingleton();
		const std::string effect = std::string(CommonFxh) + R"(
float4 Params01[7];
Texture2D TextureBloom;
SamplerState Linear { Filter = MIN_MAG_MIP_LINEAR; AddressU = Clamp; AddressV = Clamp; };
float4 Shade() : SV_Target
{
	float2 edge = Params01[4].zw;
	return float4(TextureBloom.SampleLevel(Linear, edge, 0).r, TextureBloom.SampleLevel(Linear, float2(edge.x, 0), 0).r, TextureBloom.SampleLevel(Linear, float2(0, edge.y), 0).r, 1);
}
technique11 Draw { PASS(Shade) }
)";
		WritePreset("BloomEdges", "[GLOBAL]\nUseEffect=true\n[EFFECT]\nUseOriginalBloom=true\n", { { "common.fxh", CommonFxh }, { "enbeffect.fx", effect } });
		CHECK(Activate("BloomEdges"));
		PrintLog("  load: ");
		CHECK(effects.IsPresetLoaded());
		const auto scene = Flat(8);
		auto& world = GetWorld();
		for (const std::uint32_t width : { 8u, 4u }) {
			const auto bloom = MakeTexture(width, 4, DXGI_FORMAT_R32G32B32A32_FLOAT, [=](std::uint32_t a_x, std::uint32_t a_y) {
				float red = 1;
				if (a_x < width - 2 && a_y < 2)
					red = a_x == width - 3 && a_y == 0 ? 0.5f : a_x == 0 && a_y == 1     ? 0.75f :
					                                        a_x == width - 3 && a_y == 1 ? 0.25f :
					                                                                       0.0f;
				return Pixel{ red, 0, 0, 1 };
			});
			world.resolution.widthRatio = static_cast<float>(width - 2) / width;
			world.resolution.heightRatio = 0.5f;
			auto frame = Render(&scene, nullptr, &bloom);
			PrintLog("  draw: ");
			std::cout << "  bloom " << width << " wide, scaled: " << Text(First(frame)) << '\n';
			CHECK_MSG(frame.drawn && Near(First(frame).r, 0.25f, 0.002f) && Near(First(frame).g, 0.5f, 0.002f) && Near(First(frame).b, 0.75f, 0.002f),
				"Scaled bloom sampled the unused texture border.");
			const auto shader = effects.padBloomPixelShader;
			effects.padBloomPixelShader = nullptr;
			const auto unpadded = Render(&scene, nullptr, &bloom);
			effects.padBloomPixelShader = shader;
			CHECK_MSG(!unpadded.threw && !unpadded.drawn, "Missing edge shader exposed stale bloom pixels.");
			CHECK(Render(&scene, nullptr, &bloom, nullptr, true).output == frame.output);
			world.resolution = {};
			frame = Render(&scene, nullptr, &bloom);
			std::cout << "  bloom " << width << " wide, full: " << Text(First(frame)) << '\n';
			CHECK_MSG(frame.drawn && First(frame).r == 1 && First(frame).g == 1 && First(frame).b == 1, "The host changed the game texture or kept an old bloom proxy.");
		}
		RemovePreset("BloomEdges");
		ResetWorld();
	}

	// Stage inputs the earlier host gave every stage: bloom, lens and adaptation for a prepass or postpass that samples them.
	void TestStageInputs()
	{
		std::cout << "Stage inputs\n";
		ResetWorld();
		auto& effects = EffectManager::GetSingleton();
		const std::string constant = std::string(CommonFxh) + "float4 P() : SV_Target { return float4(VALUE, VALUE, VALUE, 1); }\ntechnique11 Draw { PASS(P) }\n";
		const auto stage = [&](const char* a_value) { return "#define VALUE " + std::string(a_value) + "\n" + constant; };
		const std::string adaptation = std::string(CommonFxh) + R"(
Texture2D TextureCurrent, TexturePrevious;
float4 Sample() : SV_Target { return 0.5; }
float4 Meter() : SV_Target { return 0.125; }
technique11 Downsample { PASS(Sample) }
technique11 Draw { PASS(Meter) }
)";
		const std::string effect = std::string(CommonFxh) + "float4 P() : SV_Target { return float4(TextureColor.Load(int3(0,0,0)).rgb, 1); }\ntechnique11 Draw { PASS(P) }\n";
		const std::string post = std::string(CommonFxh) + R"(
Texture2D TextureBloom, TextureLens;
float4 P() : SV_Target { return float4(TextureBloom.Load(int3(0,0,0)).r, TextureLens.Load(int3(0,0,0)).r, TextureAdaptation.Load(int3(0,0,0)).r, 1); }
technique11 Draw { PASS(P) }
)";
		WritePreset("Inputs", "[GLOBAL]\nUseEffect=true\n[EFFECT]\nEnableBloom=true\nEnableLens=true\nEnableAdaptation=true\nEnablePostPassShader=true\n",
			{ { "common.fxh", CommonFxh }, { "enbbloom.fx", stage("0.25") }, { "enblens.fx", stage("0.75") }, { "enbadaptation.fx", adaptation },
				{ "enbeffect.fx", effect }, { "enbeffectpostpass.fx", post } });
		CHECK(Activate("Inputs"));
		PrintLog("  load: ");
		CHECK(effects.IsPresetLoaded() && effects.GetFailedEffectCount() == 0);
		const auto scene = Flat(8);
		const auto frame = Render(&scene);
		PrintLog("  draw: ");
		std::cout << "  postpass read bloom, lens, adaptation as " << Text(First(frame)) << '\n';
		CHECK_MSG(frame.drawn && Near(First(frame).r, 0.25f) && Near(First(frame).g, 0.75f) && Near(First(frame).b, 0.125f),
			"A postpass could not read bloom, lens or adaptation.");
		effects.enbLens.selectedTechniqueIndex = 0;
		const auto off = Render(&scene);
		CHECK(off.drawn && Near(First(off).r, 0.25f) && Near(First(off).g, 0) && Near(First(off).b, 0.125f));
		RemovePreset("Inputs");
		ResetWorld();
	}

	// The lens has a no-draw selection independent of EnableLens. Read both bindings across live switches.
	void TestLensTechnique()
	{
		ResetWorld();
		auto& effects = EffectManager::GetSingleton();
		auto& lens = effects.enbLens;
		const std::string shader = std::string(CommonFxh) + R"(
Texture2D TextureDepth;
float4 ReadDepth() : SV_Target { return TextureDepth.Load(int3(0,0,0)).r; }
float4 Tint() : SV_Target { return 0.75; }
technique11 Focus <string UIName="Focus";> { PASS(ReadDepth) }
technique11 Glow <string UIName="Glow"; bool UIDefault=true;> { PASS(Tint) }
technique11 Invalid <string UIName="Invalid";> { pass Bad { SetPixelShader(NULL); } }
)";
		const std::string main = std::string(CommonFxh) + R"(
Texture2D TextureLens;
float4 ReadLens() : SV_Target { return float4(TextureLens.Load(int3(0,0,0)).r, 0, 0, 1); }
technique11 Draw <string UIName="Draw";> { PASS(ReadLens) }
)";
		const std::string post = std::string(CommonFxh) + R"(
Texture2D TextureLens;
float4 ReadBoth() : SV_Target { return float4(TextureColor.Load(int3(0,0,0)).r, TextureLens.Load(int3(0,0,0)).r, 0.5, 1); }
technique11 Draw { PASS(ReadBoth) }
)";
		WritePreset("LensSelection", "[GLOBAL]\nUseEffect=true\n[EFFECT]\nEnableLens=true\nEnablePostPassShader=true\n",
			{ { "enblens.fx", shader }, { "enbeffect.fx", main }, { "enbeffect.fx.ini", "[ENBEFFECT.FX]\nTECHNIQUE=0\n" }, { "enbeffectpostpass.fx", post } });
		const auto root = PresetRoot("LensSelection");
		const auto before = HashTree(root);
		CHECK(Activate("LensSelection"));
		PrintLog("  load: ");
		CHECK(lens.GetSelectedTechnique() == "Glow" && effects.enbEffect.GetSelectedTechnique() == "Draw");
		const auto scene = Flat(8);
		const auto depth = MakeTexture(8, 4, DXGI_FORMAT_R32_FLOAT, [](std::uint32_t, std::uint32_t) { return Pixel{ 0.25f, 0, 0, 1 }; });
		const auto draw = [&](float a_expected, bool a_depth = false) {
			CHECK(SettingManager::GetSingleton().GetValue<bool>("EnableLens", "EFFECT"));
			CHECK(effects.NeedsDepth() == a_depth);
			const auto frame = Render(&scene, a_depth ? &depth : nullptr);
			CHECK_MSG(frame.drawn && Near(First(frame).r, a_expected) && Near(First(frame).g, a_expected) && Near(First(frame).b, 0.5f),
				"The main effect and postpass must see the current lens selection.");
			CHECK(lens.HasOutput() == (a_expected != 0));
		};
		draw(0.75f);
		lens.selectedTechniqueIndex = 1;
		draw(0.25f, true);
		lens.selectedTechniqueIndex = 0;
		draw(0);
		lens.selectedTechniqueIndex = 1;
		draw(0.25f, true);
		lens.selectedTechniqueIndex = 3;
		CHECK(!Render(&scene).drawn);
		lens.selectedTechniqueIndex = 0;
		draw(0);
		CHECK(Overlays::Manager::GetSingleton().SavePreset());
		const auto overrides = UserOverrides("LensSelection");
		CHECK(fs::exists(overrides) && ReadFile(overrides).contains("technique=0"));
		CHECK(Activate("LensSelection"));
		CHECK(lens.GetSelectedTechnique().empty());
		draw(0);
		lens.selectedTechniqueIndex = 1;
		CHECK(PresetManager::GetSingleton().RevertActive() && lens.GetSelectedTechnique().empty());
		lens.selectedTechniqueIndex = 1;
		CHECK(Overlays::Manager::GetSingleton().SavePreset());
		CHECK(fs::exists(overrides) && ReadFile(overrides).contains("technique=1"));
		CHECK(Activate("LensSelection") && lens.GetSelectedTechnique() == "Focus");
		const auto selection = [&](const char* a_value, const char* a_technique) {
			Write(overrides, std::string("[enblens.fx]\r\ntechnique=") + a_value + "\r\n");
			CHECK(Activate("LensSelection") && lens.GetSelectedTechnique() == a_technique);
		};
		selection("1.5", "Glow");
		selection("-1", "Focus");
		selection("0", "");
		CHECK(HashTree(root) == before);
		fs::remove(overrides);
		RemovePreset("LensSelection");
		ResetWorld();
	}

	// The user's edits: saved outside the preset folder, layered on load, the author's files untouched.
	void TestOverrides()
	{
		std::cout << "Overrides\n";
		ResetWorld();
		auto& effects = EffectManager::GetSingleton();
		auto& settings = SettingManager::GetSingleton();
		const std::string effect = std::string(CommonFxh) + R"(
float Level <string UIName="Level"; string UIGroup="Grade"; float UIMin=0; float UIMax=1;> = 0.25;
float4 ENBParams01;
float4 P() : SV_Target { return float4(Level, ENBParams01.x, 0, 1); }
technique11 Draw { PASS(P) }
)";
		WritePreset("Edits", "[GLOBAL]\nUseEffect=true\n[EFFECT]\nEnableBloom=true\n[BLOOM]\nAmountDay=0.5\nAmountDay=0.75\n[WEATHER]\nEnableMultipleWeathers=true\n",
			{ { "common.fxh", CommonFxh }, { "enbeffect.fx", effect }, { "enbeffect.fx.ini", "[ENBEFFECT.FX]\nTECHNIQUE=1\nGrade.Level=0.5\nGrade.Level=0.625\n" },
				{ "_weatherlist.ini", "[WEATHER001]\nFileName=wet.ini\nWeatherIDs=AA\n" }, { "wet.ini", "[BLOOM]\nAmountDay=0.25\n" } });
		const auto root = PresetRoot("Edits");
		const auto before = HashTree(root);
		CHECK(Activate("Edits"));
		PrintLog("  load: ");
		CHECK(effects.IsPresetLoaded());
		const auto scene = Flat(8);
		auto& world = GetWorld();
		world.hour = 13.0f;
		auto frame = Render(&scene);
		std::cout << "  a key written twice in the author's files (0.5 then 0.625, 0.5 then 0.75): control " << First(frame).r << ", bloom amount " << First(frame).g << '\n';
		PORT_DIFFERS(Near(First(frame).r, 0.5f) && Near(First(frame).g, 0.5f),
			"P-001 duplicate keys. Earlier: the later of two lines with one key wins. Port: the Windows profile "
			"functions return the first.");

		auto* level = Control(effects.enbEffect, "Level");
		CHECK_MSG(level != nullptr, "The fixture control was not found.");
		if (!level)
			return;
		level->floatValue = 0.875f;
		effects.enbEffect.UpdateUIVariables();
		settings.SetValue<bool>(settings.GetSettingID("EnableBloom", "EFFECT"), false);
		frame = Render(&scene);
		CHECK_MSG(Near(First(frame).r, 0.875f), "An edited control did not reach the shader.");
		CHECK_MSG(HashTree(root) == before && !fs::exists(UserOverrides("Edits")), "Preview wrote to disk.");

		CHECK_MSG(Overlays::Manager::GetSingleton().SavePreset(), "The edits could not be saved.");
		PrintLog("  save: ");
		const auto saved = ReadFile(UserOverrides("Edits"));
		std::cout << "  overrides file:\n"
				  << saved;
		CHECK_MSG(HashTree(root) == before, "Save overwrote original settings.");
		CHECK_MSG(saved.contains("[enbeffect.fx]") && saved.contains("grade.level=0.875") && saved.contains("[effect]") && saved.contains("enablebloom=false"),
			"Weather or global edits did not persist.");
		CHECK_MSG(!saved.contains("technique=") && !saved.contains("amountday"), "Save pinned an unedited value.");
		CHECK_MSG(UserOverrides("Edits").parent_path().parent_path().parent_path().parent_path() == GetWorld().userDirectory / "FO4CommunityShaders",
			"The overrides are not under the F4SE user folder.");

		CHECK(Activate("Edits"));
		PrintLog("  load: ");
		frame = Render(&scene);
		CHECK_MSG(Near(First(frame).r, 0.875f) && !settings.GetValue<bool>("EnableBloom", "EFFECT"), "Saved controls did not reach the GPU.");

		// E-003. A non-finite edit cannot replace the value on disk or reach the GPU.
		level = Control(effects.enbEffect, "Level");
		CHECK(level != nullptr);
		if (level) {
			level->floatValue = std::numeric_limits<float>::quiet_NaN();
			effects.enbEffect.UpdateUIVariables();
			CHECK(!Overlays::Manager::GetSingleton().SavePreset());
			CHECK(ReadFile(UserOverrides("Edits")) == saved);
			frame = Render(&scene);
			CHECK(frame.drawn && Near(First(frame).r, 0.875f));
		}

		fs::remove(UserOverrides("Edits"));
		CHECK(Activate("Edits"));
		TakeLog();
		frame = Render(&scene);
		CHECK_MSG(Near(First(frame).r, 0.5f) && settings.GetValue<bool>("EnableBloom", "EFFECT"), "Reset did not clear saved edits.");
		CHECK_MSG(HashTree(root) == before, "The author's files changed.");

		// The include handler: a file outside the preset folder, and a missing include.
		Write(root.parent_path() / "outside.fxh", "#error Outside the preset folder\n");
		Write(root / "enbseries" / "enbeffect.fx", "#include \"../../outside.fxh\"\n" + effect);
		CHECK(Activate("Edits"));
		auto log = TakeLog();
		std::cout << "  include outside the preset folder: loaded " << effects.IsPresetLoaded() << '\n';
		CHECK_MSG(Logged(log, "Include path escapes base directory") && Logged(log, "outside.fxh"), "Rejected include has no diagnostic.");
		PORT_DIFFERS(effects.IsPresetLoaded(), "T-082 The earlier host stopped when an include left the preset folder. Skyrim skips it with a warning.");
		Write(root / "enbseries" / "enbeffect.fx", "#include \"missing.fxh\"\n" + effect);
		CHECK(Activate("Edits"));
		log = TakeLog();
		std::cout << "  missing include: loaded " << effects.IsPresetLoaded() << '\n';
		for (const auto& line : log)
			std::cout << "    " << line.substr(0, 300) << '\n';
		CHECK(std::ranges::count_if(log, [](const std::string& a_line) { return a_line.contains("Skipping missing include 'missing.fxh'"); }) == 1);
		PORT_DIFFERS(effects.IsPresetLoaded(), "T-083 The earlier host stopped on a missing active include. The port warns and lets the compiler check the result, as required for REACTOR.");
		Write(root / "enbseries" / "enbeffect.fx", "#if 0\n#include \"missing.fxh\"\n#endif\n" + effect);
		CHECK(Activate("Edits"));
		CHECK(!Logged(TakeLog(), "missing.fxh"));
		CHECK_MSG(effects.IsPresetLoaded(), "A missing include in an inactive branch stopped the preset.");

		// Nested includes.
		std::string nested;
		for (int depth = 20; depth <= 33; ++depth) {
			for (int i = 0; i < depth; ++i)
				Write(root / "enbseries" / std::format("n{}.fxh", i), i + 1 < depth ? std::format("#include \"n{}.fxh\"\n", i + 1) : std::string("#define NESTED 1\n"));
			Write(root / "enbseries" / "enbeffect.fx", "#include \"n0.fxh\"\n" + effect);
			nested += Activate("Edits") ? "y" : "n";
			TakeLog();
		}
		std::cout << "  20 to 33 nested includes load: " << nested << '\n';
		PORT_DIFFERS(nested == "yyyyyyyyyyyynn", "X-001 include nesting. Earlier: 32 nested includes load. Port: 31 load, 32 do not.");

		fs::remove(root.parent_path() / "outside.fxh");
		RemovePreset("Edits");
		ResetWorld();
	}

	// Switching to another preset and back leaves nothing of the other preset behind.
	void TestSwitch(const fs::path& a_source)
	{
		std::cout << "Preset switch\n";
		ResetWorld();
		auto& settings = SettingManager::GetSingleton();
		auto& presets = PresetManager::GetSingleton();

		// A second preset: stock REACTOR with one visible change.
		const auto second = PresetRoot("REACTOR Dark");
		fs::remove_all(second);
		fs::copy(a_source, second, fs::copy_options::recursive);
		WritePrivateProfileStringA("COLORCORRECTION", "Brightness", "0.5", (second / "enbseries.ini").string().c_str());
		WritePrivateProfileStringA(nullptr, nullptr, nullptr, (second / "enbseries.ini").string().c_str());
		const auto stockBefore = HashTree(PresetRoot("REACTOR"));
		const auto secondBefore = HashTree(second);

		const auto scene = MakeTexture(32, 4, DXGI_FORMAT_R32G32B32A32_FLOAT, [](std::uint32_t a_x, std::uint32_t) { return Pixel{ 0.1f + 0.02f * a_x, 0.3f, 0.4f, 1 }; });
		const auto depth = MakeTexture(32, 4, DXGI_FORMAT_R32_FLOAT, [](std::uint32_t, std::uint32_t) { return Pixel{ 0.95f, 0, 0, 1 }; });
		auto& world = GetWorld();
		world.currentWeather = world.previousWeather = 0x1B9FD;
		world.camera.emplace();
		DirectX::XMStoreFloat4x4(&world.camera->Projection, DirectX::XMMatrixPerspectiveFovLH(1.2f, 16.0f / 9.0f, 15.0f, 300000.0f));

		CHECK(Activate("REACTOR"));
		TakeLog();
		// Unreset frames, so histories are live when the preset changes.
		Render(&scene, &depth);
		const auto stock = Render(&scene, &depth);
		const auto stockThird = Render(&scene, &depth);

		CHECK_MSG(presets.SwitchPreset("REACTOR Dark"), "The second preset could not be selected.");
		PrintLog("  switch: ");
		CHECK(presets.GetActivePresetId() == "REACTOR Dark" && Near(settings.GetValue<float>("Brightness", "COLORCORRECTION"), 0.5f, 1e-6f));
		Render(&scene, &depth);
		const auto dark = Render(&scene, &depth);
		std::cout << "  mean red: stock " << Mean(stock.output).r << ", darker copy " << Mean(dark.output).r << '\n';
		CHECK_MSG(dark.drawn && Mean(dark.output).r < Mean(stock.output).r - 0.01f, "The second preset did not change the image.");

		CHECK_MSG(presets.SwitchPreset("REACTOR"), "The first preset could not be selected again.");
		PrintLog("  switch: ");
		CHECK(Near(settings.GetValue<float>("Brightness", "COLORCORRECTION"), 1.0f, 1e-6f));
		Render(&scene, &depth);
		const auto back = Render(&scene, &depth);
		const auto backThird = Render(&scene, &depth);
		std::cout << "  back on stock: second frame differs by " << MaxDifference(stock.output, back.output) << ", third by " << MaxDifference(stockThird.output, backThird.output) << '\n';
		CHECK_MSG(back.output == stock.output && backThird.output == stockThird.output, "State of the other preset was carried over.");
		CHECK_MSG(HashTree(PresetRoot("REACTOR")) == stockBefore && HashTree(second) == secondBefore, "Switching presets wrote to a preset folder.");
		CHECK_MSG(!fs::exists(UserOverrides("REACTOR")) && !fs::exists(UserOverrides("REACTOR Dark")), "Switching presets saved edits nobody made.");

		// P-008. Move the test copy into a unified pack. Its second frame must be identical under the new id.
		const auto unified = presetLibrary.parent_path().parent_path() / "Presets" / "Unified";
		fs::create_directories(unified);
		fs::rename(second, unified / "effects11");
		presets.DiscoverPresets();
		CHECK(presets.SwitchPreset("pack:Unified"));
		CHECK(presets.GetActivePresetId() == "pack:Unified" && Near(settings.GetValue<float>("Brightness", "COLORCORRECTION"), 0.5f, 1e-6f));
		Render(&scene, &depth);
		const auto packed = Render(&scene, &depth);
		CHECK_MSG(packed.drawn && packed.output == dark.output, "The same shaders rendered differently in the unified pack.");
		CHECK(presets.SwitchPreset("REACTOR"));
		CHECK(HashTree(unified / "effects11") == secondBefore);
		fs::remove_all(unified);

		fs::remove_all(second);
		presets.DiscoverPresets();
		ResetWorld();
	}

	void TestOriginalReload()
	{
		ResetWorld();
		auto& effects = EffectManager::GetSingleton();
		auto& presets = PresetManager::GetSingleton();
		const auto scene = Flat(8), bloom = Flat(4, .375f), adaptation = Flat(1, .625f, 1, 1);
		const std::string initial = "[GLOBAL]\nUseEffect=true\n[EFFECT]\nEnableBloom=true\nEnableAdaptation=true\n";
		const auto main = [](std::string_view colour) {
			return std::string(CommonFxh) + "Texture2D TextureBloom;\nfloat4 P() : SV_Target { return float4(" +
			       std::string(colour) + ", TextureBloom.Load(int3(0,0,0)).r, TextureAdaptation.Load(int3(0,0,0)).r, 1); }\ntechnique11 Draw { PASS(P) }";
		};
		const std::string helper = std::string(CommonFxh) + "float4 P() : SV_Target { return .5; }\ntechnique11 Draw { PASS(P) }";
		WritePreset("InputSwitch", initial, { { "enbeffect.fx", main(".25") }, { "enbbloom.fx", helper }, { "enbadaptation.fx", helper } });
		CHECK(Activate("InputSwitch") && effects.enbBloom.IsCompiled() && effects.enbAdaptation.IsCompiled());
		CHECK(Near(First(Render(&scene)).r, .25f));
		const auto root = PresetRoot("InputSwitch");
		Write(root / "enbseries/enbeffect.fx", main(".75"));
		Write(root / "enbseries/enbbloom.fx", "broken");
		Write(root / "enbseries/enbadaptation.fx", "broken");
		CHECK_MSG(!presets.ReloadActive(), "A broken active stage should leave the old chain running.");
		CHECK(Near(First(Render(&scene)).r, .25f));
		Write(root / "enbseries.ini", initial + "UseOriginalBloom=true\nUseOriginalAdaptation=true\n");
		CHECK_MSG(presets.ReloadActive(), "A stage handed to the game blocked the new preset settings.");
		const auto frame = Render(&scene, nullptr, &bloom, &adaptation);
		std::cout << "  game inputs after reload " << Text(First(frame)) << '\n';
		CHECK_MSG(frame.drawn && Near(First(frame).r, .75f) && Near(First(frame).g, .375f) && Near(First(frame).b, .625f),
			"Reload did not use the new shader and both game inputs.");
		CHECK(!Render(&scene).drawn);
		// A valid SRV can still be incompatible with an FX Texture2D<float4>.
		const auto integer = MakeTexture(4, 4, DXGI_FORMAT_R32_UINT, [](auto, auto) { return Pixel{ 1, 0, 0, 1 }; });
		Texture layers;
		const D3D11_TEXTURE2D_DESC desc{ 4, 4, 1, 2, DXGI_FORMAT_R16G16B16A16_FLOAT, { 1, 0 }, D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE };
		auto* device = GetWorld().device.get();
		winrt::check_hresult(device->CreateTexture2D(&desc, nullptr, layers.texture.put()));
		winrt::check_hresult(device->CreateShaderResourceView(layers.texture.get(), nullptr, layers.view.put()));
		for (const auto* invalid : { &integer, static_cast<const Texture*>(&layers) }) {
			CHECK_MSG(!Render(invalid, nullptr, &bloom, &adaptation).drawn, "Invalid scene reached a float shader.");
			CHECK_MSG(!Render(&scene, nullptr, invalid, &adaptation).drawn, "Invalid bloom replaced the game output.");
			CHECK_MSG(!Render(&scene, nullptr, &bloom, invalid).drawn, "Invalid luminance replaced the game output.");
			CHECK(Render(&scene, nullptr, &bloom, &adaptation, true).output == frame.output);
		}
		auto& settings = SettingManager::GetSingleton();
		for (const auto id : { effects.ids.useOriginalBloom, effects.ids.useOriginalAdaptation }) {
			settings.SetValue<bool>(id, false);
			const auto invalid = Render(&scene, nullptr, &bloom, &adaptation);
			CHECK(!invalid.threw && !invalid.drawn && effects.IsPresetLoaded());
			CHECK(!Overlays::Manager::GetSingleton().SavePreset());
			CHECK(!fs::exists(UserOverrides("InputSwitch")));
			settings.SetValue<bool>(id, true);
			CHECK(Overlays::Manager::GetSingleton().SavePreset() && !fs::exists(UserOverrides("InputSwitch")));
			CHECK(Render(&scene, nullptr, &bloom, &adaptation).output == frame.output);
		}
		// Both broken helpers were optional while the game supplied their textures.
		Write(root / "enbseries.ini", initial);
		CHECK_MSG(!presets.ReloadActive(), "Broken custom stages replaced the game inputs.");
		CHECK(Render(&scene, nullptr, &bloom, &adaptation).output == frame.output);
		Write(root / "enbseries/enbbloom.fx", helper);
		CHECK(!presets.ReloadActive());
		CHECK(Render(&scene, nullptr, &bloom, &adaptation).output == frame.output);
		Write(root / "enbseries/enbadaptation.fx", helper);
		CHECK(presets.ReloadActive() && effects.enbBloom.IsCompiled() && effects.enbAdaptation.IsCompiled());
		const auto custom = Render(&scene);
		CHECK(custom.drawn && Near(First(custom).g, .5f) && Near(First(custom).b, .5f));
		CHECK(Render(&scene, nullptr, &layers, &integer).drawn);

		// A disabled helper and an absent optional file are not compile failures.
		Write(root / "enbseries.ini", "[GLOBAL]\nUseEffect=true\n[EFFECT]\nEnableBloom=false\nEnableAdaptation=true\n");
		Write(root / "enbseries/enbbloom.fx", "broken");
		fs::remove(root / "enbseries/enbadaptation.fx");
		CHECK(presets.ReloadActive() && Render(&scene).drawn);
		settings.SetValue<bool>(effects.ids.useBloom, true);
		CHECK(!Render(&scene).drawn);
		settings.SetValue<bool>(effects.ids.useBloom, false);
		CHECK(Render(&scene).drawn);

		WritePreset("InvalidSwitch", initial, { { "enbeffect.fx", main(".5") }, { "enbbloom.fx", "broken" } });
		presets.DiscoverPresets();
		CHECK(!presets.SwitchPreset("InvalidSwitch", false) && presets.GetActivePresetId() == "InputSwitch");
		CHECK(effects.IsPresetLoaded() && Near(First(Render(&scene)).r, .75f));
		RemovePreset("InvalidSwitch");
		TakeLog();
		RemovePreset("InputSwitch");
		ResetWorld();
	}

	void TestDrawFailures()
	{
		ResetWorld();
		auto& effects = EffectManager::GetSingleton();
		const auto scene = Flat(8, .25f);
		// Force the alternate quad layout to fail. Both the first draw and a retry
		// must decline the frame, even if an earlier pass used a valid layout.
		const std::string incompatible = R"(
float4 Quad(float3 p : SV_POSITION, float2 uv : TEXCOORD0, float3 n : NORMAL) : SV_Position {
	return float4(p + n * uv.x, 1);
}
float4 White() : SV_Target { return 1; }
technique11 Draw {
	pass BadInput { SetVertexShader(CompileShader(vs_5_0, Quad())); SetPixelShader(CompileShader(ps_5_0, White())); }
}
)";
		WritePreset("DrawFailures", "[GLOBAL]\nUseEffect=true\n", { { "enbeffect.fx", incompatible } });
		CHECK(Activate("DrawFailures"));
		CHECK(effects.enbEffect.IsCompiled());
		CHECK_MSG(!Render(&scene).drawn, "An incompatible SV_POSITION layout counted as a draw.");
		CHECK_MSG(!Render(&scene).drawn, "An invalid input layout was cached as the shared layout.");
		RemovePreset("DrawFailures");

		const std::string valid = std::string(CommonFxh) + R"(
float4 P() : SV_Target { return .5; }
technique11 Draw { PASS(P) }
)";
		WritePreset("CopyFailures", "[GLOBAL]\nUseEffect=true\n[EFFECT]\nEnableDithering=true\n", { { "enbeffect.fx", valid } });
		CHECK(Activate("CopyFailures"));
		CHECK(Render(&scene).drawn);
		// A default-usage buffer cannot be mapped for a CPU write-discard.
		D3D11_BUFFER_DESC desc{};
		desc.ByteWidth = 16;
		desc.Usage = D3D11_USAGE_DEFAULT;
		desc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
		winrt::com_ptr<ID3D11Buffer> buffer;
		winrt::check_hresult(GetWorld().device->CreateBuffer(&desc, nullptr, buffer.put()));
		const auto original = effects.ditherConstantBuffer;
		effects.ditherConstantBuffer = buffer;
		CHECK_MSG(!Render(&scene).drawn, "A failed dither upload left the output marked valid.");
		effects.ditherConstantBuffer = nullptr;
		CHECK_MSG(!Render(&scene).drawn, "The final copy ran without its constants.");
		effects.ditherConstantBuffer = original;
		CHECK_MSG(Render(&scene, nullptr, nullptr, nullptr, true).drawn, "A failed copy prevented a same-frame retry.");
		RemovePreset("CopyFailures");
		ResetWorld();
	}

	void TestStageHistory()
	{
		ResetWorld();
		auto& effects = EffectManager::GetSingleton();
		auto& settings = SettingManager::GetSingleton();
		// The focus helper and a side target both have to forget a cut made while
		// the entire stage was off. A disabled Draw helper is tested separately.
		const std::string focus = std::string(CommonFxh) + R"(
Texture2D TextureDepth, TexturePrevious, TextureCurrent, TextureFocus, RenderTargetR32F;
float4 DofParameters;
float4 DepthPS() : SV_Target { return TextureDepth.Load(int3(0,0,0)).rrrr; }
float4 FocusPS() : SV_Target {
	return lerp(TexturePrevious.Load(int3(0,0,0)).r, TextureCurrent.Load(int3(0,0,0)).r, DofParameters.w);
}
float4 ShowPS() : SV_Target {
	return float4(TextureFocus.Load(int3(0,0,0)).r, RenderTargetR32F.Load(int3(0,0,0)).r, 0, 1);
}
technique11 ReadFocus { PASS(DepthPS) }
technique11 Focus { PASS(FocusPS) }
technique11 Draw { PASS(ShowPS) }
technique11 Draw1 <string RenderTarget="RenderTargetR32F";> { PASS(DepthPS) }
)";
		const std::string adaptation = std::string(CommonFxh) + R"(
Texture2D TexturePrevious, TextureCurrent;
float4 AdaptationParameters;
float4 Meter() : SV_Target {
	return lerp(TexturePrevious.Load(int3(0,0,0)).r, TextureCurrent.Load(int3(0,0,0)).r, AdaptationParameters.w);
}
technique11 Draw { PASS(Meter) }
)";
		const std::string main = std::string(CommonFxh) + R"(
float4 Result() : SV_Target { return float4(TextureColor.Load(int3(0,0,0)).rg, TextureAdaptation.Load(int3(0,0,0)).r, 1); }
technique11 Draw { PASS(Result) }
)";
		WritePreset("StageHistory", "[GLOBAL]\nUseEffect=true\n[EFFECT]\nEnableAdaptation=true\nEnableDepthOfField=true\n[ADAPTATION]\nAdaptationTime=1\n",
			{ { "enbdepthoffield.fx", focus }, { "enbadaptation.fx", adaptation }, { "enbeffect.fx", main } });
		CHECK(Activate("StageHistory"));
		PrintLog("  load: ");
		const auto id = [&](const char* key) { return settings.GetSettingID(key, "EFFECT"); };
		const auto focusID = id("EnableDepthOfField"), meterID = id("EnableAdaptation"), originalID = id("UseOriginalAdaptation");
		timer[3] = 0.25f;
		const auto depth = [](float z) {
			return MakeTexture(8, 4, DXGI_FORMAT_R32_FLOAT, [z](std::uint32_t, std::uint32_t) { return Pixel{ z, 0, 0, 1 }; });
		};
		const auto distant = depth(.125f), close = depth(.875f), bright = Flat(8, .875f), dark = Flat(8, .125f), game = Flat(1, .3f);
		const auto first = Render(&dark, &distant);
		CHECK(first.drawn);
		const auto second = Render(&dark, &distant);
		CHECK_MSG(Near(First(first).r, .125f) && Near(First(first).g, 0) && Near(First(second).g, .125f),
			"The focus fixture did not read the previous side target.");
		settings.SetValue<bool>(focusID, false);
		for (int i = 0; i < 30; ++i)
			CHECK(Render(&bright, &close).drawn);
		settings.SetValue<bool>(focusID, true);
		const auto resumed = Render(&bright, &close);
		std::cout << "  focus after a gap " << Text(First(resumed)) << '\n';
		CHECK_MSG(resumed.drawn && Near(First(resumed).r, .875f) && Near(First(resumed).g, 0), "Depth of field used old focus or a stale side target.");
		CHECK_MSG(Near(Variable(effects.enbAdaptation, "AdaptationParameters")[3], .25f), "Focus reset an uninterrupted meter.");
		for (bool original : { false, true }) {
			settings.SetValue<bool>(original ? originalID : meterID, original);
			for (int i = 0; i < 30; ++i)
				CHECK(Render(&dark, &distant, nullptr, original ? &game : nullptr).drawn);
			settings.SetValue<bool>(original ? originalID : meterID, !original);
			const auto restarted = Render(&dark, &distant);
			std::cout << "  meter after a gap, game " << original << " " << Text(First(restarted)) << '\n';
			CHECK_MSG(Near(Variable(effects.enbDepthOfField, "DofParameters")[3], .25f) && Near(First(restarted).g, .125f),
				"Meter reset an uninterrupted focus or side target.");
			CHECK_MSG(restarted.drawn && Near(Variable(effects.enbAdaptation, "AdaptationParameters")[3], 1) &&
						  Near(First(restarted).b, First(first).b, .001f),
				"Adaptation continued from the pre-gap exposure.");
			Render(&bright, &close);
			Render(&bright, &close);
		}
		auto& focusInput = effects.enbDepthOfField.effectTextureCache.at("TextureReadFocus");
		auto saved = std::move(focusInput.rtv);
		CHECK_MSG(!Render(&dark, &distant).drawn, "Missing focus input advanced the meter.");
		focusInput.rtv = std::move(saved);
		const auto retried = Render(&dark, &distant, nullptr, nullptr, true);
		CHECK_MSG(retried.drawn && Near(First(retried).r, .125f) && Near(First(retried).g, 0.f) &&
					  Near(Variable(effects.enbAdaptation, "AdaptationParameters")[3], 1.f),
			"A failed stage left live history on retry.");
		timer = FixedTimer;
		RemovePreset("StageHistory");
		ResetWorld();
	}

	// Histories after a cut or a resize, and what the chain does when enbeffect.fx draws nothing.
	void TestHistory()
	{
		std::cout << "Histories\n";
		ResetWorld();
		auto& effects = EffectManager::GetSingleton();
		auto& settings = SettingManager::GetSingleton();
		const std::string adaptation = std::string(CommonFxh) + R"(
Texture2D TextureCurrent, TexturePrevious;
float4 AdaptationParameters;
float4 Sample() : SV_Target { return 0.5; }
float4 Meter() : SV_Target { return TexturePrevious.Load(int3(0,0,0)).r * 0.5; }
technique11 Downsample { PASS(Sample) }
technique11 Draw { PASS(Meter) }
)";
		const std::string effect = std::string(CommonFxh) + R"(
Texture2D RenderTarget64, RenderTarget32, RenderTargetRGBA64F;
float4 Trail() : SV_Target { return RenderTarget32.Load(int3(0,0,0)) * 0.5 + 0.25; }
float4 Keep() : SV_Target { return RenderTarget64.Load(int3(0,0,0)); }
float4 Show() : SV_Target { return float4(RenderTarget64.Load(int3(0,0,0)).r, TextureAdaptation.Load(int3(0,0,0)).r, RenderTargetRGBA64F.Load(int3(0,0,0)).r, 1); }
float4 Nothing() : SV_Target { return 0.5; }
technique11 Draw <string UIName="Draw"; string RenderTarget="RenderTarget64";> { PASS(Trail) }
technique11 Draw1 <string RenderTarget="RenderTarget32";> { PASS(Keep) }
technique11 Draw2 { PASS(Show) }
technique11 Side <string UIName="Side"; string RenderTarget="RenderTargetRGBA64F";> { PASS(Nothing) }
technique11 Odd <string UIName="Odd"; string RenderTarget="RenderTargetNone";> { PASS(Nothing) }
technique11 ORIGINALPOSTPROCESS <string UIName="Original";> { PASS(Nothing) }
)";
		WritePreset("History", "[GLOBAL]\nUseEffect=true\n[EFFECT]\nEnableAdaptation=true\n[ADAPTATION]\nAdaptationTime=1\n",
			{ { "common.fxh", CommonFxh }, { "enbadaptation.fx", adaptation }, { "enbeffect.fx", effect } });
		CHECK(Activate("History"));
		const auto loadLog = PrintLog("  load: ");
		CHECK(effects.IsPresetLoaded());
		CHECK_MSG(std::ranges::any_of(effects.enbEffect.GetWarnings(), [](const std::string& a_warning) { return a_warning.contains("unsupported RenderTarget RenderTargetNone"); }),
			"An unsupported RenderTarget name was not reported.");

		auto scene = Flat(8);
		// Two side targets carry a value from frame to frame: 0.25, 0.375, 0.4375. The meter halves its history from 1.
		auto frame = Render(&scene);
		std::cout << "  first frame " << Text(First(frame)) << '\n';
		CHECK_MSG(Near(First(frame).r, 0.25f) && Near(First(frame).g, 0.5f), "The first frame did not start from empty histories.");
		frame = Render(&scene);
		frame = Render(&scene);
		std::cout << "  third frame " << Text(First(frame)) << '\n';
		CHECK_MSG(Near(First(frame).r, 0.4375f) && Near(First(frame).g, 0.125f), "Histories did not carry from frame to frame.");

		// The override changes the executed technique without changing the editor selection.
		const auto original = settings.GetSettingID("UseOriginalPostProcessing", "EFFECT");
		settings.SetValue<bool>(original, true);
		CHECK(Near(First(Render(&scene)).r, .5f));
		CHECK(Near(First(Render(&scene)).r, .5f));
		settings.SetValue<bool>(original, false);
		frame = Render(&scene);
		std::cout << "  after original post-processing " << Text(First(frame)) << '\n';
		CHECK_MSG(frame.drawn && Near(First(frame).r, .25f) && Near(First(frame).g, .015625f, .001f),
			"Switching the original technique kept an old side target or reset the separate meter.");

		// A skipped frame.
		++frameNumber;
		frame = Render(&scene);
		std::cout << "  after a skipped frame " << Text(First(frame)) << '\n';
		CHECK_MSG(Near(First(frame).r, 0.25f) && Near(First(frame).g, 0.5f), "A skipped frame kept a side target or the exposure history.");
		Render(&scene);

		// A resize. The fixed-size side target is cleared with the rest.
		scene = Flat(16);
		frame = Render(&scene);
		std::cout << "  after a resize " << Text(First(frame)) << '\n';
		CHECK_MSG(Near(First(frame).r, 0.25f) && Near(First(frame).g, 0.5f), "A resize kept a side target or the exposure history.");
		Render(&scene);

		// A cut while adaptation is switched off, then switched on again: the history must not be the one from before the cut.
		const auto enable = settings.GetSettingID("EnableAdaptation", "EFFECT");
		settings.SetValue<bool>(enable, false);
		Render(&scene);
		GetWorld().frame.resets = static_cast<cs::render::ResetMask>(cs::render::ResetReason::kLoad);
		Render(&scene);
		GetWorld().frame.resets = 0;
		settings.SetValue<bool>(enable, true);
		frame = Render(&scene);
		std::cout << "  adaptation switched on after a cut it did not see " << Text(First(frame)) << '\n';
		CHECK_MSG(Near(First(frame).g, 0.5f), "The exposure history survived a cut made while adaptation was off.");

		// A technique that only writes a side target leaves no image.
		effects.enbEffect.selectedTechniqueIndex = 1;
		frame = Render(&scene);
		std::cout << "  enbeffect.fx with a side-target-only technique: drawn " << frame.drawn << ", output " << Text(First(frame)) << '\n';
		CHECK_MSG(!frame.drawn, "H-023: A side target replaced the game's tonemap with an ungraded HDR copy.");

		// An unsupported target name draws to the regular output.
		effects.enbEffect.selectedTechniqueIndex = 2;
		frame = Render(&scene);
		std::cout << "  unsupported RenderTarget: drawn " << frame.drawn << ", output " << Text(First(frame)) << '\n';
		CHECK_MSG(frame.drawn && Near(First(frame).r, 0.5f), "An unsupported RenderTarget did not draw to the regular output.");

		RemovePreset("History");
		ResetWorld();
	}

	Effect::UIVariable* Labelled(Effect& a_effect, std::string_view a_label)
	{
		const auto found = std::ranges::find_if(a_effect.uiVariables, [&](const Effect::UIVariable& a_variable) { return a_variable.displayName == a_label; });
		return found == a_effect.uiVariables.end() ? nullptr : &*found;
	}

	// The earlier suite's TestEditor fixture: defines, groups, control flags, nested includes and the saved edits.
	void TestControls()
	{
		std::cout << "Controls\n";
		ResetWorld();
		auto& effects = EffectManager::GetSingleton();
		auto& settings = SettingManager::GetSingleton();
		const std::string values = R"FX(
#pragma exists("nested/values.fxh", HAS_VALUES)
#pragma exists("absent.dds", HAS_IMAGE)
#if !HAS_VALUES || HAS_IMAGE || ENB_EXT_VER_MINOR != 6
#error Bad preprocessor flags
#endif
#pragma uidefine(int QUALITY < string UIName = "Quality"; \
string UIGroup = "Options"; string UniqueName = "Profile"; string UIList = "Low, High"; > = 0)
#pragma uidefine(bool USE_TINT < string UIName = "Enabled"; > = false)
#pragma uidefine(float AMOUNT < string UIName = "Intensity"; > = 0.25)
#pragma uidefine(int MODE < string UIName = "Mode"; string UIWidget = "Dropdown"; string UIList = "One, Two, Three"; > = 0)
#if QUALITY == 42
#error Invalid quality
#endif
#if 0
#include "absent.fxh"
#pragma uidefine(int UNUSED < string UIName = "Inactive"; > = 1)
#pragma uidefine(int PICK < string UIName = "Unused choice"; > = 8)
#else
#pragma uidefine(int PICK < string UIName = "Active choice"; > = 4)
#endif
#if PICK != 4
#error Unexpected choice
#endif
#define LABEL(x) #x
)FX";
		const std::string effect = R"FX(
#include "nested/options.fxh"
#include "common.fxh"
string start < bool UIGroupBegin=true; > = "Grade";
float3 Tone < string UIName=LABEL(Tint); > = float3(0,0,0);
string stop < bool UIGroupEnd=true; > = "";
bool Toggle < string UIName="Toggle"; > = true;
float Fixed < string UIName="Fixed"; bool UIReadOnly=true; > = 1;
int Style < string UIName="Style"; string UIList="A, B, C"; > = 1;
int Level < string UIName="Level"; string UIWidget="Quality"; string UIList="A, B"; > = 1;
float Skip < string UIName="Skip"; string UIHidden="true"; > = 1;
int Levels < string UIName="Steps"; int UIMin=0; int UIMax=8; > = 1;
float3 Colour < string UIName="Colour"; string UIWidget="Color"; > = float3(0,0,0);
float4 Zero() : SV_Target { return 0; }
float4 Shade() : SV_Target {
#if USE_TINT && QUALITY
	return float4(AMOUNT, Tone.y, Toggle ? 0 : Levels * 0.1 + Colour.b, 1);
#else
	return 0;
#endif
}
technique11 First <string UIName="Disabled";> { PASS(Zero) }
technique11 Second <string UIName="Enabled";> { PASS(Shade) }
)FX";
		const std::string options = "#include \"values.fxh\"\n";
		WritePreset("Controls", "[GLOBAL]\nUseEffect=true\n[WEATHER]\nEnableMultipleWeathers=true\n",
			{ { "common.fxh", CommonFxh }, { "nested/values.fxh", values }, { "nested/options.fxh", options }, { "enbeffect.fx", effect },
				{ "enbeffect.fx.ini", "[ENBEFFECT.FX]\nProfile=0\nGrade . TintY=0.25\n; preserve this\n" },
				{ "_weatherlist.ini", "[WEATHER003]\nFileName=wet.ini\nWeatherIDs=A0\n" }, { "wet.ini", "[LENS]\nAmountDay=0.5\n" } });
		const auto root = PresetRoot("Controls");
		const auto before = HashTree(root);
		CHECK(Activate("Controls"));
		PrintLog("  load: ");
		CHECK_MSG(effects.IsPresetLoaded(), "The controls fixture did not load.");
		if (!effects.IsPresetLoaded()) {
			for (const auto& error : effects.enbEffect.GetErrors())
				std::cout << "    " << error;
			return;
		}
		auto& stage = effects.enbEffect;
		for (const auto& control : stage.uiVariables)
			std::cout << "    control " << control.name << " '" << control.displayName << "' group '" << control.group << "' key '" << Effect::GetVariableIniKey(control)
					  << "' define " << control.isDefine << " read-only " << control.isReadOnly << " hidden " << control.isHidden << " label " << control.isLabel << '\n';
		CHECK_MSG(!fs::exists(UserOverrides("Controls")) && HashTree(root) == before, "Opening the editor changed the preset.");
		CHECK_MSG(stage.techniqueDropdown.name == "Technique" && stage.techniqueDropdown.visible, "An unlabelled selector lost its defaults.");
		auto* quality = Labelled(stage, "Quality");
		auto* mode = Labelled(stage, "Mode");
		CHECK_MSG(quality && quality->isDefine && Effect::GetVariableIniKey(*quality) == "Profile" && mode && mode->isDefine && mode->dropdownItems.size() == 3, "Missing define dropdown.");
		CHECK_MSG(quality && quality->widgetType == Effect::UIWidgetType::Dropdown && quality->dropdownItems.size() == 2 &&
					  quality->dropdownItems.front() == "Low" && quality->dropdownItems.back() == "High",
			"An integer define with a list and no widget lost its choices.");
		const auto* raw = Labelled(stage, "Style");
		const auto* levels = Labelled(stage, "Level");
		CHECK(raw && raw->widgetType == Effect::UIWidgetType::Dropdown && raw->dropdownItems.size() == 3);
		CHECK(levels && levels->widgetType == Effect::UIWidgetType::Quality && levels->dropdownItems.size() == 5 && levels->intMin == -1);
		auto* fixed = Labelled(stage, "Fixed");
		auto* skip = Labelled(stage, "Skip");
		CHECK_MSG(fixed && fixed->isReadOnly && (!skip || skip->isHidden), "Control flags lost.");
		CHECK(!Labelled(stage, "Inactive") && !Labelled(stage, "Unused choice"));
		const auto* choice = Labelled(stage, "Active choice");
		CHECK(choice && choice->isDefine && choice->name == "PICK" && choice->intValue == 4 && choice->defaultIntValue == 4);
		auto* tone = Labelled(stage, "Tint");
		CHECK_MSG(tone && Effect::GetVariableIniKey(*tone) == "Grade.Tint" && tone->vectorValue[1] == 0.25f, "Grouped component key not normalised.");
		auto* toggle = Labelled(stage, "Toggle");
		auto* steps = Labelled(stage, "Steps");
		auto* enabled = Labelled(stage, "Enabled");
		auto* intensity = Labelled(stage, "Intensity");
		auto* colour = Labelled(stage, "Colour");
		CHECK_MSG(tone && toggle && steps && quality && enabled && intensity && colour, "A fixture control is missing.");
		if (!(tone && toggle && steps && quality && enabled && intensity && colour))
			return;

		tone->vectorValue[1] = 0.625f;
		toggle->boolValue = false;
		steps->intValue = 3;
		quality->intValue = 1;
		enabled->boolValue = true;
		intensity->floatValue = 0.75f;
		colour->vectorValue[2] = 0.2f;
		stage.selectedTechniqueIndex = 1;
		stage.UpdateUIVariables();
		settings.SetValue<float>(settings.GetSettingID("Brightness", "COLORCORRECTION"), 1.25f);
		CHECK_MSG(Overlays::Manager::GetSingleton().SavePreset(), "The edits could not be saved.");
		PrintLog("  save: ");
		auto saved = ReadFile(UserOverrides("Controls"));
		std::cout << "  overrides file:\n"
				  << saved;
		CHECK_MSG(!saved.empty() && HashTree(root) == before, "Save overwrote original settings.");
		CHECK_MSG(!saved.contains("fixed=") && !saved.contains("skip="), "Saved hidden or read-only controls.");
		Write(UserOverrides("Controls"), saved + "[weather003.lens]\r\namountday=2\r\n");

		CHECK(Activate("Controls"));
		PrintLog("  load: ");
		auto& world = GetWorld();
		world.currentWeather = 0xA0;
		world.hour = 13.0f;
		const auto scene = Flat(8);
		auto frame = Render(&scene);
		const float lens = settings.GetInterpolatedTimeOfDayValue("Amount", "LENS");
		std::cout << "  reopened preset: " << Text(First(frame)) << ", lens amount " << lens << ", brightness " << settings.GetValue<float>("Brightness", "COLORCORRECTION") << '\n';
		CHECK_MSG(Near(lens, 2.0f, 1e-4f) && settings.GetValue<float>("Brightness", "COLORCORRECTION") == 1.25f, "Weather or global edits did not persist.");
		// The scene reaches the preset through the colour correction, so brightness 1.25 does not show in these constants.
		CHECK_MSG(frame.drawn && Near(First(frame).r, 0.75f, 0.002f) && Near(First(frame).g, 0.625f, 0.002f) && Near(First(frame).b, 0.5f, 0.002f), "Saved controls did not reach the GPU.");

		Write(root / "enbseries" / "nested" / "options.fxh", options + "\n#undef AMOUNT\n#define AMOUNT 0.375\n");
		CHECK(Activate("Controls"));
		TakeLog();
		frame = Render(&scene);
		CHECK_MSG(frame.drawn && Near(First(frame).r, 0.375f, 0.002f), "Edited nested include did not reach the GPU.");
		Write(root / "enbseries" / "nested" / "options.fxh", options);
		CHECK(Activate("Controls"));
		TakeLog();
		frame = Render(&scene);
		CHECK_MSG(frame.drawn && Near(First(frame).r, 0.75f, 0.002f), "Restored include was not used again.");

		Write(root / "enbseries" / "nested" / "options.fxh", "#error Broken preset during rescan\n");
		const auto lastWorking = stage.effect;
		CHECK(!Activate("Controls"));
		TakeLog();
		frame = Render(&scene);
		CHECK_MSG(effects.IsPresetLoaded() && frame.drawn && stage.effect == lastWorking && Near(First(frame).r, 0.75f, 0.002f),
			"T-072, T-073 A broken include must leave the previous shaders drawing.");
		CHECK(!PresetManager::GetSingleton().GetSwitchError().empty());
		CHECK(Near(settings.GetInterpolatedTimeOfDayValue("Amount", "LENS"), 2.0f, 1e-4f));
		Write(root / "enbseries" / "nested" / "options.fxh", options);
		CHECK(Activate("Controls"));
		TakeLog();
		CHECK_MSG(effects.IsPresetLoaded() && stage.effect != lastWorking && Render(&scene).drawn, "Fixed preset did not replace the old host.");

		const auto bytes = ReadFile(UserOverrides("Controls"));
		const auto restored = stage.effect;
		auto* editQuality = Labelled(stage, "Quality");
		auto* editColour = Labelled(stage, "Colour");
		CHECK(editQuality && editColour);
		if (editQuality && editColour) {
			const auto previous = editColour->vectorValue[2];
			editColour->vectorValue[2] = std::numeric_limits<float>::infinity();
			stage.UpdateUIVariables();
			CHECK(!Overlays::Manager::GetSingleton().SavePreset());
			CHECK(ReadFile(UserOverrides("Controls")) == bytes);
			CHECK(Near(First(Render(&scene)).b, 0.5f, 0.002f));
			editColour->vectorValue[2] = previous;
			editQuality->intValue = 42;
			CHECK_MSG(!Overlays::Manager::GetSingleton().SavePreset(), "T-077 Invalid edited define was saved.");
			CHECK(ReadFile(UserOverrides("Controls")) == bytes);
			CHECK(stage.effect == restored && Render(&scene).drawn);
			editQuality->intValue = 1;
			CHECK(Overlays::Manager::GetSingleton().SavePreset());
			CHECK(ReadFile(UserOverrides("Controls")) == bytes);
		}

		for (const char* value : { "profile=1 + 1", "intensity=NaN", "enabled=1 + 0" }) {
			Write(UserOverrides("Controls"), saved + "[enbeffect.fx]\r\n" + value + "\r\n");
			CHECK_MSG(!Activate("Controls"), "A non-literal INI define reached the shader.");
			TakeLog();
			CHECK(stage.effect == restored && Render(&scene).drawn);
		}
		Write(UserOverrides("Controls"), saved + "[enbeffect.fx]\r\nprofile=42\r\n");
		CHECK(!Activate("Controls"));
		TakeLog();
		CHECK_MSG(effects.IsPresetLoaded() && stage.effect == restored && Render(&scene).drawn,
			"T-077 A bad define on disk must leave the last working shaders loaded.");
		fs::remove(UserOverrides("Controls"));
		CHECK(Activate("Controls"));
		TakeLog();
		CHECK_MSG(effects.IsPresetLoaded() && stage.selectedTechniqueIndex == 0, "Original preset was not restored.");

		// The override file cannot be written: the edit is reported as not saved and the preset keeps drawing.
		fs::create_directories(UserOverrides("Controls"));
		if (auto* edited = Labelled(stage, "Tint"))
			edited->vectorValue[1] = 0.5f;
		stage.UpdateUIVariables();
		const bool written = Overlays::Manager::GetSingleton().SavePreset();
		TakeLog();
		CHECK_MSG(!written && effects.IsPresetLoaded() && Render(&scene).drawn, "Failed save replaced the working preset.");
		fs::remove(UserOverrides("Controls"));

		// UseEffect, from the author and from the user. The switch itself is acted on by the plugin's feature class, which this suite does not build.
		const auto useEffect = [&] { return settings.GetValue<bool>("UseEffect", "GLOBAL"); };
		Write(root / "enbseries.ini", "[GLOBAL]\nUseEffect=false\n");
		CHECK(Activate("Controls"));
		CHECK_MSG(!useEffect(), "A disabled preset kept rendering after rescan.");
		Write(root / "enbseries.ini", "[GLOBAL]\nUseEffect=true\n[WEATHER]\nEnableMultipleWeathers=true\n");
		CHECK(Activate("Controls"));
		CHECK_MSG(useEffect() && effects.IsPresetLoaded(), "Rescan ignored a re-enabled preset.");
		Write(UserOverrides("Controls"), "[global]\r\nuseeffect=false\r\n");
		CHECK(Activate("Controls"));
		CHECK_MSG(!useEffect(), "Disabled preset retained ownership.");
		fs::remove(UserOverrides("Controls"));
		CHECK(Activate("Controls"));
		TakeLog();
		CHECK_MSG(HashTree(root) == before, "The author's files changed.");

		RemovePreset("Controls");
		ResetWorld();
	}

	// The earlier suite's TestWeatherAndCamera: weather-separated controls, camera bindings and the sun.
	void TestClimate()
	{
		std::cout << "Climate\n";
		ResetWorld();
		auto& effects = EffectManager::GetSingleton();
		const std::string effect = R"FX(
#include "common.fxh"
#if !ENB_EXT_INV_CAM_ROT_MAT_AVAILABLE || !ENB_EXT_WVP_MAT_AVAILABLE || !ENB_EXT_INV_WVP_MAT_AVAILABLE
#error Missing matrix availability macro
#endif
float4 C0 <string ExternBinding="InvCamRotMatColumn0";>;
float4 C1 <string ExternBinding="InvCamRotMatColumn1";>;
float4 C2 <string ExternBinding="InvCamRotMatColumn2";>;
float4 C3 <string ExternBinding="WVPMatColumn0";>;
float4 C4 <string ExternBinding="WVPMatColumn1";>;
float4 C5 <string ExternBinding="WVPMatColumn2";>;
float4 C6 <string ExternBinding="WVPMatColumn3";>;
float4 C7 <string ExternBinding="InvWVPMatColumn0";>;
float4 C8 <string ExternBinding="InvWVPMatColumn1";>;
float4 C9 <string ExternBinding="InvWVPMatColumn2";>;
float4 C10 <string ExternBinding="InvWVPMatColumn3";>;
float4 LightParameters;
float Wet <string UIName="Wet"; string UniqueName="Wetness"; string Separation="ExteriorWeather";> = 0.2;
float Amount = 0.05;
float AmountDay <string UIName="Day - Amount"; string Separation="Weather";> = 0.3;
float AmountSunrise <string UIName="|- Sunrise - Amount"; string Separation="Weather";> = 0.1;
float AmountInterior <string UIName="Interior - Amount"; string Separation="Weather";> = 0.9;
float3 Tint <string UIName="Tint"; string Separation="Weather";> = float3(0.1,0.4,0.3);
float4 Shade() : SV_Target { return float4(Wet, Amount, Tint.y + (C10.w - 233) / 100, 1) + LightParameters; }
technique11 Draw { PASS(Shade) }
)FX";
		WritePreset("Climate", "[GLOBAL]\nUseEffect=true\n[WEATHER]\nEnableMultipleWeathers=true\nEnableLocationWeather=true\n",
			{ { "common.fxh", CommonFxh }, { "enbeffect.fx", effect },
				{ "_weatherlist.ini",
					"[WEATHER003]\nFileName=wet.ini\nWeatherIDs=AA\n[WEATHER004]\nFileName=dry.ini\nWeatherIDs=BB\n[WEATHER000]\nFileName=dry.ini\nWeatherIDs=DD\n"
					"[WEATHER4294967295]\nFileName=dry.ini\nWeatherIDs=CC\n" },
				{ "_locationweather.ini", "[ABC]\n123=BB\n[0]\n234=AA\n[invalid]\n123=BB\n" },
				{ "wet.ini", "[ENBEFFECT.FX]\nWetness=0.8\nDay - Amount=0.6\nTintY=0.8\n" },
				{ "dry.ini", "[ENBEFFECT.FX]\nWetness=0.4\nDay - Amount=0.2\nTintX=0.7\n" } });
		CHECK(Activate("Climate"));
		PrintLog("  load: ");
		CHECK_MSG(effects.IsPresetLoaded(), "The climate fixture did not load.");
		if (!effects.IsPresetLoaded())
			return;
		CHECK_MSG(effects.enbEffect.externBindings.size() == 11, "Missing camera bindings.");

		auto& world = GetWorld();
		world.currentWeather = 0x030000AA;
		world.previousWeather = 0x040000BB;
		world.transition = 0.25f;
		world.hour = 13.0f;
		cs::engine::WorldCameraRecord camera{};
		for (int row = 0; row < 4; ++row)
			for (int col = 0; col < 4; ++col) {
				const float value = static_cast<float>(row * 10 + col);
				camera.ViewInverse.m[row][col] = value;
				camera.ViewProjection.m[row][col] = 100 + value;
				camera.ViewProjectionInverse.m[row][col] = 200 + value;
			}
		world.camera = camera;
		const auto scene = Flat(8);
		const auto draw = [&](float a_red, float a_green, float a_blue, const char* a_case) {
			const auto frame = Render(&scene);
			const auto pixel = First(frame);
			std::cout << "  " << a_case << ": " << Text(pixel) << ", expected (" << a_red << ", " << a_green << ", " << a_blue << ")\n";
			CHECK_MSG(frame.drawn && Near(pixel.r, a_red, 0.002f) && Near(pixel.g, a_green, 0.002f) && Near(pixel.b, a_blue, 0.002f), "Wrong weather, time or camera value.");
		};
		draw(0.5f, 0.3f, 0.5f, "weather blend 0.25 from dry to wet");

		bool columns = true;
		for (int i = 0; i < 11; ++i) {
			const auto value = Variable(effects.enbEffect, std::format("C{}", i).c_str());
			const float first = static_cast<float>(i < 3 ? i : i < 7 ? 100 + i - 3 :
																	   200 + i - 7);
			for (int j = 0; j < 4; ++j)
				columns &= value[j] == first + 10 * j;
			if (!Near(value, { first, first + 10, first + 20, first + 30 }, 0))
				std::cout << "    C" << i << " " << Text(value) << '\n';
		}
		CHECK_MSG(columns, "Camera columns transposed or misbound.");

		world.camera->ViewProjectionUnjittered._11 = 1;
		world.camera->ViewProjectionUnjittered._22 = 2;
		world.camera->ViewProjectionUnjittered._34 = 2;
		world.camera->ViewProjectionUnjittered._41 = 99;
		world.sunDirection = { 0.5f, -0.125f, 1.0f };
		world.sunVisibility = 0.75f;
		draw(0.75f, 0.175f, 0.5f, "sun in view");
		const Vector light{ effects.commonData.lightParameters[0], effects.commonData.lightParameters[1], effects.commonData.lightParameters[2], effects.commonData.lightParameters[3] };
		CHECK_MSG(Near(light, { 0.25f, -0.125f, 0, 0.75f }, 1e-6f), "Incorrect sun projection or visibility.");
		world.sunDirection = { 0.0f, 0.0f, -1.0f };
		world.sunVisibility = 1.0f;
		draw(0.5f, 0.3f, 0.5f, "sun behind the camera");
		CHECK_MSG(std::ranges::all_of(effects.commonData.lightParameters, [](float a_value) { return a_value == 0; }), "Sun behind the camera kept stale coordinates.");
		world.sunDirection.reset();

		world.camera->ViewProjectionInverse.m[3][3] += 10;
		draw(0.5f, 0.3f, 0.6f, "camera changed");
		world.camera->ViewProjectionInverse.m[3][3] -= 10;
		const auto kept = world.camera;
		world.camera.reset();
		CHECK_MSG(!Render(&scene).drawn, "A stale camera was reused.");
		world.camera = kept;

		// The user's edits: a base component, and a value and a component for one weather.
		const auto root = PresetRoot("Climate");
		const auto before = HashTree(root);
		const std::string base = "[enbeffect.fx]\r\ntinty=0.2\r\n";
		const std::string edits = base + "[weather003.enbeffect.fx]\r\nwetness=0.6\r\ntinty=0.7\r\n";
		const auto reopen = [&](const std::string& a_overrides) {
			Write(UserOverrides("Climate"), a_overrides);
			CHECK(Activate("Climate"));
			PrintLog("  load: ");
		};
		reopen(edits);
		draw(0.45f, 0.3f, 0.325f, "the user's weather edits");
		reopen(base + "[weather004.lens]\r\namountday=1.5\r\n");
		draw(0.5f, 0.3f, 0.35f, "one weather's edits reset");
		reopen(edits);
		draw(0.45f, 0.3f, 0.325f, "edits restored");
		world.transition = 1.0f;
		world.hour = 10.0f;
		draw(0.6f, 0.1f + 0.5f * std::pow(0.5f, 0.6f), 0.7f, "settled wet weather at 10:00");
		world.hour = 13.0f;
		world.hasCell = true;
		world.worldSpace = 0x10000ABC;
		world.location = 0x20000123;
		draw(0.4f, 0.2f, 0.2f, "location weather selects dry");
		world.worldSpace = 0;
		world.interior = world.skylessInterior = true;
		draw(0.2f, 0.9f, 0.7f, "interior");
		world.currentWeather = 0xCC;
		draw(0.2f, 0.9f, 0.2f, "interior, weather in a group numbered above 16777215");
		CHECK_MSG(!WeatherManager::GetSingleton().FindWeatherEntry(0xCC), "A weather group numbered above 16777215 was listed.");
		world.lightingTemplate = 0x010000AA;
		draw(0.2f, 0.9f, 0.7f, "interior lighting template");
		world.lightingTemplate = 0;
		draw(0.2f, 0.9f, 0.2f, "no template");
		world.location = 0x234;
		draw(0.2f, 0.9f, 0.7f, "interior location weather");
		world.interior = world.skylessInterior = false;
		reopen(edits + "[weather]\r\nenablelocationweather=false\r\n");
		draw(0.2f, 0.3f, 0.2f, "location weather switched off by the user");
		world.currentWeather = 0xDD;
		draw(0.4f, 0.2f, 0.2f, "WEATHER000");
		CHECK_MSG(effects.commonData.enbWeather[0] == 0 && effects.currentWeatherID == 0xDD, "Wrong WEATHER000 index.");
		world.currentWeather = 0xAA;
		reopen(edits + "[weather]\r\nenablelocationweather=false\r\nenablemultipleweathers=false\r\n");
		draw(0.2f, 0.3f, 0.2f, "multiple weathers switched off by the user");
		CHECK_MSG(HashTree(root) == before, "The author's files changed.");
		fs::remove(UserOverrides("Climate"));

		RemovePreset("Climate");
		ResetWorld();
	}

	// The earlier suite's TestIniMapping fixture: what the author's ini files may look like.
	void TestIniMapping()
	{
		std::cout << "Ini mapping\n";
		ResetWorld();
		auto& effects = EffectManager::GetSingleton();
		auto& settings = SettingManager::GetSingleton();
		const std::string effect = R"FX(
#include "common.fxh"
#pragma uidefine(bool USE_GRADE < string uiName="Active"; > = false)
string start <
	bool uiGroupBegin=true;
> = "Grade";
string sub <bool UIGroupBegin=true; string UIGroup="Hue";> = ""; float2 Shade <string uiName=" Tone ";> = float2(0, 0);
string endSub <bool UIGroupEnd=true;> = ""; float2 Other <string UIName="Tone";> = float2(0,0);
float2 Root <string UIName="Tone"; bool UITopLevel=true;> = float2(0,0);
Texture2D Extra <string ResourceName="optional.png";>;
string endGroup <bool UIGroupEnd=true;> = "";
bool Toggle <string UIName="Toggle";> = true;
int Mode <string UIName="Mode";> = 2;
float4 ENBParams01;
float4 Zero() : SV_Target { return 0; }
float4 ShadePS() : SV_Target {
#if USE_GRADE
	return float4(ENBParams01.xy, Toggle || Mode != 2 ? 0 : Shade.y + Other.y - Root.y, 1);
#else
	return 0;
#endif
}
technique11 First <string UIName="Off"; string uiDropdownName="Operator"; bool UIDropdownVisible=false;> { PASS(Zero) }
technique11 Second <string uiName="On"; bool uiDefault=true;> { PASS(ShadePS) }
)FX";
		const std::string earlierIni =
			"\xEF\xBB\xBF[GLOBAL] // preset\nUseEffect=\"On\"\n[WEATHER]\nEnableMultipleWeathers=YES\n"
			"[BLOOM]\nAmount=0.1\nIgnoreWeatherSystem=1\nIgnoreWeatherSystemInterior=off\n"
			"[LENS]\nAmount=0.2\n[ADAPTATION]\nForceMinMaxValues=yes\nAdaptationMin=-4\nAdaptationMax=1e7\n";
		const std::string plainIni =
			"[GLOBAL]\nUseEffect=true\n[WEATHER]\nEnableMultipleWeathers=true\n"
			"[BLOOM]\nAmount=0.1\nIgnoreWeatherSystem=1\nIgnoreWeatherSystemInterior=false\n"
			"[LENS]\nAmount=0.2\n[ADAPTATION]\nForceMinMaxValues=true\nAdaptationMin=-4\nAdaptationMax=1e7\n";
		const std::string stageIni = "[enbeffect.fx]\nTECHNIQUE=1.5\nMode=3x\nToggle=nO\nACTIVE=TrUe // define\nGrade \t. Hue\t. ToneY=0.5\nGrade.ToneY=0.8\nToneY=0.9\n";
		const auto scene = Flat(8);
		auto& world = GetWorld();
		const std::map<std::string, std::string> files{ { "common.fxh", CommonFxh }, { "enbeffect.fx.ini", stageIni }, { "wet.ini", "[BLOOM]\nAmount=0.3\n[LENS]\nAmount=0.4\n" } };

		// The fixture as the earlier suite wrote it.
		auto written = files;
		written["enbeffect.fx"] = effect;
		written["_weatherlist.ini"] = "[WEATHER001]\nWeatherIDs=AA\nFileName='wet.ini'\n";
		WritePreset("Mapping", earlierIni, written);
		CHECK(Activate("Mapping"));
		TakeLog();
		CHECK_MSG(settings.GetValue<bool>("UseEffect", "GLOBAL") && settings.GetValue<bool>("EnableMultipleWeathers", "WEATHER"),
			"A UTF-8 preset with legacy switch words did not enable its effect and weather.");
		CHECK(settings.GetIgnoreWeatherSystem("BLOOM") && !settings.GetIgnoreWeatherSystemInterior("BLOOM"));
		CHECK(settings.GetValue<bool>("ForceMinMaxValues", "ADAPTATION"));
		const auto& mixed = effects.enbEffect;
		const auto* enabled = Labelled(effects.enbEffect, "Active");
		CHECK(effects.IsPresetLoaded() && enabled && enabled->isDefine && enabled->boolValue);
		CHECK(mixed.techniqueDropdown.name == "Operator" && !mixed.techniqueDropdown.visible && mixed.selectedTechniqueIndex == 1);
		CHECK(Effect::NormalizeIniKey("Grade  . Hue\t.  ToneY") == "GRADE.HUE.TONEY");
		CHECK(Effect::NormalizeIniKey("Cloud  density") == "CLOUD  DENSITY");

		// One form at a time, on a value the port registers.
		struct Form
		{
			const char* text;
			const char* ini;
			std::function<bool()> asEarlier;
		};
		const auto brightness = [&] { return settings.GetValue<float>("Brightness", "COLORCORRECTION") == 1.25f; };
		const auto dithering = [&] { return settings.GetValue<bool>("EnableDithering", "EFFECT"); };
		const auto filterOff = [&] { return !settings.GetValue<bool>("UseOriginalColorFilter", "EFFECT"); };
		const Form forms[]{
			{ "a byte-order mark before the first section", "\xEF\xBB\xBF[COLORCORRECTION]\nBrightness=1.25\n[GLOBAL]\nUseEffect=true\n", brightness },
			{ "a // comment after a section name", "[COLORCORRECTION] // note\nBrightness=1.25\n[GLOBAL]\nUseEffect=true\n", brightness },
			{ "a // comment after a number", "[COLORCORRECTION]\nBrightness=1.25 // note\n[GLOBAL]\nUseEffect=true\n", brightness },
			{ "a quoted switch", "[EFFECT]\nEnableDithering=\"true\"\n[GLOBAL]\nUseEffect=true\n", dithering },
			{ "yes for a switch", "[EFFECT]\nEnableDithering=yes\n[GLOBAL]\nUseEffect=true\n", dithering },
			{ "on for a switch", "[EFFECT]\nEnableDithering=On\n[GLOBAL]\nUseEffect=true\n", dithering },
			{ "off for a switch", "[EFFECT]\nUseOriginalColorFilter=off\n[GLOBAL]\nUseEffect=true\n", filterOff },
			{ "TRUE for a switch", "[EFFECT]\nEnableDithering=TRUE\n[GLOBAL]\nUseEffect=true\n", dithering },
			{ "no for a switch", "[EFFECT]\nUseOriginalColorFilter=nO\n[GLOBAL]\nUseEffect=true\n", filterOff },
			{ "a tab before a comment on a quoted number", "[COLORCORRECTION]\nBrightness=\"1.25\"\t// note\n[GLOBAL]\nUseEffect=true\n", brightness },
		};
		for (const auto& form : forms) {
			WritePreset("Mapping", form.ini, written);
			CHECK(Activate("Mapping"));
			TakeLog();
			const bool read = form.asEarlier();
			std::cout << "  " << form.text << ": " << (read ? "read as the earlier host read it" : "not read") << '\n';
			CHECK_MSG(read, form.text);
		}

		// Comments apply to the whole value, including a colour or a weather bypass switch.
		WritePreset("Mapping",
			"[GLOBAL]\nUseEffect=on\n[WEATHER]\nEnableMultipleWeathers=yes // enabled\n"
			"[BLOOM]\nIgnoreWeatherSystem=YES\t// outside\nIgnoreWeatherSystemInterior='oFf' // inside\n"
			"[WATER]\nSunLightingMultiplier=0.625 // preferred\nSunLightingMultiplier=0.75\nSunScatteringMultiplier=0.25\n"
			"[ENVIRONMENT]\nFogColorFilterDay=0.25,0.5,0.75 // commas, in a comment\n"
			"[COLORCORRECTION]\nBrightness=1.25//invalid\nGammaCurve=inf // invalid\n"
			"[ADAPTATION]\nAdaptationMin=nan // invalid\nAdaptationMax=25x // invalid\n"
			"[EFFECT]\nEnableDithering=yes//invalid\nUseOriginalColorFilter=nope // invalid\n",
			written);
		CHECK(Activate("Mapping"));
		TakeLog();
		CHECK(settings.IsWeatherSystemEnabled() && settings.GetIgnoreWeatherSystem("BLOOM") && !settings.GetIgnoreWeatherSystemInterior("BLOOM"));
		CHECK(Near(settings.GetValue<float>("SunLightingMultiplier", "WATER"), 0.625f));
		const auto colour = settings.GetValue<ColorTimeOfDayValue>("FogColorFilter", "ENVIRONMENT", true)[ColorTimeOfDayValue::Day];
		CHECK(Near(colour.x, 0.25f) && Near(colour.y, 0.5f) && Near(colour.z, 0.75f));
		CHECK(!settings.HasBaseValue("Brightness", "COLORCORRECTION") && !settings.HasBaseValue("GammaCurve", "COLORCORRECTION"));
		CHECK(!settings.HasBaseValue("AdaptationMin", "ADAPTATION") && !settings.HasBaseValue("AdaptationMax", "ADAPTATION"));
		CHECK(!settings.HasBaseValue("EnableDithering", "EFFECT") && !settings.HasBaseValue("UseOriginalColorFilter", "EFFECT"));

		// The same fixture with the documented annotation spelling and a plain enbseries.ini.
		auto canonical = effect;
		for (const auto& [from, to] : { std::pair{ "uiName", "UIName" }, { "uiGroupBegin", "UIGroupBegin" }, { "uiDropdownName", "UIDropdownName" }, { "uiDefault", "UIDefault" } })
			for (auto at = canonical.find(from); at != std::string::npos; at = canonical.find(from, at))
				canonical.replace(at, std::strlen(from), to);
		written["enbeffect.fx"] = canonical;
		written["_weatherlist.ini"] = "[WEATHER001]\nWeatherIDs=AA\nFileName=wet.ini\n";
		WritePreset("Mapping", plainIni, written);
		CHECK(Activate("Mapping"));
		auto log = TakeLog();
		CHECK_MSG(effects.IsPresetLoaded(), "The mapping fixture did not load.");
		if (!effects.IsPresetLoaded())
			return;
		auto& stage = effects.enbEffect;
		CHECK_MSG(stage.defaultTechniqueIndex == 1 && stage.selectedTechniqueIndex == 1, "TECHNIQUE=1.5 should preserve the marked default.");
		CHECK_MSG(stage.techniqueDropdown.name == "Operator" && !stage.techniqueDropdown.visible, "The selector ignored its name or visibility.");
		CHECK_MSG(std::ranges::any_of(stage.GetWarnings(), [](const std::string& a_warning) { return a_warning.contains("optional.png"); }), "A missing texture was not reported.");
		CHECK_MSG(settings.GetValue<bool>("UseOriginalColorFilter", "EFFECT"), "A missing colour filter switch must preserve the game LUT.");
		CHECK_MSG(settings.GetValue<bool>("ForceMinMaxValues", "ADAPTATION") && settings.GetValue<float>("AdaptationMin", "ADAPTATION") == 0 &&
					  settings.GetValue<float>("AdaptationMax", "ADAPTATION") == 65536,
			"Adaptation limits exceeded the editor range.");
		auto* shade = Control(stage, "Shade");
		auto* other = Control(stage, "Other");
		auto* mode = Control(stage, "Mode");
		auto* toggle = Control(stage, "Toggle");
		CHECK(shade && other && mode && toggle);
		if (!(shade && other && mode && toggle))
			return;
		const auto* root = Control(stage, "Root");
		CHECK(Effect::GetVariableIniKey(*shade) == "Grade.Hue.Tone" && Near(shade->vectorValue[1], .5f));
		CHECK(Effect::GetVariableIniKey(*other) == "Grade.Tone" && Near(other->vectorValue[1], .8f));
		CHECK(root && Effect::GetVariableIniKey(*root) == "Tone" && Near(root->vectorValue[1], .9f));
		CHECK_MSG(mode->intValue == 2, "Mode=3x should keep the integer default.");
		CHECK_MSG(!toggle->boolValue, "Toggle=nO was not read as false.");
		const auto* active = Labelled(stage, "Active");
		CHECK_MSG(active && active->isDefine && active->boolValue && !Logged(log, "Failed to parse value 'TrUe // define'"),
			"T-054 A comment after an INI define changed the compiled or displayed value.");

		// The technique and the define set by the user, so the shader shows the bloom and lens amounts.
		const std::string run = "[enbeffect.fx]\r\ntechnique=2\r\nactive=true\r\n";
		const auto reopen = [&](const std::string& a_overrides) {
			Write(UserOverrides("Mapping"), a_overrides);
			CHECK(Activate("Mapping"));
			TakeLog();
		};
		const auto selection = [&](const char* a_choice, const char* a_value, UINT a_technique, int a_mode) {
			reopen(std::string("[enbeffect.fx]\r\nTECHNIQUE=") + a_choice + "\r\nMode=" + a_value + "\r\n");
			const auto* selected = Control(stage, "Mode");
			CHECK(stage.selectedTechniqueIndex == a_technique && selected && selected->intValue == a_mode);
		};
		selection("0", "-3", 0, -3);
		selection("-12", "+4", 0, 4);
		selection("999", "2147483648", 1, 2);
		selection("1 // first", " 6 // decimal", 0, 6);
		selection("1.5", "3x", 1, 2);
		selection("1e2", "+-3", 1, 2);
		reopen(run);
		world.currentWeather = 0xAA;
		world.previousWeather = 0;
		const auto draw = [&](float a_bloom, float a_lens, const char* a_case) {
			const auto frame = Render(&scene);
			std::cout << "  " << a_case << ": " << Text(First(frame)) << ", expected (" << a_bloom << ", " << a_lens << ")\n";
			CHECK_MSG(Near(First(frame).b, .4f, .002f), "Grouped controls should produce 0.5 + 0.8 - 0.9 in blue.");
			CHECK_MSG(frame.drawn && Near(First(frame).r, a_bloom, 0.002f) && Near(First(frame).g, a_lens, 0.002f), "Bloom and lens did not respect their weather switches.");
		};
		draw(0.1f, 0.4f, "exterior");
		world.interior = true;
		draw(0.3f, 0.2f, "interior");
		reopen(run + "[lens]\r\nignoreweathersysteminterior=false\r\n[bloom]\r\nignoreweathersystem=false\r\n");
		draw(0.3f, 0.4f, "interior with the user's switches");
		world.interior = false;
		world.transition = 0.5f;
		draw(0.2f, 0.3f, "exterior half-way from an unlisted weather");
		reopen(run + "[timeofday]\r\ndaytime=21.5\r\n");
		world.hour = 21.25f;
		BeginFrame(++frameNumber);
		std::cout << "  DayTime 21.5 at 21:15: day " << effects.commonData.timeOfDay1[2] << " + night " << effects.commonData.timeOfDay2[1] << '\n';
		CHECK_MSG(Near(effects.commonData.timeOfDay1[2] + effects.commonData.timeOfDay2[1], 1.0f, 1e-4f), "Custom day and night weights exceeded one.");
		RemovePreset("Mapping");
		ResetWorld();
	}

	struct Probe : ExtendedEffect
	{
		std::string GetName() const override { return "enbeffect.fx"; }
		void Execute() override {}
	};

	// Group recovery for an effect that arrives compiled (ENB Extender): the earlier review fixtures, run on ResolveCompiledGroups directly.
	void TestCompiledGroups()
	{
		std::cout << "Compiled groups\n";
		ResetWorld();
		struct Case
		{
			const char* name;
			const char* controls;
			const char* ini;
			const char* weather;
			const char* overrides;
			std::map<std::string, std::string> keys;
		};
		const auto group = [](const char* a_name, const std::string& a_controls) {
			static int marker = 0;
			++marker;
			return std::format("string begin{0} < bool UIGroupBegin=true; > = \"{1}\";\n{2}string end{0} < bool UIGroupEnd=true; > = \"\";\n", marker, a_name, a_controls);
		};
		const std::string grade = group("Grade", "float3 Tint < string UIName=\"Tint\"; > = 0.5;\nfloat4 Lift < string UIName=\"Lift\"; > = 0.5;\n");
		const std::string scalarVector = group("First", "float LevelS < string UIName=\"Level\"; > = 0.5;\n") + group("Second", "float3 LevelV < string UIName=\"Level\"; > = 0.5;\n");
		const std::string vectorScalar = group("First", "float3 LevelV < string UIName=\"Level\"; > = 0.5;\n") + group("Second", "float LevelS < string UIName=\"Level\"; > = 0.5;\n");
		const std::string twoScalars = group("First", "float LevelS < string UIName=\"Level\"; > = 0.5;\n") + group("Second", "float LevelT < string UIName=\"Level\"; > = 0.5;\n");
		const std::string unique = group("First", "float LevelS < string UIName=\"Level\"; string UniqueName=\"Special\"; > = 0.5;\n") + group("Second", "float LevelT < string UIName=\"Level\"; > = 0.5;\n");
		const std::string weatherTint = group("Grade", "float3 Tint < string UIName=\"Tint\"; string Separation=\"Weather\"; > = 0.5;\n");
		const std::string scope = group("Scope", "float Level < string UIName=\"Intensity\"; string Separation=\"Weather\"; > = 0.5;\n");
		const std::string plainScope = group("Scope", "float Level < string UIName=\"Intensity\"; > = 0.5;\n");
		const std::string bare = group("A", "float a1 < string UIName=\"a1\"; > = 0.5;\nfloat x < string UIName=\"x\"; > = 0.5;\nfloat a2 < string UIName=\"a2\"; > = 0.5;\n");
		const std::vector<Case> cases{
			{ "8-YOnly", grade.c_str(), "Grade.TintY=0.25\ngrade . liftw=0.125\n", "", "", { { "Tint", "Grade.Tint" }, { "Lift", "Grade.Lift" } } },
			{ "8-ScalarThenVector", scalarVector.c_str(), "First.Level=0.2\nSecond.LevelY=0.75\n", "", "", { { "LevelS", "First.Level" }, { "LevelV", "Second.Level" } } },
			{ "8-VectorThenScalar", vectorScalar.c_str(), "First.LevelY=0.75\nSecond.Level=0.2\n", "", "", { { "LevelV", "First.Level" }, { "LevelS", "Second.Level" } } },
			{ "8-TwoScalars", twoScalars.c_str(), "First.Level=0.2\nSecond.Level=0.75\n", "", "", { { "LevelS", "First.Level" }, { "LevelT", "Second.Level" } } },
			{ "8-UniqueName", unique.c_str(), "Special=0.3\nSecond.Level=0.75\n", "", "", { { "LevelS", "Special" }, { "LevelT", "Second.Level" } } },
			{ "8-WeatherOnly", weatherTint.c_str(), "", "Grade.TintY=0.8\n", "", { { "Tint", "Grade.Tint" } } },
			{ "R-c weather file alone", scope.c_str(), "", "Scope.Intensity=2\n", "", { { "Level", "Scope.Intensity" } } },
			{ "R-a ungrouped override ahead of a weather group", scope.c_str(), "", "Scope.Intensity=2\n", "[enbeffect.fx]\r\nintensity=5\r\n", { { "Level", "Intensity" } } },
			{ "R-b ungrouped stage key", scope.c_str(), "Intensity=5\n", "Scope.Intensity=2\n", "", { { "Level", "Intensity" } } },
			{ "R-h ungrouped weather key", scope.c_str(), "", "Intensity=3\nScope.Intensity=2\n", "", { { "Level", "Scope.Intensity" } } },
			{ "FX-013 grouped key in the user's overrides", plainScope.c_str(), "", "", "[enbeffect.fx]\r\nscope.intensity=3\r\n", { { "Level", "Scope.Intensity" } } },
			{ "FX-016 ungrouped key between grouped ones", bare.c_str(), "A.a1=1\nA.a2=2\nx=5\n", "", "", { { "a1", "A.a1" }, { "x", "A.x" }, { "a2", "A.a2" } } },
			{ "R-e grouped key", plainScope.c_str(), "Scope.Intensity=3\n", "", "", { { "Level", "Scope.Intensity" } } },
		};
		const std::string plain = std::string(CommonFxh) + "float4 P() : SV_Target { return 0.5; }\ntechnique11 Draw { PASS(P) }\n";
		const char* tail =
			"float4 V(uint i : SV_VertexID) : SV_Position { return 0; }\nfloat4 P() : SV_Target { return 0; }\n"
			"technique11 Draw { pass p { SetVertexShader(CompileShader(vs_5_0, V())); SetPixelShader(CompileShader(ps_5_0, P())); } }\n";
		for (const auto& test : cases) {
			WritePreset("Groups", "[GLOBAL]\nUseEffect=true\n[WEATHER]\nEnableMultipleWeathers=true\n",
				{ { "common.fxh", CommonFxh }, { "enbeffect.fx", plain }, { "enbeffect.fx.ini", std::string("[ENBEFFECT.FX]\n") + test.ini },
					{ "_weatherlist.ini", "[WEATHER003]\nFileName=shared.ini\nWeatherIDs=A3\n[WEATHER004]\nFileName=shared.ini\nWeatherIDs=A4\n" },
					{ "shared.ini", std::string("[ENBEFFECT.FX]\n") + test.weather } });
			if (*test.overrides)
				Write(UserOverrides("Groups"), test.overrides);
			CHECK(Activate("Groups"));
			TakeLog();
			const std::string source = std::string(test.controls) + tail;
			winrt::com_ptr<ID3DBlob> code, messages;
			const auto compiled = D3DCompile(source.data(), source.size(), test.name, nullptr, nullptr, nullptr, "fx_5_0", 0, 0, code.put(), messages.put());
			CHECK_MSG(SUCCEEDED(compiled), "A group fixture did not compile.");
			if (FAILED(compiled)) {
				std::cout << "  " << test.name << ": " << (messages ? static_cast<const char*>(messages->GetBufferPointer()) : "") << '\n';
				continue;
			}
			Probe probe;
			winrt::check_hresult(D3DX11CreateEffectFromMemory(code->GetBufferPointer(), code->GetBufferSize(), 0, GetWorld().device.get(), probe.effect.put()));
			probe.LoadUIVariables();
			ENBExtender::ResolveCompiledGroups(probe, PresetRoot("Groups") / "enbseries" / "enbeffect.fx.ini");
			std::string got;
			bool matches = true;
			for (const auto& control : probe.uiVariables) {
				if (control.isLabel)
					continue;
				const auto key = Effect::GetVariableIniKey(control);
				got += control.name + " -> " + key + "; ";
				const auto expected = test.keys.find(control.name);
				matches &= expected != test.keys.end() && expected->second == key;
			}
			std::cout << "  " << test.name << ": " << got << (matches ? "" : "WRONG") << '\n';
			if (!matches)
				cs::tests::Fail(std::string("Compiled groups: ") + test.name, __LINE__);
		}
		RemovePreset("Groups");
		ResetWorld();
	}

	// PresetIni against the profile function it replaces: every key of every section must read the same.
	std::size_t CompareIni(const fs::path& a_file)
	{
		const PresetIni ini(a_file);
		std::size_t keys = 0;
		for (const auto& section : ini.GetSectionNames()) {
			for (const auto& [key, value] : ini.GetEntries(section)) {
				std::vector<char> expected(65536);
				GetPrivateProfileStringA(section.c_str(), key.c_str(), "<missing>", expected.data(), static_cast<DWORD>(expected.size()), a_file.string().c_str());
				const auto* found = ini.Find(section, key);
				if (!found || *found != expected.data()) {
					std::cout << "  " << a_file.filename().string() << " [" << section << "] " << key << ": '" << (found ? *found : "<missing>") << "', expected '" << expected.data() << "'\n";
					FAIL("PresetIni reads another value than the Windows profile functions.");
				}
				++keys;
			}
		}
		return keys;
	}

	void TestIniReader(const fs::path& a_reactor)
	{
		std::cout << "Ini reader\n";
		const auto file = gameRoot / "reader.ini";
		std::string text =
			"outside=1\r\n[Plain]\r\nA=1\r\n  B  =  two words  \r\nC=\"quoted \"\r\nD='single'\r\nE=\r\nF=\"\"\r\nG=1 ; note\r\n;H=1\r\na=2\r\nI=a=b\r\nJ=\"half\r\nK\r\nL=\\path\t\r\n"
			"#M=1\r\n//N=1\r\nCaf\xE9=\xE9t\xE9\r\n[ Spaced ]\r\nA=3\r\n[Tail] ; note\r\nA=4\r\n[PLAIN]\r\nA=5\r\nZ=6\r\n[Open\r\nA=7\r\n[]\r\nA=8\r\n[Long]\r\n";
		for (int i = 0; i < 9000; ++i)
			text += std::format("Key{}=value{}\r\n", i, i);
		text += "[Last]\nA=9";
		Write(file, text);
		auto keys = CompareIni(file);
		const PresetIni ini(file);
		std::cout << "  fixture: " << ini.GetSectionNames().size() << " sections, " << keys << " keys\n";
		CHECK_MSG(ini.GetEntries("Long").size() == 9000 && ini.Find("Last", "A") && *ini.Find("Last", "A") == "9", "A long section was cut.");
		CHECK_MSG(ini.Find("plain", "a") && *ini.Find("plain", "a") == "1", "The first of two equal keys or sections did not win.");
		CHECK_MSG(!ini.Find("Plain", "Z") && ini.Find("Plain", "E") && ini.Find("Plain", "E")->empty() && !ini.Find("Plain", "absent"), "A missing and an empty key were confused.");
		for (const auto* section : { "Plain", "Spaced", " Spaced ", "Tail", "Open", "Absent" }) {
			for (const auto* key : { "A", "B", " B ", "C", "D", "E", "F", "G", "H", ";H", "I", "J", "K", "L", "#M", "//N", "Z", "Absent" }) {
				char expected[256];
				GetPrivateProfileStringA(section, key, "<missing>", expected, sizeof(expected), file.string().c_str());
				const auto* found = ini.Find(section, key);
				if ((found ? *found : "<missing>") != std::string(expected))
					std::cout << "  [" << section << "] " << key << ": '" << (found ? *found : "<missing>") << "', the profile function gives '" << expected << "'\n";
				CHECK((found ? *found : "<missing>") == std::string(expected));
			}
		}
		for (const auto* key : { "A", "B", "E", "G", "K", "Absent" }) {
			const auto expected = GetPrivateProfileIntA("Plain", key, 7, file.string().c_str());
			const auto found = PresetManager::GetSingleton().GetOverrides().ReadInt("Plain", key, 7, ini);
			if (found != expected)
				std::cout << "  [Plain] " << key << " as a number: " << found << ", the profile function gives " << expected << '\n';
			CHECK(found == expected);
		}
		fs::remove(file);
		CHECK(PresetIni(file).GetSectionNames().empty());

		const auto bomPath = gameRoot / "reader-bom.ini";
		Write(bomPath,
			"\xEF\xBB\xBF[First] // note\r\n ;Comment=1\r\nA='one'\r\na=two\r\nEmpty=\r\nPath=Weathers//Cloudy.ini\r\n"
			"[Second]\r\nB=3\r\n[FIRST]\r\nC=4\r\n");
		const PresetIni bomReader(bomPath);
		const auto& names = bomReader.GetSectionNames();
		CHECK(names.size() == 2 && names[0] == "First" && names[1] == "Second");
		CHECK(bomReader.Find("first", "A") && *bomReader.Find("first", "A") == "one");
		CHECK(bomReader.Find("First", "Empty") && bomReader.Find("First", "Empty")->empty());
		CHECK(bomReader.Find("First", "Path") && *bomReader.Find("First", "Path") == "Weathers//Cloudy.ini");
		CHECK(!bomReader.Find("First", ";Comment") && !bomReader.Find("First", "C"));
		CHECK(bomReader.Find("Second", "B") && *bomReader.Find("Second", "B") == "3");
		fs::remove(bomPath);

		if (a_reactor.empty())
			return;
		keys = 0;
		std::size_t files = 0;
		for (const auto& entry : fs::recursive_directory_iterator(a_reactor)) {
			if (entry.path().extension() == ".ini") {
				keys += CompareIni(entry.path());
				++files;
			}
		}
		std::cout << "  REACTOR: " << files << " files, " << keys << " keys\n";
	}

	const std::string ConstantEffect = std::string(CommonFxh) + "float Level <string UIName=\"Level\";> = 0.5;\nfloat4 P() : SV_Target { return Level; }\ntechnique11 Draw { PASS(P) }\n";

	void TestRootEffects()
	{
		ResetWorld();
		auto& effects = EffectManager::GetSingleton();
		const auto scene = Flat(8);
		const auto root = PresetRoot("RootFX");
		const auto series = root / "enbseries";
		const std::string ini = "[GLOBAL]\nUseEffect=true\n[WEATHER]\nEnableMultipleWeathers=true\n";
		WritePreset("RootFX", ini, { { "enbeffect.fx.ini", "[ENBEFFECT.FX]\nLevel=0.25\n" }, { "_weatherlist.ini", "[WEATHER001]\nFileName=wet.ini\nWeatherIDs=A1\n" }, { "wet.ini", "[ENBEFFECT.FX]\nWet=0.75\n" } });
		std::string reason;
		CHECK(!PresetManager::ValidateLibraryPreset(root, reason));

		Write(root / "enbeffect.fx.ini", "[ENBEFFECT.FX]\nLevel=0.875\n");
		Write(root.parent_path() / "outside.fxh", "#error Outside the preset\n");
		Write(root / "SweetFX/Shaders/Grade.h", "#include \"Values.h\"\n");
		Write(root / "SweetFX/Shaders/Values.h", "#pragma uidefine(float LEVEL <string UIName=\"Level\";> = 0.125)\n");
		std::uint8_t texel[]{ 128, 0, 0, 255 };
		const DirectX::Image image{ 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, 4, 4, texel };
		CHECK_HR(DirectX::SaveToDDSFile(image, DirectX::DDS_FLAGS_NONE, (root / "SweetFX/level.dds").c_str()));
		const std::string effect = std::string(CommonFxh) + R"FX(
#pragma exists("SweetFX/level.dds", HAS_LEVEL)
#pragma exists("../outside.fxh", OUTSIDE)
#if !HAS_LEVEL || OUTSIDE
#error Incorrect preset directory
#endif
#include "../outside.fxh"
#include "SweetFX/Shaders/Grade.h"
Texture2D Lookup <string ResourceName="SweetFX/level.dds";>;
float Wet <string UIName="Wet"; string Separation="Weather";> = 0.125;
float4 P() : SV_Target { return float4(LEVEL, Wet, Lookup.Load(int3(0,0,0)).r, 1); }
technique11 Draw { PASS(P) }
)FX";
		Write(root / "enbeffect.fx", effect);
		CHECK(Activate("RootFX"));
		PrintLog("  load: ");
		GetWorld().currentWeather = GetWorld().previousWeather = 0xA1;
		const auto pixel = First(Render(&scene));
		CHECK_MSG(Near(pixel.r, 0.25f) && Near(pixel.g, 0.75f) && Near(pixel.b, 128 / 255.0f),
			"Root FX did not read the nested stage settings, weather and shader-relative texture.");
		CHECK(PresetManager::ResolveAssetPath(root, "../outside.fxh").empty());
		CHECK(PresetManager::ResolveAssetPath(root, root / "SweetFX/level.dds").empty());

		// A nested primary selects the entire nested set, even when a loose optional stage is present.
		Write(root / "enbeffectpostpass.fx", "#error Wrong shader directory\n");
		Write(series / "enbeffect.fx", ConstantEffect);
		CHECK(Activate("RootFX"));
		CHECK_MSG(!effects.enbEffectPostPass.IsFilePresent() && Near(First(Render(&scene)).r, 0.25f) &&
					  effects.enbEffect.GetFilePath() == series / "enbeffect.fx",
			"Nested and root FX were mixed.");
		Write(series / "enbeffect.fx", "#error No fallback to the loose shader\n");
		const auto nestedShader = effects.enbEffect.effect;
		CHECK(!Activate("RootFX") && effects.IsPresetLoaded() && effects.enbEffect.effect == nestedShader);
		CHECK_MSG(Near(First(Render(&scene)).r, 0.25f), "A failed reload selected the loose shader.");
		TakeLog();
		fs::remove(root.parent_path() / "outside.fxh");
		RemovePreset("RootFX");

		WritePreset("", ini, { { "enbeffect.fx.ini", "[ENBEFFECT.FX]\nLevel=0.625\n" } });
		Write(PresetRoot("") / "enbeffect.fx", ConstantEffect);
		CHECK(Activate("") && Near(First(Render(&scene)).r, 0.625f));
		fs::remove(PresetRoot("") / "enbeffect.fx");
		RemovePreset("");
		ResetWorld();
	}

	void TestUnifiedPresets()
	{
		ResetWorld();
		auto& presets = PresetManager::GetSingleton();
		auto& effects = EffectManager::GetSingleton();
		const auto scene = Flat(8);
		const std::string ini = "[GLOBAL]\nUseEffect=true\n";
		const auto packs = presetLibrary.parent_path().parent_path() / "Presets";
		const auto pack = packs / "Bundle";
		const auto payload = [&](const fs::path& root, std::string_view level, bool loose = false) {
			Write(root / "enbseries.ini", ini);
			Write((loose ? root : root / "enbseries") / "enbeffect.fx", ConstantEffect);
			Write(root / "enbseries" / "enbeffect.fx.ini", std::format("[ENBEFFECT.FX]\nLevel={}\n", level));
		};

		// Both libraries can contain the same folder name. A pack needs no manifest for a classic ENB layout.
		WritePreset("Twin", ini, { { "enbeffect.fx", ConstantEffect }, { "enbeffect.fx.ini", "[ENBEFFECT.FX]\nLevel=0.125\n" } });
		payload(packs / "Twin", "0.25");
		payload(pack, "0.375");
		payload(pack / "effects11", "0.5");
		payload(pack / "Custom" / "Loose", "0.625", true);
		Write(pack / "preset.json", R"({"name":"Older name","effects11":{"path":false},"sceneControl":{"CloudShadows":true,"ImageBasedLighting":true}})");
		Write(pack / "Bundle.json", R"({"name":"Selected backend","effects11":{"path":"Custom/Loose"},"sceneControl":{"CloudShadows":true,"ImageBasedLighting":"true","PhysicalSky":true}})");
		payload(packs / "Disabled", "0.75");
		Write(packs / "Disabled" / "preset.json", R"({"backends":{"effects11":false}})");
		Write(packs / "Other" / "Other.json", R"({"name":"Other","backends":{"effects11":true}})");
		Write(packs / "Other" / "enbseries.ini", ini);
		Write(packs / "Outside" / "preset.json", R"({"effects11":{"path":"../Twin"}})");
		Write(packs / "Absolute" / "preset.json", nlohmann::json{ { "effects11", { { "path", Util::PathHelpers::ToUtf8(packs / "Twin") } } } }.dump());
		Write(packs / "Broken" / "preset.json", R"({"effects11":{"path":"Missing"}})");

		const auto before = HashTree(packs);
		const auto libraryBefore = HashTree(PresetRoot("Twin"));
		presets.DiscoverPresets();
		const auto& found = presets.GetPresets();
		const auto find = [&](std::string_view id) { return std::ranges::find(found, id, &PresetManager::PresetInfo::id); };
		const auto library = find("Twin");
		const auto unified = find("pack:Twin");
		const auto bundle = find("pack:Bundle");
		CHECK(library != found.end() && !library->isUnifiedPack && library->valid);
		CHECK(unified != found.end() && unified->isUnifiedPack && unified->valid && unified->displayName != "Twin");
		CHECK(bundle != found.end() && bundle->displayName == "Selected backend" && find("Bundle") == found.end());
		CHECK(find("pack:Disabled") == found.end() && find("pack:Other") == found.end());
		CHECK(find("pack:Outside") == found.end() && find("pack:Absolute") == found.end() && find("pack:Broken") == found.end());

		const auto expect = [&](const std::string& id, float expected) {
			CHECK(presets.GetActivePresetId() == id && effects.IsPresetLoaded());
			const auto frame = Render(&scene);
			CHECK_MSG(frame.drawn && Near(First(frame).r, expected), "The selected preset did not supply the rendered level.");
		};
		const auto edit = [&](float value) {
			auto* level = Control(effects.enbEffect, "Level");
			CHECK(level != nullptr);
			if (level) {
				level->floatValue = value;
				effects.enbEffect.UpdateUIVariables();
			}
		};
		CHECK(Activate("Twin"));
		expect("Twin", 0.125f);
		edit(0.75f);
		CHECK(presets.SwitchPreset("pack:Twin"));
		expect("pack:Twin", 0.25f);
		edit(0.875f);
		CHECK(presets.SwitchPreset("Twin"));
		expect("Twin", 0.75f);
		CHECK(presets.SwitchPreset("pack:Twin"));
		expect("pack:Twin", 0.875f);
		const auto overrideRoot = UserOverrides("Twin").parent_path().parent_path();
		CHECK(ReadFile(UserOverrides("Twin")).contains("level=0.75"));
		CHECK(ReadFile(overrideRoot / "Presets" / "Twin.ini").contains("level=0.875"));
		CHECK(presets.SwitchPreset("pack:Bundle"));
		expect("pack:Bundle", 0.625f);
		CHECK(presets.GetOverridesFolder() == overrideRoot / "Presets" / "Bundle");
		CHECK(E11Handoff::IsE11SettingHandedOff("CLOUDSHADOWS") && E11Handoff::IsE11SettingHandedOff("EFFECT", "EnableCloudShadows"));
		const auto* cloudToggle = SettingManager::GetSingleton().GetSettingInfo("EnableCloudShadows", "EFFECT");
		CHECK(cloudToggle && !Effects11UI::GetSettingAccess(*cloudToggle).editable);
		CHECK(!E11Handoff::IsE11SettingHandedOff("IMAGEBASEDLIGHTING") && E11Handoff::ToManifest().size() == 1);
		CHECK(!presets.SwitchPreset("pack:Outside") && !presets.SwitchPreset("pack:Disabled"));
		expect("pack:Bundle", 0.625f);
		CHECK(HashTree(packs) == before && HashTree(PresetRoot("Twin")) == libraryBefore);

		// A scene-only edit is visible without recompiling the active shader or losing the user's unsaved value.
		const auto original = effects.enbEffect.effect;
		edit(0.6875f);
		Write(pack / "Bundle.json", R"({"effects11":{"path":"Custom/Loose"},"sceneControl":{"ImageBasedLighting":true,"CloudShadows":false}})");
		CHECK(!presets.Rescan() && presets.GetSwitchError().empty() && effects.enbEffect.effect == original);
		CHECK(!E11Handoff::IsE11SettingHandedOff("CLOUDSHADOWS") && E11Handoff::IsE11SettingHandedOff("EFFECT", "EnableImageBasedLighting"));
		CHECK(!fs::exists(overrideRoot / "Presets" / "Bundle.ini"));
		expect("pack:Bundle", 0.6875f);
		edit(0.625f);

		// Missing or unsafe manifest paths fall back only to a valid payload inside the same pack.
		Write(pack / "Bundle.json", R"({"effects11":{"path":"Missing"},"sceneControl":{"CloudShadows":true}})");
		const auto standard = pack / "effects11" / "enbseries" / "enbeffect.fx";
		Write(standard, "#error Bad replacement shader\n");
		CHECK(!presets.Rescan() && !presets.GetSwitchError().empty());
		expect("pack:Bundle", 0.625f);
		CHECK(presets.GetActivePresetRoot() == pack / "Custom" / "Loose");
		CHECK(!E11Handoff::IsE11SettingHandedOff("CLOUDSHADOWS") && E11Handoff::IsE11SettingHandedOff("IMAGEBASEDLIGHTING"));
		Write(standard, ConstantEffect);
		CHECK(presets.Rescan());
		expect("pack:Bundle", 0.5f);
		CHECK(E11Handoff::IsE11SettingHandedOff("CLOUDSHADOWS") && !E11Handoff::IsE11SettingHandedOff("IMAGEBASEDLIGHTING"));
		Write(pack / "Bundle.json", R"({"effects11":{"path":"../Twin"}})");
		fs::remove(standard);
		CHECK(presets.Rescan());
		expect("pack:Bundle", 0.375f);
		CHECK(E11Handoff::ToManifest().empty());
		fs::remove(pack / "Bundle.json");
		WritePreset("", ini, { { "enbeffect.fx", ConstantEffect } });
		CHECK(!presets.Rescan() && E11Handoff::ToManifest().size() == 2);
		const auto legacy = find("pack:Bundle");
		CHECK(legacy != found.end() && legacy->displayName == "Older name");

		CHECK(presets.SwitchPreset("") && E11Handoff::ToManifest().empty());
		expect("", 0.5f);
		CHECK(presets.SwitchPreset("pack:Bundle") && E11Handoff::ToManifest().size() == 2);
		CHECK(presets.SwitchPreset("Twin") && E11Handoff::ToManifest().empty());
		RemovePreset("");
		fs::remove_all(packs);
		fs::remove(overrideRoot / "Presets" / "Twin.ini");
		fs::remove(UserOverrides("Twin"));
		RemovePreset("Twin");
		TakeLog();
		ResetWorld();
	}

	void TestSceneControl()
	{
		ResetWorld();
		constexpr auto clouds = E11Handoff::Feature::CloudShadows;
		constexpr auto ibl = E11Handoff::Feature::IBL;
		auto& presets = PresetManager::GetSingleton();
		auto& effects = EffectManager::GetSingleton();
		auto& overrides = presets.GetOverrides();
		const auto scene = Flat(8);
		const auto packs = presetLibrary.parent_path().parent_path() / "Presets";
		const auto owner = packs / "Owner";
		const auto user = UserOverrides("Owner").parent_path().parent_path() / "Presets";
		const auto file = user / "Owner.ini";
		for (const auto& root : { owner, packs / "Peer" }) {
			Write(root / "enbseries.ini", "[GLOBAL]\nUseEffect=true\n");
			Write(root / "enbseries" / "enbeffect.fx", ConstantEffect);
			Write(root / "preset.json", R"({"name":"Shared","sceneControl":{"CloudShadows":true,"ImageBasedLighting":false}})");
		}
		const auto originals = HashTree(packs);
		Write(file, "[ENBEFFECT.FX]\nLevel=0.375\n[SceneControl]\nCloudShadows=unknown\n");
		CHECK(Activate("pack:Owner") && presets.IsUnifiedPackActive());
		CHECK(E11Handoff::IsHandedOff(clouds) && !overrides.GetSceneControl(clouds).has_value());
		CHECK(!E11Handoff::IsHandedOff(ibl) && !presets.SetSceneControl(E11Handoff::Feature::Count, true));
		CHECK(Near(First(Render(&scene)).r, 0.375f));

		// Both directions persist immediately, without saving the live slider or replacing the compiled effect.
		const auto original = effects.enbEffect.effect;
		auto* level = Control(effects.enbEffect, "Level");
		CHECK(level != nullptr);
		if (level) {
			level->floatValue = 0.75f;
			effects.enbEffect.UpdateUIVariables();
		}
		CHECK(presets.SetSceneControl(clouds, false) && presets.SetSceneControl(ibl, true));
		CHECK(!E11Handoff::IsE11SettingHandedOff("CLOUDSHADOWS") && E11Handoff::IsE11SettingHandedOff("EFFECT", "EnableImageBasedLighting"));
		CHECK(overrides.GetSceneControl(clouds) == false && overrides.GetSceneControl(ibl) == true);
		CHECK(effects.enbEffect.effect == original && Near(First(Render(&scene)).r, 0.75f));
		const auto saved = ReadFile(file);
		CHECK(saved.contains("cloudshadows=false") && saved.contains("imagebasedlighting=true") && saved.contains("level=0.375"));
		CHECK(HashTree(packs) == originals);

		// A locked destination rejects the atomic replacement. Neither the live flag nor a later save may leak the rejected choice.
		const auto locked = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
		CHECK(locked != INVALID_HANDLE_VALUE);
		if (locked != INVALID_HANDLE_VALUE) {
			const REX::TScopeExit close{ [&] { CloseHandle(locked); } };
			CHECK(!presets.SetSceneControl(clouds, true) && presets.HasSceneControlError(clouds));
			CHECK(!E11Handoff::IsHandedOff(clouds) && overrides.GetSceneControl(clouds) == false);
		}
		CHECK(overrides.Save(file, {}) && ReadFile(file) == saved);
		CHECK(presets.SetActivePreset("pack:Peer") && !presets.IsUnifiedPackActive() && !presets.SetSceneControl(ibl, false));
		CHECK(presets.SetActivePreset("pack:Owner") && presets.SwitchPreset("pack:Peer", false));
		CHECK(E11Handoff::IsHandedOff(clouds) && !E11Handoff::IsHandedOff(ibl) && !fs::exists(user / "Peer.ini"));
		CHECK(presets.SwitchPreset("pack:Owner", false) && !presets.HasSceneControlError(clouds));
		CHECK(!E11Handoff::IsHandedOff(clouds) && E11Handoff::IsHandedOff(ibl) && Near(First(Render(&scene)).r, 0.375f));

		// Only the reset feature should track subsequent manifest edits.
		CHECK(presets.SetSceneControl(clouds, std::nullopt) && E11Handoff::IsHandedOff(clouds));
		CHECK(!ReadFile(file).contains("cloudshadows="));
		Write(owner / "preset.json", R"({"sceneControl":{"CloudShadows":false,"ImageBasedLighting":false}})");
		CHECK(!presets.Rescan() && presets.GetSwitchError().empty());
		CHECK(!E11Handoff::IsHandedOff(clouds) && E11Handoff::IsHandedOff(ibl));
		CHECK(presets.SetSceneControl(ibl, std::nullopt) && E11Handoff::ToManifest().empty());
		CHECK(!ReadFile(file).contains("[scenecontrol]"));

		// A changed user file must be reloaded before writing, and the next normal save must preserve the choices.
		const std::string edited = "[SceneControl]\nCloudShadows=TRUE\n[ENBEFFECT.FX]\nLevel=0.25\n";
		Write(file, edited);
		CHECK(!presets.SetSceneControl(ibl, true) && ReadFile(file) == edited && E11Handoff::ToManifest().empty());
		const auto shader = owner / "enbseries" / "enbeffect.fx";
		Write(shader, "#error Broken scene replacement\n");
		CHECK(!presets.ReloadActive() && E11Handoff::ToManifest().empty() && presets.IsUnifiedPackActive());
		CHECK(!overrides.GetSceneControl(clouds).has_value() && Near(First(Render(&scene)).r, 0.375f));
		Write(shader, ConstantEffect);
		CHECK(presets.ReloadActive() && E11Handoff::IsHandedOff(clouds) && Near(First(Render(&scene)).r, 0.25f));
		CHECK(presets.SetSceneControl(ibl, true) && Overlays::Manager::GetSingleton().SavePreset());
		CHECK(presets.ReloadActive() && E11Handoff::ToManifest().size() == 2);
		WritePreset("Owner", "[GLOBAL]\nUseEffect=true\n", { { "enbeffect.fx", ConstantEffect } });
		WritePreset("", "[GLOBAL]\nUseEffect=true\n", { { "enbeffect.fx", ConstantEffect } });
		CHECK(Activate("Owner") && !presets.IsUnifiedPackActive() && E11Handoff::ToManifest().empty());
		CHECK(!presets.SetSceneControl(clouds, true) && !fs::exists(UserOverrides("Owner")));
		CHECK(presets.SwitchPreset("", false) && !presets.SetSceneControl(ibl, true) && !fs::exists(UserOverrides("")));
		fs::remove_all(packs);
		fs::remove(file);
		RemovePreset("Owner");
		RemovePreset("");
		TakeLog();
		ResetWorld();
	}

	void TestPackRescan()
	{
		ResetWorld();
		auto& presets = PresetManager::GetSingleton();
		auto& effects = EffectManager::GetSingleton();
		const auto scene = Flat(8);
		const auto packs = presetLibrary.parent_path().parent_path() / "Presets";
		const auto source = packs / "Current";
		const auto broken = packs / "A";
		const auto other = packs / "B";
		const auto writePack = [](const fs::path& folder, const std::string& shader) {
			Write(folder / "enbseries.ini", "[GLOBAL]\nUseEffect=true\n");
			Write(folder / "enbseries" / "enbeffect.fx", shader);
		};

		// Hide only the WARP fixture's standalone copies so no stock preset can mask a broken fallback.
		const auto parked = presetLibrary.parent_path() / "_Standalone";
		fs::rename(presetLibrary, parked);
		const REX::TScopeExit restore{ [&] {
			std::error_code ec;
			fs::remove(presetLibrary, ec);
			fs::rename(parked, presetLibrary, ec);
			CHECK(!ec);
		} };
		writePack(source, ConstantEffect);
		Write(source / "Current.json", R"({"sceneControl":{"CloudShadows":true}})");
		writePack(broken, "#error Broken fallback\n");
		Write(broken / "A.json", R"({"sceneControl":{"ImageBasedLighting":true}})");
		CHECK(Activate("pack:Current"));
		const auto original = effects.enbEffect.effect;
		auto* level = Control(effects.enbEffect, "Level");
		CHECK(level != nullptr);
		if (level) {
			level->floatValue = 0.75f;
			effects.enbEffect.UpdateUIVariables();
		}
		auto saved = presets.GetOverridesFolder();
		saved += ".ini";
		fs::remove_all(source);
		CHECK(!presets.Rescan() && presets.GetSwitchError().contains("Broken fallback"));
		CHECK(presets.GetActivePresetId() == "pack:Current" && effects.IsPresetLoaded() && effects.enbEffect.effect == original);
		CHECK(E11Handoff::IsE11SettingHandedOff("CLOUDSHADOWS") && !E11Handoff::IsE11SettingHandedOff("IMAGEBASEDLIGHTING"));
		CHECK(Near(First(Render(&scene)).r, 0.75f) && ReadFile(saved).contains("level=0.75"));

		// The first replacement still cannot compile. B must be tried before Legacy.
		writePack(other, ConstantEffect);
		Write(other / "enbseries" / "enbeffect.fx.ini", "[ENBEFFECT.FX]\nLevel=0.25\n");
		Write(other / "B.json", R"({"sceneControl":{"ImageBasedLighting":true}})");
		WritePreset("", "[GLOBAL]\nUseEffect=true\n", { { "enbeffect.fx", ConstantEffect } });
		CHECK(presets.Rescan() && presets.GetActivePresetId() == "pack:B" && presets.GetSwitchError().empty());
		CHECK(!E11Handoff::IsE11SettingHandedOff("CLOUDSHADOWS") && E11Handoff::IsE11SettingHandedOff("IMAGEBASEDLIGHTING"));
		CHECK(Near(First(Render(&scene)).r, 0.25f));
		Write(other / "B.json", R"({"backends":{"effects11":false}})");
		CHECK(presets.Rescan() && presets.IsLegacyActive() && E11Handoff::ToManifest().empty());
		CHECK(Near(First(Render(&scene)).r, 0.5f));
		fs::remove_all(broken);
		fs::remove_all(other);
		fs::remove(saved);
		RemovePreset("");
		TakeLog();
		ResetWorld();
	}

	void TestPackPaths()
	{
		ResetWorld();
		auto& presets = PresetManager::GetSingleton();
		auto& effects = EffectManager::GetSingleton();
		const auto scene = Flat(8);
		const auto packs = presetLibrary.parent_path().parent_path() / "Presets";
		const auto pack = packs / "Guard";
		const auto root = pack / "effects11";
		const auto series = root / "enbseries";
		const auto outside = packs / "_External";
		const std::string ini = "[GLOBAL]\nUseEffect=true\n";
		Write(outside / "enbseries.ini", ini);
		Write(outside / "enbseries" / "enbeffect.fx", ConstantEffect);
		Write(outside / "enbseries" / "enbeffect.fx.ini", "[ENBEFFECT.FX]\nLevel=0.875\n");
		Write(outside / "Wet.ini", "[BLOOM]\nAmountDay=0.125\n");
		const auto before = HashTree(outside);
		Write(pack / "Guard.json", R"({"sceneControl":{"CloudShadows":true}})");
		Write(root / "enbseries.ini", ini);
		Write(series / "enbeffect.fx", ConstantEffect);
		Write(series / "enbeffect.fx.ini", "[ENBEFFECT.FX]\nLevel=0.25\n");
		CHECK(Activate("pack:Guard"));
		const auto original = effects.enbEffect.effect;
		const auto reject = [&] {
			CHECK(!presets.ReloadActive() && presets.GetSwitchError().contains("outside its pack"));
			CHECK(presets.GetActivePresetId() == "pack:Guard" && effects.enbEffect.effect == original);
			CHECK(E11Handoff::IsE11SettingHandedOff("CLOUDSHADOWS") && Near(First(Render(&scene)).r, 0.25f));
		};

		// A changed weather list is checked before it can redirect either the settings or FX weather readers.
		Write(series / "_weatherlist.ini", "[WEATHER001]\nFileName=../../../_External/enbseries.ini\nWeatherIDs=AA\n");
		reject();
		Write(series / "_weatherlist.ini", "[WEATHER001]\nFileName=Weathers/Wet.ini\nWeatherIDs=AA\n");

		// Some Windows accounts cannot create symbolic links. Report that separately from the traversal check.
		const auto supported = [](const std::error_code& ec) {
			if (!ec)
				return true;
			std::cout << "  symbolic link check skipped: " << ec.message() << '\n';
			CHECK(ec.value() == ERROR_PRIVILEGE_NOT_HELD || ec.value() == ERROR_ACCESS_DENIED || ec.value() == ERROR_NOT_SUPPORTED);
			return false;
		};
		std::error_code ec;
		unsigned checked = 0;
		for (const auto& path : { root / "enbseries.ini", series / "enbeffect.fx", series / "enbbloom.fx", series / "enbeffect.fx.ini",
				 series / "_weatherlist.ini", series / "_locationweather.ini", series / "Weathers" / "Wet.ini",
				 series / "enbpresetoverlays.ini", series / "enbpresetoverlays" / "Wet.ini" }) {
			fs::create_directories(path.parent_path());
			const bool present = fs::exists(path);
			if (present)
				fs::rename(path, pack / "Local");
			fs::create_symlink(outside / "enbseries.ini", path, ec);
			if (!ec) {
				reject();
				++checked;
				fs::remove(path);
			}
			if (present)
				fs::rename(pack / "Local", path);
			if (!supported(ec))
				break;
		}

		// Replacing the backend itself must not replace the root used by the path checks.
		fs::rename(root, pack / "Local");
		fs::create_directory_symlink(outside, root, ec);
		if (supported(ec)) {
			reject();
			++checked;
			fs::remove(root);
		}
		fs::rename(pack / "Local", root);
		std::cout << "  checked " << checked << " symbolic links changed after discovery\n";

		// NTFS directory junctions need no symbolic link privilege. Both ends are disposable WARP fixtures.
		// FSCTL_SET_REPARSE_POINT takes byte offsets into the two UTF-16 names after its mount point header.
		struct MountPoint
		{
			DWORD tag = IO_REPARSE_TAG_MOUNT_POINT;
			WORD length = 0, reserved = 0;
			WORD targetOffset = 0, targetLength = 0, displayOffset = 0, displayLength = 0;
			wchar_t names[MAX_PATH * 2 + 6]{};
		} point;
		static_assert(offsetof(MountPoint, names) == 16);
		const auto target = L"\\??\\" + outside.native();
		const auto names = target + L'\0' + outside.native() + L'\0';
		if (names.size() > std::size(point.names)) {
			FAIL("The WARP junction path is too long.");
			return;
		}
		std::ranges::copy(names, point.names);
		point.targetLength = static_cast<WORD>(target.size() * sizeof(wchar_t));
		point.displayOffset = static_cast<WORD>(point.targetLength + sizeof(wchar_t));
		point.displayLength = static_cast<WORD>(outside.native().size() * sizeof(wchar_t));
		point.length = static_cast<WORD>(8 + names.size() * sizeof(wchar_t));
		unsigned junctions = 0;
		for (const auto& folder : { series / "Weathers", series / "enbpresetoverlays", series, root }) {
			fs::create_directories(folder);
			fs::rename(folder, pack / "Local");
			fs::create_directory(folder);
			const REX::TScopeExit restoreFolder{ [&] {
				// RemoveDirectory unlinks only the junction. The destination must survive with its original bytes.
				CHECK(RemoveDirectoryW(folder.c_str()));
				std::error_code error;
				fs::rename(pack / "Local", folder, error);
				CHECK(!error);
			} };
			const auto directory = CreateFileW(folder.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
				nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
			if (directory == INVALID_HANDLE_VALUE) {
				FAIL("Could not open a new WARP directory for a junction.");
				return;
			}
			DWORD bytes = 0;
			const auto linked = DeviceIoControl(directory, FSCTL_SET_REPARSE_POINT, &point, 8u + point.length, nullptr, 0, &bytes, nullptr);
			const auto error = GetLastError();
			CloseHandle(directory);
			if (!linked) {
				FAIL(std::format("Could not create the WARP directory junction (Windows error {}).", error));
				return;
			}
			CHECK(fs::equivalent(folder, outside));
			reject();
			++junctions;
		}
		std::cout << "  checked " << junctions << " NTFS junctions changed after discovery\n";

		CHECK(presets.ReloadActive() && Near(First(Render(&scene)).r, 0.25f));
		CHECK(HashTree(outside) == before);
		fs::remove_all(pack);
		fs::remove_all(outside);
		presets.DiscoverPresets();
		TakeLog();
		ResetWorld();
	}

	void TestOverrideRetry()
	{
		ResetWorld();
		auto& presets = PresetManager::GetSingleton();
		auto& effects = EffectManager::GetSingleton();
		auto& settings = SettingManager::GetSingleton();
		const auto save = [] { return Overlays::Manager::GetSingleton().SavePreset(); };
		const auto scene = Flat(8);
		WritePreset("Retry", "[GLOBAL]\nUseEffect=true\n[EFFECT]\nEnableBloom=true\n", { { "enbeffect.fx", ConstantEffect } });
		const auto author = HashTree(PresetRoot("Retry"));
		const auto file = UserOverrides("Retry");
		Write(file, "[ENBEFFECT.FX]\nLevel=0.375\n");
		CHECK(Activate("Retry"));
		const auto bloom = settings.GetSettingID("EnableBloom", "EFFECT");
		const auto reject = [&] {
			const auto original = ReadFile(file);
			const auto handle = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
			CHECK(handle != INVALID_HANDLE_VALUE);
			if (handle != INVALID_HANDLE_VALUE) {
				const REX::TScopeExit close{ [&] { CloseHandle(handle); } };
				CHECK(!save());
				CHECK(ReadFile(file) == original);
			}
		};
		const auto setLevel = [&](float value) {
			auto* level = Control(effects.enbEffect, "Level");
			CHECK(level != nullptr);
			if (level) {
				level->floatValue = value;
				effects.enbEffect.UpdateUIVariables();
			}
		};

		// Reverting a rejected edit must leave nothing for the next FX save to flush.
		settings.SetValue<bool>(bloom, false);
		reject();
		CHECK(!settings.GetValue<bool>(bloom));
		settings.SetValue<bool>(bloom, true);
		CHECK(save());
		CHECK(!ReadFile(file).contains("enablebloom=false"));
		CHECK(presets.ReloadActive() && settings.GetValue<bool>(bloom));

		settings.SetValue<bool>(bloom, false);
		reject();
		CHECK(save() && presets.ReloadActive() && !settings.GetValue<bool>(bloom));
		setLevel(.75f);
		reject();
		reject();
		CHECK(Near(First(Render(&scene)).r, .75f));
		CHECK(save() && presets.ReloadActive() && Near(First(Render(&scene)).r, .75f));
		setLevel(.25f);
		reject();
		setLevel(.75f);
		settings.SetValue<bool>(bloom, true);
		CHECK(save() && presets.ReloadActive() && Near(First(Render(&scene)).r, .75f));
		CHECK(settings.GetValue<bool>(bloom) && HashTree(PresetRoot("Retry")) == author);
		const auto saved = ReadFile(file);
		auto& overrides = presets.GetOverrides();
		CHECK(!overrides.Save(file, { { "EFFECT", "EnableBloom", "false" }, { "EFFECT", "Invalid=Key", "3" } }));
		CHECK(overrides.Save(file, {}) && ReadFile(file) == saved);
		const PresetIni base(PresetRoot("Retry") / "enbseries.ini");
		char value[16]{};
		overrides.ReadString("EFFECT", "EnableBloom", "", value, sizeof(value), base);
		CHECK(std::string_view(value) == "true");
		RemovePreset("Retry");
		ResetWorld();
	}

	void TestMissingPresetIni()
	{
		ResetWorld();
		auto& presets = PresetManager::GetSingleton();
		auto& settings = SettingManager::GetSingleton();
		auto& effects = EffectManager::GetSingleton();
		const auto scene = Flat(8);
		const std::string sparse = "[GLOBAL]\nUseEffect=true\n";
		WritePreset("First", sparse + "[EFFECT]\nEnableBloom=true\n[BLOOM]\nIgnoreWeatherSystem=true\n",
			{ { "enbeffect.fx", ConstantEffect }, { "enbeffect.fx.ini", "[ENBEFFECT.FX]\nLevel=0.25\n" } });
		WritePreset("Second", sparse, { { "enbeffect.fx", ConstantEffect } });
		CHECK(Activate("First"));
		CHECK(settings.GetValue<bool>("EnableBloom", "EFFECT") && settings.GetIgnoreWeatherSystem("BLOOM"));
		const auto original = effects.enbEffect.effect;
		const auto ini = PresetRoot("Second") / "enbseries.ini";
		fs::remove(ini);
		CHECK(!presets.SwitchPreset("Second") && !presets.GetSwitchError().empty());
		CHECK(presets.GetActivePresetId() == "First" && effects.enbEffect.effect == original);
		CHECK(Near(First(Render(&scene)).r, .25f));
		CHECK(!presets.Rescan() && !presets.SwitchPreset("Second"));
		CHECK(!fs::exists(UserOverrides("Second")));

		Write(ini, sparse);
		presets.Rescan();
		const auto locked = CreateFileW(ini.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
		CHECK(locked != INVALID_HANDLE_VALUE);
		if (locked != INVALID_HANDLE_VALUE) {
			CHECK(!presets.SwitchPreset("Second", false) && presets.GetActivePresetId() == "First");
			CHECK(effects.enbEffect.effect == original && Near(First(Render(&scene)).r, .25f));
			CloseHandle(locked);
		}
		CHECK(presets.SwitchPreset("Second") && Near(First(Render(&scene)).r, .5f));
		CHECK(!settings.GetValue<bool>("EnableBloom", "EFFECT") && !settings.GetIgnoreWeatherSystem("BLOOM"));
		fs::remove(ini);
		CHECK(!presets.ReloadActive() && effects.IsPresetLoaded());
		CHECK(Near(First(Render(&scene)).r, .5f) && !fs::exists(UserOverrides("Second")));
		const auto before = effects.enbEffect.effect;
		settings.SetValue<bool>(effects.ids.useBloom, true);
		CHECK(!presets.RevertActive() && !presets.GetSwitchError().empty());
		CHECK(effects.IsPresetLoaded() && effects.enbEffect.effect == before && settings.GetValue<bool>(effects.ids.useBloom));
		Write(ini, sparse);
		CHECK(presets.RevertActive() && !settings.GetValue<bool>(effects.ids.useBloom));
		CHECK(effects.enbEffect.effect == before && presets.GetSwitchError().empty());
		CHECK(presets.ReloadActive());
		RemovePreset("First");
		RemovePreset("Second");
		ResetWorld();
	}

	void TestPresetLoading()
	{
		std::cout << "Preset loading\n";
		ResetWorld();
		auto& effects = EffectManager::GetSingleton();
		auto& presets = PresetManager::GetSingleton();
		const auto scene = Flat(8);
		const std::string ini = "[GLOBAL]\nUseEffect=true\n";

		// A folder name outside the ANSI code page.
		const fs::path folder = u8"\u65e5\u672c\u8a9e";
		const std::string id = Util::PathHelpers::ToUtf8(folder);
		WritePreset("Plain", ini + "[BLOOM]\nAmountDay=0.5\n", { { "enbeffect.fx", ConstantEffect }, { "enbeffect.fx.ini", "[ENBEFFECT.FX]\nLevel=0.25\n" }, { "_weatherlist.ini", "[WEATHER001]\nFileName=wet.ini\nWeatherIDs=AA\n" }, { "wet.ini", "[BLOOM]\nAmountDay=0.25\n" } });
		fs::remove_all(presetLibrary / folder);
		fs::copy(presetLibrary / "Plain", presetLibrary / folder, fs::copy_options::recursive);
		CHECK(Activate(id));
		PrintLog("  load: ");
		CHECK_MSG(effects.IsPresetLoaded() && Near(First(Render(&scene)).r, 0.25f), "A preset in a folder outside the code page did not load.");
		if (auto* level = Control(effects.enbEffect, "Level")) {
			level->floatValue = 0.75f;
			effects.enbEffect.UpdateUIVariables();
			CHECK(Overlays::Manager::GetSingleton().SavePreset());
			CHECK(Activate(id));
			CHECK_MSG(Near(First(Render(&scene)).r, 0.75f), "Its saved edits were not read.");
		}
		// Switching away saves the edits first.
		if (auto* level = Control(effects.enbEffect, "Level")) {
			level->floatValue = 0.625f;
			effects.enbEffect.UpdateUIVariables();
			CHECK(presets.SwitchPreset("Plain") && presets.SwitchPreset(id));
			CHECK_MSG(Near(First(Render(&scene)).r, 0.625f), "A switch dropped unsaved edits.");
		}

		// A preset whose shader does not compile gives way to the running one.
		WritePreset("Broken", ini, { { "enbeffect.fx", "#error Broken on purpose\n" } });
		presets.DiscoverPresets();
		CHECK_MSG(!presets.SwitchPreset("Broken") && presets.GetActivePresetId() == id, "A broken preset replaced the running one.");
		std::cout << "  switch to a broken preset: " << presets.GetSwitchError() << '\n';
		CHECK(presets.GetSwitchError().contains("Broken on purpose"));
		CHECK_MSG(effects.IsPresetLoaded() && Near(First(Render(&scene)).r, 0.625f), "The running preset was not kept.");
		CHECK(!presets.SwitchPreset("Absent") && !presets.GetSwitchError().empty() && presets.GetActivePresetId() == id);

		// When the running preset no longer loads either, the message says so, and Rescan loads it once it is repaired.
		const auto running = presetLibrary / folder / "enbseries" / "enbeffect.fx";
		Write(running, "#error Broken as well\n");
		CHECK(!presets.SwitchPreset("Broken") && !effects.IsPresetLoaded());
		std::cout << "  nothing left to go back to: " << presets.GetSwitchError() << '\n';
		CHECK(presets.GetSwitchError().contains("could not be loaded again") && presets.GetSwitchError().contains("Broken on purpose"));
		Write(running, ConstantEffect);
		CHECK_MSG(presets.GetActivePresetId() == id && presets.Rescan() && effects.IsPresetLoaded() && Near(First(Render(&scene)).r, 0.625f),
			"Rescan left a repaired preset unloaded.");
		TakeLog();

		// An error thrown while a preset is read stops the chain only until the next load.
		CHECK(!effects.RunLoad([] { throw std::runtime_error("Thrown on purpose"); }));
		CHECK(!effects.IsPresetLoaded() && !effects.HasPresetValues() && effects.GetFailure() == "Thrown on purpose" && !Render(&scene).drawn);
		CHECK(!effects.RunLoad([] { throw winrt::hresult_invalid_argument(L"Refused"); }) && effects.GetFailure() == "Refused");
		CHECK_MSG(presets.ReloadActive() && effects.GetFailure().empty() && Render(&scene).drawn, "The preset did not come back after an error.");
		// A chain that failed while drawing still holds the edits.
		effects.FailChain("Drawing failed");
		CHECK(!effects.IsPresetLoaded() && effects.HasPresetValues() && effects.GetFailure() == "Drawing failed");
		CHECK(presets.ReloadActive());

		// Rescan loads the preset it falls back to, and saves the edits of the one that went away first.
		CHECK(!presets.Rescan() && presets.GetActivePresetId() == id);
		if (auto* level = Control(effects.enbEffect, "Level")) {
			level->floatValue = 0.875f;
			effects.enbEffect.UpdateUIVariables();
		}
		fs::remove_all(PresetRoot("Broken"));
		fs::rename(presetLibrary / folder, gameRoot / "Moved");
		CHECK_MSG(presets.Rescan() && presets.GetActivePresetId() != id, "Rescan kept a preset that is gone.");
		std::cout << "  after the preset went away: '" << presets.GetActivePresetId() << "', loaded " << effects.IsPresetLoaded() << '\n';
		CHECK_MSG(effects.IsPresetLoaded(), "Rescan changed the active preset without loading it.");
		fs::rename(gameRoot / "Moved", presetLibrary / folder);
		CHECK(Activate(id));
		CHECK_MSG(Near(First(Render(&scene)).r, 0.875f), "Rescan dropped unsaved edits.");
		CHECK(presets.GetDefaultPresetId() != id && Activate("Plain"));
		TakeLog();

		// An overlay name with a comma cannot be kept in the list of active overlays.
		auto& overlays = Overlays::Manager::GetSingleton();
		CHECK(overlays.CreateOverlay("Warm, bright"));
		CHECK(overlays.GetActive().size() == 1 && overlays.GetActive().front() == "Warm_ bright.ini");
		CHECK(Activate("Plain"));
		CHECK_MSG(overlays.GetActive().size() == 1, "A new overlay was off after a reload.");
		Write(PresetRoot("Plain") / "enbseries" / "enbpresetoverlays" / "a, b.ini", "[OVERLAYINFO]\nUIName=Comma\n");
		CHECK(Activate("Plain"));
		const auto* comma = overlays.FindOverlay("a, b.ini");
		CHECK(comma && !comma->error.empty());
		TakeLog();

		fs::remove_all(UserOverrides("Plain").parent_path());
		fs::remove_all(presetLibrary / folder);
		RemovePreset("Plain");
		ResetWorld();
	}

	void TestWeatherFiles()
	{
		std::cout << "Weather files\n";
		ResetWorld();
		auto& effects = EffectManager::GetSingleton();
		auto& settings = SettingManager::GetSingleton();
		const std::string effect = std::string(CommonFxh) + "float Wet <string UIName=\"Wet\"; string Separation=\"Weather\";> = 0.125;\nfloat4 P() : SV_Target { return Wet; }\ntechnique11 Draw { PASS(P) }\n";
		WritePreset("Groups", "[GLOBAL]\nUseEffect=true\n[WEATHER]\nEnableMultipleWeathers=true\nEnableLocationWeather=true\n",
			{ { "enbeffect.fx", effect },
				{ "_weatherlist.ini",
					"[WEATHER001]\nFileName=one.ini\nWeatherIDs=A1\n[WEATHER002]\nFileName=shared.ini\nWeatherIDs=B1\n[WEATHER003]\nFileName=Shared.ini\nWeatherIDs=C1\n"
					"[WEATHER004]\nFileName=absent.ini\nWeatherIDs=D1\n[WEATHER005]\nFileName=.\\shared.ini\nWeatherIDs=E1\n[weather001]\nFileName=one.ini\nWeatherIDs=A1\n" },
				{ "_locationweather.ini", "[0]\n234=A1\n" },
				{ "one.ini", "[ENBEFFECT.FX]\nWet=0.25\n[BLOOM]\nAmount=0.25\n" }, { "shared.ini", "[ENBEFFECT.FX]\nWet=0.5\n[BLOOM]\nAmount=0.5\n" } });
		CHECK(Activate("Groups"));
		PrintLog("  load: ");
		auto& world = GetWorld();
		const auto scene = Flat(8);
		const auto expect = [&](std::uint32_t a_weather, float a_value, const char* a_case) {
			world.currentWeather = world.previousWeather = a_weather;
			const auto frame = Render(&scene);
			const float bloom = settings.GetInterpolatedTimeOfDayValue("Amount", "BLOOM");
			std::cout << "  " << a_case << ": control " << First(frame).r << ", bloom " << bloom << '\n';
			CHECK_MSG(frame.drawn && Near(First(frame).r, a_value) && Near(bloom, a_value), a_case);
		};
		const auto edit = [&](std::uint32_t a_weather, float a_value) {
			world.currentWeather = world.previousWeather = a_weather;
			Render(&scene);
			auto& variables = effects.enbEffect.uiVariables;
			const auto index = static_cast<std::size_t>(std::ranges::find(variables, "Wet", &Effect::UIVariable::name) - variables.begin());
			CHECK(index < variables.size());
			if (index < variables.size()) {
				variables[index].floatValue = a_value;
				effects.enbEffect.SyncWeatherVarFromUI(index, a_weather);
			}
			TimeOfDayValue amount;
			std::ranges::fill(amount.values, a_value);
			settings.SetValue<TimeOfDayValue>(settings.GetSettingID("Amount", "BLOOM"), amount);
		};
		expect(0xA1, 0.25f, "a group listed twice");
		edit(0xB1, 0.75f);
		expect(0xC1, 0.75f, "an edit seen by the other group of a shared file");
		expect(0xE1, 0.75f, "an edit seen by a group that spells the file's path another way");
		edit(0xD1, 0.625f);
		edit(0xA1, 0.375f);
		CHECK(Overlays::Manager::GetSingleton().SavePreset());
		std::cout << "  overrides file:\n"
				  << ReadFile(UserOverrides("Groups"));
		CHECK(Activate("Groups"));
		TakeLog();
		expect(0xA1, 0.375f, "a saved edit of a group listed twice");
		expect(0xB1, 0.75f, "a saved edit of a shared file, first group");
		expect(0xC1, 0.75f, "a saved edit of a shared file, second group");
		expect(0xE1, 0.75f, "a saved edit of a shared file, path spelt another way");
		expect(0xD1, 0.625f, "a saved edit of a file the author did not ship");

		world.interior = world.skylessInterior = world.hasCell = true;
		world.location = 0x234;
		world.currentWeather = world.previousWeather = 0;
		Render(&scene);
		CHECK_MSG(effects.currentWeatherID == 0xA1 && effects.previousWeatherID == 0xA1 && effects.commonData.enbWeather[0] == 1, "Location weather was ignored without a weather.");
		world.location = 0;
		Render(&scene);
		CHECK(effects.currentWeatherID == 0 && effects.commonData.enbWeather[0] == 0);

		// A comment-only location list is an empty one, not an error.
		Write(PresetRoot("Groups") / "enbseries" / "_locationweather.ini", "; nothing mapped\n");
		CHECK(Activate("Groups"));
		CHECK(!Logged(TakeLog(), "_locationweather.ini"));
		RemovePreset("Groups");
		ResetWorld();
	}

	void TestLightingSettings()
	{
		std::cout << "Lighting settings\n";
		ResetWorld();
		auto& settings = SettingManager::GetSingleton();
		const auto publish = [](bool a_enabled) {
			BeginFrame(++frameNumber);
			WorldSettings::Publish(frameNumber, a_enabled, 4096.0f);
			return WorldSettings::Get();
		};
		const std::string effect = std::string(CommonFxh) + "float4 P() : SV_Target { return 0.5; }\ntechnique11 Draw { PASS(P) }\n";
		WritePreset("Lighting", R"([GLOBAL]
UseEffect=true
[WEATHER]
EnableMultipleWeathers=true
[EFFECT]
EnableSSAO=true
EnableDetailedShadow=true
EnableSubSurfaceScattering=true
EnableSkylighting=true
EnableComplexParallax=true
EnableWater=true
EnableCloudShadows=true
EnableImageBasedLighting=true
EnableSkyAmbientCalculation=true
EnablePuddleReflections=false
[ENVIRONMENT]
SkyAmbientTopIntensity=0.2
SkyAmbientBottomIntensity=0.1
SpecularAmountMultiplier=1.5
SpecularPowerMultiplier=0.8
[GAMELENSFLARE]
Intensity=0.3
[SKY]
CloudsEdgeIntensityDay=4
CloudsEdgeIntensityNight=2
CloudsEdgeIntensityInteriorDay=5
[REFLECTIONS]
Quality=0
[RAIN]
Enable=true
Brightness=2
ColorFilter=0.125,0.25,0.5
MotionStretch=0.4
MotionTransparency=0.2
RefractionFactor=0.3
[WATER]
SunLightingMultiplier=0.65
SunScatteringMultiplier=0.15
EnableCaustics=true
CausticsAmount=2.25
Brightness=0.25
EnableDispersion=false
DispersionAmount=3
EnableDisplacement=false
DisplacementQuality=1.5
[SHADOW]
DetailedShadowQuality=2.5
DetailedShadowFirstPersonModels=true
[COMPLEXPARALLAX]
Quality=1
[SSAO_SSIL]
EnableInterior=false
AOIntensity=0.75
AOAmount=1.5
AOAmountInterior=0
UseIndirectLighting=false
ILAmount=4
AOMixingType=2
ResolutionScale=0.75
SourceTexturesScale=0.5
SamplingQuality=3
[SUBSURFACESCATTERING]
EnableSeparateInteriorParameters=true
IgnoreWeatherSystem=false
Radius=6
Amount=0.4
SubdermalPhase=-3
[SKYLIGHTING]
AmbientMinLevel=0.25
AmbientMinLevelNight=0.5
[IMAGEBASEDLIGHTING]
MultiplicativeAmount=1
[CLOUDSHADOWS]
ForceOpacity=true
EnableAtNight=false
Opacity=1.6
Amount=0.75
)",
			{ { "enbeffect.fx", effect },
				{ "_weatherlist.ini", "[WEATHER001]\nFileName=wet.ini\nWeatherIDs=AA\n[WEATHER002]\nFileName=dry.ini\nWeatherIDs=BB\n" },
				{ "wet.ini",
					"[SUBSURFACESCATTERING]\nRadius=10\nRadiusInterior=2\nAmount=0.8\n[SKYLIGHTING]\nAmbientMinLevel=0.75\n"
					"[CLOUDSHADOWS]\nOpacity=1\n[IMAGEBASEDLIGHTING]\nMultiplicativeAmount=2\n[RAIN]\nBrightness=4\n"
					"[SKY]\nCloudsEdgeIntensityDay=8\nCloudsEdgeIntensityInteriorDay=9\n" },
				{ "dry.ini", "[SUBSURFACESCATTERING]\nEpidermalMix=0.5\n[SKY]\nCloudsEdgeIntensityDay=nan\n" } });
		CHECK(Activate("Lighting"));
		const auto offers = [&](const char* key, const char* section, float value) {
			const auto* setting = settings.GetSettingInfo(key, section);
			CHECK(setting && setting->type == SettingType::Float);
			return setting && value >= setting->minValue && value <= setting->maxValue &&
			       Effects11UI::SupportsValue(Effects11UI::GetOptions(*setting), value);
		};
		CHECK(!offers("SamplingQuality", "SSAO_SSIL", 3));
		CHECK(!offers("FilterBluriness", "SSAO_SSIL", 2.5f));
		CHECK(!offers("DetailedShadowQuality", "SHADOW", 3));
		CHECK(!offers("Quality", "REFLECTIONS", 3));
		CHECK(!offers("Quality", "COMPLEXPARALLAX", 3));
		CHECK(!offers("DisplacementQuality", "WATER", 1.5f));
		CHECK(offers("SamplingQuality", "SSAO_SSIL", -1) && offers("SamplingQuality", "SSAO_SSIL", 2));
		CHECK(offers("ResolutionScale", "SSAO_SSIL", 0.75f) && !offers("ResolutionScale", "SSAO_SSIL", 2));
		CHECK(offers("SourceTexturesScale", "SSAO_SSIL", 0.25f) && !offers("SourceTexturesScale", "SSAO_SSIL", 0.75f));
		CHECK(offers("AOMixingType", "SSAO_SSIL", 2) && !offers("AOMixingTypeInterior", "SSAO_SSIL", 1));
		CHECK(offers("Quality", "VOLUMETRICRAYS", 2) && offers("SamplingRange", "SSAO_SSIL", 0.3f));
		CHECK(settings.GetValue<float>("SamplingQuality", "SSAO_SSIL") == 3);
		CHECK(settings.GetValue<float>("DisplacementQuality", "WATER") == 1.5f);
		auto& world = GetWorld();
		world.currentWeather = 0xAA;
		world.previousWeather = 0xBB;
		world.transition = 0.25f;
		const auto exterior = publish(true);
		const auto& pass = exterior->lighting;
		CHECK(!exterior->originalObjects && exterior->perFrame.Enable && exterior->perFrame.EnableWater);
		CHECK(pass.shadows == true && pass.firstPersonShadows && pass.shadowQuality == -1);
		CHECK(pass.complexParallax == true && pass.extendedMaterials == true && pass.parallaxQuality == 1 && pass.waterEffects == true);
		CHECK(pass.occlusion == true && Near(pass.intensity, 0.75f) && Near(pass.amount, 1.5f) && pass.combined && pass.indirect == 0);
		CHECK(pass.resolution == cs::render::PresetLighting::kThreeQuarter && pass.sourceMip == 1 && pass.samplingQuality == -1 && !pass.complexFilter && !pass.complexOcclusion);
		CHECK(pass.skin == true && Near(pass.layers.radius, 7) && Near(pass.layers.amount, 0.5f) && Near(pass.layers.phase, -0.999f, 1e-5f));
		CHECK(Near(pass.layers.outerMix, 0.625f) && Near(pass.minimum, 0.375f) && Near(pass.skyScale, 1.25f));
		CHECK(pass.cloudOpacity && Near(*pass.cloudOpacity, 1.45f));

		std::cout << "Cloud edge periods and materials\n";
		const auto edgeID = settings.GetSettingID("CloudsEdgeIntensity", "SKY");
		CHECK(!settings.HasBaseValue("CloudsEdgeIntensity", "SKY") && Near(exterior->perFrame.CloudsEdgeIntensity, 5));
		CHECK(Near(settings.GetValue<float>(edgeID, true), 4));
		settings.SetIgnoreWeatherSystem("SKY", true);
		CHECK(Near(settings.GetValue<float>(edgeID), 4));
		settings.SetIgnoreWeatherSystem("SKY", false);
		const auto& surfaces = exterior->materials;
		CHECK(Near(surfaces.skyTop, 0.2f) && Near(surfaces.skyBottom, 0.1f));
		CHECK(Near(surfaces.specular, 1.5f) && Near(surfaces.power, 0.8f) && Near(surfaces.flare, 0.3f));
		CHECK(surfaces.reflections == 3 && !surfaces.puddles);
		// The Skyrim key wins even when its Fallout alias appears later in the same file.
		CHECK(Near(exterior->perFrame.WaterSunLightingMultiplier, 0.65f));
		CHECK(Near(surfaces.water.x, 0.25f) && surfaces.water.z == 0 && surfaces.displacement == -1);
		CHECK(Near(surfaces.caustics, 2.25f) && surfaces.dispersion == 0);
		CHECK(surfaces.drops && Near(surfaces.stretch, 0.4f) && Near(surfaces.transparency, 0.2f) && Near(surfaces.refraction, 0.3f));
		// Rain brightness blends from 2 to 4 at 25% before the colour filter is applied.
		CHECK(Near(surfaces.tint.x, 0.3125f) && Near(surfaces.tint.y, 0.625f) && Near(surfaces.tint.z, 1.25f));
		const auto inside = E11Materials::Resolve(settings, true);
		CHECK(!inside.drops && !inside.visor && inside.skyTop == 0 && inside.skyBottom == 0);
		CHECK(Near(inside.specular, 1.5f) && Near(inside.power, 0.8f) && Near(inside.flare, 0.3f));

		// Separate skin values inherit the exterior base on each missing weather endpoint.
		const auto interior = E11Lighting::Resolve(settings, true);
		CHECK(interior.occlusion == false && Near(interior.intensity, 0.75f) && interior.amount == 0);
		CHECK(interior.imageBased == false && !interior.cloudOpacity && Near(interior.layers.radius, 5) && Near(interior.layers.amount, 0.4f));
		{
			SettingManager::ScopedWeatherBlend wet(1.0f);
			CHECK(Near(settings.GetValue<float>(edgeID), 8));
			CHECK(Near(E11Lighting::Resolve(settings, true).layers.radius, 2));
			settings.SetIgnoreWeatherSystemInterior("SUBSURFACESCATTERING", true);
			CHECK(Near(E11Lighting::Resolve(settings, true).layers.radius, 6));
		}
		const float day[4]{ 0, 0, 0.75f, 0 };
		const float night[4]{ 0, 0.25f, 0, 0 };
		settings.SetTimeOfDayData(day, night);
		CHECK(Near(settings.GetValue<float>(edgeID), 4.25f));
		const auto dusk = E11Lighting::Resolve(settings, false);
		CHECK(dusk.cloudOpacity && Near(*dusk.cloudOpacity, 1.0875f) && Near(dusk.minimum, 0.421875f));
		settings.SetValue<bool>(settings.GetSettingID("ForceOpacity", "CLOUDSHADOWS"), false);
		const auto amount = E11Lighting::Resolve(settings, false);
		CHECK(amount.cloudOpacity && Near(*amount.cloudOpacity, 0.5625f));
		const float empty[4]{};
		const float indoors[4]{ 0, 0, 1, 0 };
		settings.SetTimeOfDayData(empty, indoors);
		CHECK(Near(settings.GetValue<float>(edgeID), 5));
		settings.SetIgnoreWeatherSystemInterior("SKY", false);
		CHECK(Near(settings.GetValue<float>(edgeID), 6));

		const cs::render::PresetLighting neutral{};
		CHECK(publish(false)->lighting == neutral);
		settings.SetValue<bool>(settings.GetSettingID("UseOriginalObjectsProcessing", "EFFECT"), true);
		const auto original = publish(true);
		CHECK(original->originalObjects && original->lighting == neutral && !original->perFrame.Enable && !original->perFrame.EnableWater);
		CHECK(!original->materials.drops && original->materials.reflections == -1 && original->materials.skyTop == 0 && original->materials.specular == 1);
		const auto scene = Flat(8);
		const auto image = Render(&scene);
		CHECK_MSG(image.drawn && Near(First(image).r, 0.5f), "Using game object processing also disabled the preset image pass.");
		CHECK(pass.occlusion == true && Near(pass.layers.radius, 7));

		WritePreset("Lighting defaults",
			"[GLOBAL]\nUseEffect=true\n[EFFECT]\nEnableSSAO=invalid\nEnableComplexParallax=false\nEnableWater=true\n"
			"[WATER]\nSunScatteringMultiplier=0.35\n[SKY]\nCloudsEdgeIntensity=0.7\nCloudsEdgeIntensityDay=9\n",
			{ { "enbeffect.fx", effect } });
		CHECK(Activate("Lighting defaults"));
		const auto before = HashTree(PresetRoot("Lighting defaults"));
		const auto absent = publish(true);
		CHECK(!absent->originalObjects && !absent->lighting.occlusion && !absent->lighting.skin && !absent->lighting.shadows);
		CHECK(!absent->lighting.imageBased && !absent->lighting.cloudShadows && !absent->lighting.skylighting);
		CHECK(absent->lighting.complexParallax == false && !absent->lighting.extendedMaterials && !absent->lighting.waterEffects);
		CHECK(!settings.HasBaseValue("EnableSSAO", "EFFECT") && !settings.HasBaseValue("EnableCaustics", "WATER"));
		CHECK(settings.HasBaseValue("SunLightingMultiplier", "WATER") && Near(absent->perFrame.WaterSunLightingMultiplier, 0.35f));
		CHECK(settings.HasBaseValue("CloudsEdgeIntensity", "SKY") && Near(absent->perFrame.CloudsEdgeIntensity, 0.7f));
		CHECK(absent->materials.reflections == -1 && absent->materials.puddles && absent->materials.caustics == 1);
		settings.SetValue<bool>(settings.GetSettingID("EnableCaustics", "WATER"), false);
		CHECK(E11Materials::Resolve(settings, false).caustics == 0);
		// Explicit false and zero still override an independently enabled feature or inherited exterior value.
		settings.SetValue<bool>(settings.GetSettingID("EnableSSAO", "EFFECT"), false);
		settings.SetValue<bool>(settings.GetSettingID("EnableComplexParallax", "EFFECT"), true);
		CHECK(Overlays::Manager::GetSingleton().SavePreset());
		CHECK(Activate("Lighting defaults"));
		const auto restored = publish(true);
		CHECK(settings.HasBaseValue("EnableSSAO", "EFFECT") && restored->lighting.occlusion == false && restored->lighting.extendedMaterials == true);
		CHECK(settings.HasBaseValue("EnableCaustics", "WATER") && restored->materials.caustics == 0);
		CHECK(HashTree(PresetRoot("Lighting defaults")) == before);
		CHECK(Activate("Lighting"));
		CHECK(publish(true)->lighting.occlusion == true);
		// An explicit slider edit to the registered default must still override legacy periods.
		settings.SetValue<float>(edgeID, 2.0f);
		CHECK(Overlays::Manager::GetSingleton().SavePreset());
		CHECK(Activate("Lighting"));
		CHECK(settings.HasBaseValue("CloudsEdgeIntensity", "SKY") && Near(publish(true)->perFrame.CloudsEdgeIntensity, 2));
		WorldSettings::Clear();
		RemovePreset("Lighting defaults");
		RemovePreset("Lighting");
		ResetWorld();
	}

	void CheckPresetLighting(const std::string& a_name)
	{
		auto& settings = SettingManager::GetSingleton();
		const auto exterior = E11Lighting::Resolve(settings, false);
		const auto interior = E11Lighting::Resolve(settings, true);
		const bool reactor = a_name == "REACTOR";
		const bool candy = a_name == "Candy";
		const bool spectrum = a_name == "Spectrum";
		const bool decent = a_name == "DECENT";
		CHECK(Near(settings.GetValue<float>("CloudsEdgeIntensity", "SKY"), reactor || candy ? 4.0f : 2.0f));
		const auto surfaces = E11Materials::Resolve(settings, false);
		CHECK(Near(surfaces.skyTop, reactor ? 0.1f : decent ? 0 :
															  0.5f));
		CHECK(Near(surfaces.skyBottom, candy ? 0.01f : spectrum ? 0.03f :
																  0));
		CHECK(Near(surfaces.specular, 1) && Near(surfaces.power, 1) && Near(surfaces.flare, 1));
		CHECK(surfaces.reflections == (decent ? -1 : spectrum ? 0 :
																2) &&
			  surfaces.puddles == !spectrum);
		CHECK(!E11Materials::Resolve(settings, true).drops);
		CHECK(settings.HasBaseValue("SunLightingMultiplier", "WATER") == !decent);
		CHECK(Near(settings.GetValue<float>("SunLightingMultiplier", "WATER"), reactor ? 0.15f : decent ? 0 :
																										  1));
		CHECK(Near(settings.GetValue<float>("ReflectionAmount", "WATER"), candy ? 0.2f : spectrum ? 0.25f :
																									1));
		CHECK(Near(surfaces.water.x, 1) && Near(surfaces.water.y, candy ? 0.5f : spectrum ? 0.6f :
																							1));
		CHECK(surfaces.water.z == 1 && surfaces.water.w == (candy ? 0 : 1) && surfaces.selfReflection == !candy);
		CHECK(Near(surfaces.flatness, reactor || spectrum ? 0.5f : 0));
		CHECK(Near(surfaces.dispersion, reactor ? 0.5f : decent ? 0 :
																  1) &&
			  Near(surfaces.caustics, candy ? 2.0f : 1.0f));
		CHECK(surfaces.displacement == (spectrum ? 1 : decent ? -1 :
																2));
		CHECK(surfaces.drops && surfaces.visor == (reactor || candy) && surfaces.supersample == !decent && surfaces.originalTexture == decent);
		CHECK(Near(surfaces.stretch, reactor ? 0.5f : candy ? 1 :
												  spectrum  ? 0.3f :
															  0.28f));
		CHECK(Near(surfaces.transparency, spectrum ? 0.7f : 0.1f) && Near(surfaces.blur, spectrum ? 0.4f : 0));
		CHECK(Near(surfaces.refraction, reactor ? 0.5f : decent ? 0 :
																  1) &&
			  Near(surfaces.splash, reactor || candy ? 1.0f : 0.0f));
		const float brightness = reactor || spectrum ? 1.5f : 1.0f;
		CHECK(Near(surfaces.tint.x, brightness) && Near(surfaces.tint.y, brightness) && Near(surfaces.tint.z, brightness));

		CHECK(exterior.occlusion == true && interior.occlusion == true && exterior.combined && interior.combined);
		CHECK(exterior.shadows == true && exterior.shadowQuality == (reactor || candy ? 1 : 0));
		CHECK(exterior.firstPersonShadows == (reactor || candy) && exterior.sourceMip == 1);
		CHECK(exterior.resolution == (reactor || spectrum ? 1 : cs::render::PresetLighting::kThreeQuarter) && exterior.selfIntersecting == !decent);
		CHECK(exterior.complexFilter == !decent && exterior.complexOcclusion == (candy || decent));
		CHECK(!exterior.imageBased && !interior.imageBased && !exterior.extendedMaterials);
		CHECK(exterior.skylighting == reactor && exterior.cloudShadows == candy && !interior.cloudOpacity);
		CHECK(exterior.skin.has_value() == !decent && exterior.waterEffects.has_value() == !decent);
		if (!decent)
			CHECK(exterior.skin == true && exterior.waterEffects == true);
		if (reactor || candy)
			CHECK(exterior.complexParallax == false);
		else
			CHECK(!exterior.complexParallax);

		if (reactor) {
			CHECK(Near(exterior.amount, 0.75f) && Near(interior.amount, 0.5f) && Near(exterior.indirect, 5));
			CHECK(Near(exterior.minimum, 0.7f) && Near(exterior.samplingRange, 0.65f) && exterior.samplingQuality == 2);
			CHECK(Near(exterior.layers.radius, 6.8f) && Near(exterior.layers.amount, 0.65f) && Near(exterior.layers.innerMix, 0.85f));
		} else if (candy) {
			CHECK(Near(exterior.intensity, 0.35f) && Near(interior.intensity, 0.2f) && Near(exterior.amount, 2));
			CHECK(exterior.cloudOpacity && Near(*exterior.cloudOpacity, 0.75f) && Near(exterior.samplingRange, 0.5f));
			CHECK(Near(exterior.layers.radius, 3) && Near(interior.layers.innerSaturation, 0.85f) && Near(exterior.indirect, 4.999995f, 1e-6f));
		} else if (spectrum) {
			CHECK(Near(exterior.intensity, 0.7f) && Near(exterior.indirect, 2) && Near(exterior.samplingRange, 0.3f) && exterior.samplingQuality == -1);
			CHECK(Near(exterior.layers.radius, 6.2f) && Near(exterior.layers.amount, 0.3f) && Near(interior.layers.amount, 0.5f));
		} else {
			CHECK(decent && Near(exterior.intensity, 0.8f) && Near(exterior.indirect, 4) && Near(exterior.samplingRange, 0.1f) && exterior.samplingQuality == 0);
		}
	}

	void TestRainEdits()
	{
		ResetWorld();
		WritePreset("Rain", "[GLOBAL]\nUseEffect=true\n[EFFECT]\nEnableBloom=false\n[RAIN]\nEnable=false\nMotionStretch=0.25\n",
			{ { "enbeffect.fx", ConstantEffect }, { "enbpresetoverlays/Test.ini", "[OVERLAYINFO]\nUIName=Test\nAmountMin=0\nAmountMax=1\n" } });
		CHECK(Activate("Rain"));
		auto& settings = SettingManager::GetSingleton();
		auto& overlays = Overlays::Manager::GetSingleton();
		const auto editable = [&](const char* key, const char* section = "RAIN") {
			const auto* setting = settings.GetSettingInfo(key, section);
			CHECK(setting);
			return setting && Effects11UI::GetSettingAccess(*setting).editable;
		};
		CHECK(settings.IsCategoryExteriorOnly("RAIN"));
		CHECK(editable("Enable") && editable("MotionStretch") && editable("MotionTransparency"));
		CHECK(!editable("Amount", "BLOOM"));
		CHECK(!E11Materials::Resolve(settings, false).drops);

		settings.SetValue<bool>(settings.GetSettingID("Enable", "RAIN"), true);
		TimeOfDayValue stretch;
		std::ranges::fill(stretch.values, .65f);
		settings.SetValue<TimeOfDayValue>(settings.GetSettingID("MotionStretch", "RAIN"), stretch);
		CHECK(overlays.SavePreset());
		CHECK(PresetManager::GetSingleton().ReloadActive());
		const auto scene = Flat(8);
		CHECK(Render(&scene).drawn);
		const auto outside = E11Materials::Resolve(settings, false);
		CHECK(outside.drops && Near(outside.stretch, .65f));
		CHECK(!E11Materials::Resolve(settings, true).drops);
		CHECK(overlays.FindOverlay("Test.ini") && overlays.FindOverlay("Test.ini")->HasAmountSlider());
		overlays.SetEditTarget("Test.ini");
		overlays.SetAmount("Test.ini", 0);
		CHECK(overlays.AllRowsLocked() && !editable("Enable") && !editable("MotionStretch"));
		overlays.SetEditTarget({});
		CHECK(editable("Enable") && editable("MotionStretch"));
		RemovePreset("Rain");
		ResetWorld();
	}

	void TestSunlightGain()
	{
		using enum RE::TESWeather::ColorTypes;
		auto& sky = *RE::Sky::GetSingleton();
		const auto saved = std::to_array(sky.skyColor);
		WorldSettings settings{};
		settings.enableEffect = true;
		settings.skyEnabled = false;
		const auto sample = [&](float a_intensity, float3 a_filter) {
			settings.sunlight = { 1.0f, 0.0f, a_intensity, a_filter, 0.0f };
			sky.skyColor[kSunlight] = { 0.5f, 0.25f, 0.75f };
			sky.skyColor[kAmbient] = { 0.5f, 0.5f, 0.5f };
			sky.skyColor[kEffectLighting] = { 0.5f, 0.5f, 0.5f };
			settings.ApplySky(sky, 2.0f, false, 0.0f);
			return sky.skyColor[kSunlight];
		};
		const auto linear = [](float value) { return std::pow(value, 2.2f); };
		const float3 white{ 1.0f, 1.0f, 1.0f };
		const auto neutral = sample(1.0f, white);
		CHECK(neutral.r == 0.5f && neutral.g == 0.25f && neutral.b == 0.75f);
		for (float gain : { 0.0f, 0.25f, 2.0f, 4.0f }) {
			const auto light = sample(gain, white);
			CHECK_MSG(Near(linear(light.r), gain * linear(neutral.r), 1e-6f), "Direct intensity must scale the linear light.");
			CHECK_MSG(Near(sky.skyColor[kEffectLighting].r, 0.25f * (1.0f + gain), 1e-6f), "Effect lighting must use the preset ratio.");
		}
		const auto tinted = sample(2.0f, { 0.5f, 0.125f, 0.0f });
		CHECK(tinted.r == neutral.r && tinted.b == 0.0f);
		CHECK_MSG(Near(linear(tinted.g), 0.25f * linear(neutral.g), 1e-6f), "Direct tint and intensity must combine once.");
		settings.originalObjects = true;
		const auto original = sample(4.0f, white);
		CHECK(original.r == neutral.r && original.g == neutral.g && original.b == neutral.b);
		std::ranges::copy(saved, sky.skyColor);
	}

	void TestDropScene()
	{
		auto* device = GetWorld().device.get();
		auto* context = GetWorld().context.get();
		const auto source = MakeTexture(8, 4, DXGI_FORMAT_R32G32B32A32_FLOAT, [](auto x, auto y) { return Pixel{ float(x), float(y), 1, 1 }; }, D3D11_BIND_RENDER_TARGET);
		winrt::com_ptr<ID3D11RenderTargetView> colour;
		winrt::check_hresult(device->CreateRenderTargetView(source.texture.get(), nullptr, colour.put()));
		D3D11_TEXTURE2D_DESC desc{ 8, 4, 1, 1, DXGI_FORMAT_D32_FLOAT, { 1, 0 }, D3D11_USAGE_DEFAULT, D3D11_BIND_DEPTH_STENCIL };
		winrt::com_ptr<ID3D11Texture2D> depth;
		winrt::com_ptr<ID3D11DepthStencilView> view;
		winrt::check_hresult(device->CreateTexture2D(&desc, nullptr, depth.put()));
		winrt::check_hresult(device->CreateDepthStencilView(depth.get(), nullptr, view.put()));

		cs::features::effects::DropScene scene;
		auto* target = colour.get();
		context->OMSetRenderTargets(1, &target, view.get());
		CHECK(scene.Capture(context, source.view.get(), 5, 3, 12));
		winrt::com_ptr<ID3D11RenderTargetView> bound;
		winrt::com_ptr<ID3D11DepthStencilView> boundDepth;
		context->OMGetRenderTargets(1, bound.put(), boundDepth.put());
		context->OMSetRenderTargets(0, nullptr, nullptr);
		CHECK(bound.get() == colour.get() && boundDepth.get() == view.get());
		CHECK(scene.Get(12) && !scene.Get(13));
		if (auto* copy = scene.Get(12)) {
			winrt::com_ptr<ID3D11Resource> resource;
			copy->GetResource(resource.put());
			const auto result = Read(resource.as<ID3D11Texture2D>().get());
			CHECK(result.width == 5 && result.height == 3);
			if (result.width == 5 && result.height == 3)
				CHECK(result.At(4, 2).r == 4 && result.At(4, 2).g == 2);
		}
		CHECK(!scene.Capture(context, source.view.get(), 9, 3, 13));
		CHECK(!scene.Get(12) && !scene.Get(13));
	}

	void TestWorldSettings()
	{
		std::cout << "World settings\n";
		ResetWorld();
		WritePreset("World",
			"[GLOBAL]\nUseEffect=true\n[WEATHER]\nEnableMultipleWeathers=true\n[EFFECT]\nEnableVolumetricRays=true\nEnableWater=true\n"
			"[ENVIRONMENT]\nColorPow=2\nDirectLightingCurve=2\nDirectLightingIntensityNight=3\nFogColorMultiplier=0.5\nPointLightingCurve=1.5\nPointLightingDesaturation=0.25\nPointLightingIntensitySunrise=2\n"
			"PointLightingIntensityDay=4\nPointLightingIntensityInteriorDay=8\nPointLightingIntensityInteriorNight=4\n"
			"[GAMEVOLUMETRICRAYS]\nRangeFactor=2.5\nDisableGameDithering=true\nIntensity=2.25\nDesaturation=0.5\nColorFilter=0.5,1,0.25\n"
			"[SKY]\nAuroraBorealisCurve=2\nAuroraBorealisIntensity=3\nGradientIntensity=3\nStarsCurve=2.5\nCloudsEdgeFadeRange=0.5\nCloudsColorFilter=0.5,0.25,1\n"
			"[SKYSCATTERING]\nScatteringColor=1,0.5,0.25\nDustDensity=0.5\nAmount=0.5\nDustVolume=0.5\nHorizonRange=0.5\nAtmosphereThickness=2\n"
			"[VOLUMETRICRAYS]\nQuality=2\n[PROCEDURALSUN]\nSize=5\nEdgeSoftness=0.5\nGlowCurve=10\nGlowIntensity=0.5\n",
			{ { "enbeffect.fx", std::string(CommonFxh) + "float4 P() : SV_Target { return 0.5; }\ntechnique11 Draw { PASS(P) }\n" },
				{ "_weatherlist.ini", "[WEATHER001]\nFileName=wet.ini\nWeatherIDs=AA\n[WEATHER002]\nFileName=dry.ini\nWeatherIDs=BB\n" },
				{ "wet.ini", "[ENVIRONMENT]\nPointLightingIntensityDay=6\n" }, { "dry.ini", "[ENVIRONMENT]\nPointLightingIntensityDay=2\n" } });
		CHECK(Activate("World"));
		PrintLog("  load: ");

		auto& settings = SettingManager::GetSingleton();
		const auto editable = [&](const char* category, const char* key) {
			const auto* setting = settings.GetSettingInfo(key, category);
			CHECK(setting);
			return setting && Effects11UI::GetSettingAccess(*setting).editable;
		};
		CHECK(!editable("SKY", "AuroraBorealisCurve"));
		CHECK(!editable("SKY", "AuroraBorealisIntensity"));
		CHECK(!editable("SKY", "DisableWrongSkyMath"));
		CHECK(!editable("GAMEVOLUMETRICRAYS", "RangeFactor"));
		CHECK(!editable("GAMEVOLUMETRICRAYS", "DisableGameDithering"));
		CHECK(editable("SKY", "GradientIntensity"));
		CHECK(editable("GAMEVOLUMETRICRAYS", "Intensity"));
		CHECK(editable("GAMEVOLUMETRICRAYS", "Desaturation") && editable("GAMEVOLUMETRICRAYS", "ColorFilter"));
		const auto filter = settings.GetSettingID("ApplyFilter", "GAMEVOLUMETRICRAYS");
		settings.SetValue<bool>(filter, false);
		CHECK(!editable("GAMEVOLUMETRICRAYS", "Desaturation") && !editable("GAMEVOLUMETRICRAYS", "ColorFilter"));
		CHECK(editable("GAMEVOLUMETRICRAYS", "Intensity"));
		settings.SetValue<bool>(filter, true);

		auto& world = GetWorld();
		world.currentWeather = 0xAA;
		world.previousWeather = 0xBB;
		world.transition = 0.25f;
		world.hour = 10.0f;
		world.sunDirection = { 0.0f, 0.99875f, 0.05f };
		world.sunVisibility = 1.0f;
		auto& horizonColor = RE::Sky::GetSingleton()->skyColor[RE::TESWeather::kHorizon];
		horizonColor = { 0.1f, 0.2f, 0.3f };
		const auto publish = [](bool a_enableEffect) {
			BeginFrame(++frameNumber);
			WorldSettings::Publish(frameNumber, a_enableEffect, 4096.0f);
			return WorldSettings::Get();
		};

		// Halfway from sunrise to day, day weighs 0.5^0.6. A quarter into the change from dry to wet, the day value is 3; sunrise keeps the base 2.
		const auto exterior = publish(true);
		CHECK(Near(exterior->perFrame.AuroraCurve, 2.0f) && Near(exterior->perFrame.AuroraIntensity, 3.0f));
		CHECK(exterior->perFrame.GameVolumetricRaysDisableDithering == 1);
		// Exercise the same typed medium and intensity the engine callback receives.
		const auto checkRays = [&](const WorldSettings& state, float intensity, bool filtered) {
			RE::NVGodrays::MediumSettings medium{ { 1, 2, 3 }, { 3, 1, 2 }, { 2, 3, 1 }, .5f, -.25f };
			RE::NVGodrays::PostprocessSettings post{ 2 };
			state.ApplyGodrays(medium, post);
			const auto same = [](const RE::NiPoint3& v, float x, float y, float z) {
				return Near(v.x, x, 1e-5f) && Near(v.y, y, 1e-5f) && Near(v.z, z, 1e-5f);
			};
			CHECK(Near(post.intensity, intensity) && medium.phaseForward == .5f && medium.phaseBackward == -.25f);
			CHECK(filtered ? same(medium.airScatter, .75f, 2, .625f) : same(medium.airScatter, 1, 2, 3));
			CHECK(filtered ? same(medium.forwardScatter, 1.25f, 1.5f, .5f) : same(medium.forwardScatter, 3, 1, 2));
			CHECK(filtered ? same(medium.backScatter, 1, 2.5f, .375f) : same(medium.backScatter, 2, 3, 1));
		};
		checkRays(*exterior, 4.5f, true);
		auto rays = *exterior;
		rays.originalObjects = true;
		checkRays(rays, 2, false);
		rays.originalObjects = false;
		rays.interior = true;
		checkRays(rays, 4.5f, false);
		rays.godrayIntensity = 0;
		checkRays(rays, 2, false);
		rays.interior = false;
		rays.filterGodrays = false;
		checkRays(rays, 0, false);
		checkRays(WorldSettings{}, 2, false);
		CHECK(Near(settings.GetInterpolatedTimeOfDayValue("RangeFactor", "GAMEVOLUMETRICRAYS"), 2.5f));
		std::cout << "  exterior: sunrise " << exterior->timeOfDay1[1] << ", day " << exterior->timeOfDay1[2] << ", point light " << exterior->pointLighting.intensity << '\n';
		CHECK(exterior->enableEffect && exterior->frame == frameNumber);
		CHECK_MSG(Near({ exterior->timeOfDay1[0], exterior->timeOfDay1[1], exterior->timeOfDay1[2], exterior->timeOfDay1[3] }, Vector{ 0, 0.340246f, 0.659754f, 0 }), "Wrong exterior time of day.");
		CHECK_MSG(exterior->currentWeatherID == 0xAA && exterior->previousWeatherID == 0xBB && exterior->weatherBlend == 0.25f, "Wrong weather pair.");
		CHECK_MSG(Near(exterior->pointLighting.intensity, 2.659754f, 1e-4f) && Near(exterior->pointLighting.curve, 1.5f, 1e-4f) && Near(exterior->pointLighting.desaturation, 0.25f, 1e-4f), "Wrong point light settings.");

		// Check the member offsets within the shader's ENB block. ShaderABIChecks
		// verifies the position of that block against the staged HLSL.
		constexpr auto block = offsetof(cs::render::SharedFeatureDataCB, enbSettings);
		cs::render::SharedFeatureDataCB shared;
		const auto number = [&](std::size_t a_offset) {
			float value = 0.0f;
			std::memcpy(&value, reinterpret_cast<const std::byte*>(&shared) + block + a_offset, sizeof(value));
			return value;
		};
		const auto flag = [&](std::size_t a_offset) {
			std::uint32_t value = 0;
			std::memcpy(&value, reinterpret_cast<const std::byte*>(&shared) + block + a_offset, sizeof(value));
			return value;
		};
		const auto expect = [&](std::size_t a_offset, float a_expected, const char* a_field) {
			if (!Near(number(a_offset), a_expected, 1e-3f)) {
				std::cout << "  " << a_field << " is " << number(a_offset) << ", expected " << a_expected << '\n';
				FAIL(a_field);
			}
		};
		shared.enbSettings = exterior->perFrame;
		CHECK_MSG(flag(0) == 1 && flag(48) == 0 && flag(112) == 1 && flag(144) == 0 && flag(320) == 1 && flag(464) == 8, "Wrong switches or sample count.");
		expect(4, 2.0f, "ColorPow");
		expect(60, 0.25f, "ProceduralSunEdgeSoftness");
		expect(68, 0.5f, "ProceduralSunHaloIntensity");
		expect(84, 10.416667f, "ProceduralSunHaloFalloff");
		expect(88, 4096.0f, "ProceduralSunRadianceLimit");
		expect(156, 0.25f, "SkyScatteringAmount");
		expect(188, 0.08f, "SkyScatteringDustVolume");
		expect(200, 0.05f, "SkyScatteringSunDirection.z");
		expect(204, 0.75f, "SkyScatteringSunVisibility");
		expect(208, 8.0f, "SkyScatteringHorizonRange");
		expect(212, 25.0f, "SkyScatteringAtmosphereThickness");
		expect(276, 0.25f, "CloudsColorFilter.y");
		expect(296, 34.0f, "CloudsEdgeFadePower");
		expect(312, 3.0f, "SkyScaleMultiplier");
		expect(368, 0.5f, "StarsCurve");
		expect(456, 0.3f, "VolumetricRaysSkyColor.z");
		expect(160, 1.0f, "SkyScatteringColor.x");
		expect(164, 0.5f, "SkyScatteringColor.y");
		expect(168, 0.25f, "SkyScatteringColor.z");
		expect(176, 0.0f, "SkyScatteringDustTint.x");
		expect(180, 0.25f, "SkyScatteringDustTint.y");
		expect(184, 0.375f, "SkyScatteringDustTint.z");
		// No celestial mesh or game volumetric light is present in the fixture.
		for (const std::size_t offset : { 52u, 56u, 64u, 300u, 304u, 308u, 480u, 484u, 488u, 492u, 496u, 500u, 504u })
			CHECK_MSG(flag(offset) == 0, "A field without a source was published.");

		auto& sky = *RE::Sky::GetSingleton();
		auto& sunlight = sky.skyColor[RE::TESWeather::kSunlight];
		auto& highFog = sky.skyColor[RE::TESWeather::kFogHighNear];
		sunlight = { 0.5f, 0.25f, 0.0f };
		highFog = { 0.2f, 0.4f, 0.6f };
		exterior->ApplySky(sky, 2.0f, false, 0.0f);
		CHECK_MSG(Near(sunlight.r, 0.5f) && Near(sunlight.g, 0.125f), "Sunlight scale must be applied before the curve and removed afterwards.");
		CHECK_MSG(Near(horizonColor.b, 0.9f) && Near(highFog.g, 0.2f), "Sky gradient or high fog missed its grade.");
		sunlight = { 0.5f, 0.25f, 0.0f };
		exterior->ApplySky(sky, 0.0f, true, 1.0f);
		CHECK_MSG(Near(std::pow(sunlight.r, 2.2f), 3.0f * std::pow(0.25f, 2.2f), 1e-6f), "Sky Sync night sunlight needs the night grade even at midday.");
		const float nightRed = sunlight.r;
		WorldSettings{}.ApplySky(sky, 2.0f, false, 0.0f);
		CHECK_MSG(sunlight.r == nightRed, "An inactive preset changed the sky.");
		sunlight = {};
		highFog = {};
		horizonColor = { 0.1f, 0.2f, 0.3f };

		// Native Candy keeps the sky gradient when object processing is left to the game.
		const auto original = settings.GetSettingID("UseOriginalObjectsProcessing", "EFFECT");
		const auto enabled = settings.GetSettingID("Enable", "SKY");
		settings.SetValue<bool>(original, true);
		const auto saved = std::to_array(sky.skyColor);
		const auto checkGradient = [&](bool a_active, bool a_sky) {
			settings.SetValue<bool>(enabled, a_sky);
			auto state = *publish(a_active);
			CHECK(state.originalObjects == a_active && !state.perFrame.Enable && state.skyEnabled == a_sky);
			state.glare = state.sun.intensity = state.moon.intensity = 2.0f;
			std::ranges::fill(sky.skyColor, RE::NiColor{ 0.1f, 0.2f, 0.3f });
			state.ApplySky(sky, 2.0f, false, 0.0f);
			for (std::size_t i = 0; i < std::size(sky.skyColor); ++i) {
				const bool gradient = i == RE::TESWeather::kSkyUpper || i == RE::TESWeather::kSkyLower || i == RE::TESWeather::kHorizon;
				const float scale = a_active && a_sky && gradient ? 3.0f : 1.0f;
				const auto& c = sky.skyColor[i];
				CHECK_MSG(Near(c.r, 0.1f * scale) && Near(c.g, 0.2f * scale) && Near(c.b, 0.3f * scale), "Wrong sky colour with game object processing.");
			}
		};
		checkGradient(true, true);
		checkGradient(true, false);
		checkGradient(false, true);
		std::ranges::copy(saved, sky.skyColor);
		settings.SetValue<bool>(original, false);

		// A hidden sun is mirrored below the horizon. In a menu the values stay and the switches turn off.
		world.sunVisibility = 0.0f;
		shared.enbSettings = publish(false)->perFrame;
		CHECK_MSG(flag(0) == 0 && flag(112) == 0 && flag(320) == 0, "A disabled frame kept its switches.");
		expect(4, 2.0f, "ColorPow of a disabled frame");
		expect(200, -0.05f, "SkyScatteringSunDirection.z of a hidden sun");
		expect(204, 0.25f, "SkyScatteringSunVisibility of a hidden sun");
		expect(312, 1.0f, "SkyScaleMultiplier of a disabled frame");

		// Hour 10 is 9 hours from night and 3 from day. Interiors ignore the weather files by default.
		world.interior = true;
		const auto interior = publish(true);
		std::cout << "  interior: day " << interior->timeOfDay2[2] << ", night " << interior->timeOfDay2[3] << ", point light " << interior->pointLighting.intensity << '\n';
		CHECK_MSG(Near({ interior->timeOfDay2[0], interior->timeOfDay2[1], interior->timeOfDay2[2], interior->timeOfDay2[3] }, Vector{ 0, 0, 0.75f, 0.25f }), "Wrong interior time of day.");
		CHECK_MSG(Near(interior->pointLighting.intensity, 7.0f, 1e-4f), "Wrong interior point light settings.");
		CHECK_MSG(exterior->frame != interior->frame && Near(exterior->pointLighting.intensity, 2.659754f, 1e-4f), "Published settings changed after they were read.");

		WorldSettings::Clear();
		const auto cleared = WorldSettings::Get();
		const cs::render::ENBSettings neutral{};
		CHECK_MSG(!cleared->enableEffect && std::memcmp(&cleared->perFrame, &neutral, sizeof(neutral)) == 0, "A frame without a preset published settings.");

		horizonColor = {};
		RemovePreset("World");
		ResetWorld();
	}

	void TestShaderSyntax()
	{
		std::cout << "Shader syntax\n";
		ResetWorld();
		auto& effects = EffectManager::GetSingleton();
		const std::string effect = std::string(CommonFxh) + R"FX(
//#pragma uidefine(float AMOUNT < string UIName = "Amount"; > = 0.75)
#pragma uidefine(float AMOUNT < string UIName = "Amount"; > = 0.25) // was 0.5 (too bright)
/* #pragma uidefine(int OLD < string UIName = "Old"; > = 1)
#pragma exists("common.fxh", HAS_OLD)
*/ #pragma uidefine(int COUNT < string UIName = "Count"; string UIGroup = "a // b"; > = 2) /* (one)
two */
#pragma exists("enbeffect.fx", HAS_EFFECT) // always (here)
//#pragma exists("enbeffect.fx", HAS_NOTHING)
#pragma uidefine(int ESCAPED < string UIName = "Quote \" // inside"; > = 3)
#pragma uidefine(bool A < string UIName = "A"; > = false)
#pragma uidefine(bool B < string UIName = "B"; > = False)
#pragma uidefine(bool C < string UIName = "C"; > = TRUE)
#pragma uidefine(bool D < string UIName = "D"; > = true)
#pragma uidefine(bool E < string UIName = "E"; > = false)
#if defined(OLD) || defined(HAS_OLD) || defined(HAS_NOTHING) || !HAS_EFFECT || COUNT != 2 || ESCAPED != 3
#error Commented pragmas were read
#endif
float4 Base() : SV_Target { return float4(AMOUNT, (A + 2 * B + 4 * C + 8 * D + 16 * E) / 32.0, 0, 1); }
float4 Second() : SV_Target { return float4(0.5, TextureColor.Load(int3(0, 0, 0)).g, 0, 1); }
float4 Add() : SV_Target { return TextureColor.Load(int3(0, 0, 0)) + float4(0.125, 0, 0, 0); }
technique11 Blur <string UIName="Blur"; bool UIDefault=true;> { PASS(Base) }
technique11 Blur1 { PASS(Add) }
technique11 Blur2 <string UIName="Blur 2";> { PASS(Second) }
technique11 Blur21 { PASS(Add) }
technique11 Blur22 { PASS(Add) }
)FX";
		WritePreset("Syntax", "[GLOBAL]\nUseEffect=true\n", { { "enbeffect.fx", effect }, { "common.fxh", CommonFxh }, { "enbeffect.fx.ini", "[ENBEFFECT.FX]\nA=TRUE\nB=yes\nD=Off\nE=on\n" } });
		CHECK(Activate("Syntax"));
		PrintLog("  load: ");
		auto& stage = effects.enbEffect;
		for (const auto& error : stage.GetErrors())
			std::cout << "    " << error << '\n';
		CHECK_MSG(effects.IsPresetLoaded(), "A commented pragma broke the shader.");
		if (!effects.IsPresetLoaded())
			return;
		CHECK(!Labelled(stage, "Old") && Labelled(stage, "Count") && Labelled(stage, "Count")->intValue == 2);
		for (const auto& [name, value] : { std::pair{ "A", true }, { "B", true }, { "C", true }, { "D", false }, { "E", true } })
			CHECK_MSG(Labelled(stage, name) && Labelled(stage, name)->boolValue == value, name);

		const auto scene = Flat(8);
		auto pixel = First(Render(&scene));
		std::cout << "  Blur draws " << Text(pixel) << '\n';
		CHECK_MSG(Near(pixel.r, 0.375f) && Near(pixel.g, 23.0f / 32), "Bool words or a trailing comment gave the shader another value than the editor shows.");
		CHECK(stage.techniques.size() == 2 && stage.techniques["Blur"].size() == 2 && stage.techniques["Blur2"].size() == 3);
		stage.selectedTechniqueIndex = 1;
		pixel = First(Render(&scene));
		std::cout << "  Blur2 draws " << Text(pixel) << '\n';
		CHECK_MSG(Near(pixel.r, 0.75f), "A selectable technique whose name ends in a number did not draw.");

		// What Revert does before it reads the ini again: keys the ini leaves out go back to the shader's defaults.
		Labelled(stage, "Amount")->floatValue = 0.9f;
		Labelled(stage, "C")->boolValue = false;
		stage.RestoreDefaultValues();
		effects.Load();
		TakeLog();
		CHECK_MSG(stage.selectedTechniqueIndex == 0 && Labelled(stage, "Amount")->floatValue == 0.25f && Labelled(stage, "C")->boolValue && Labelled(stage, "A")->boolValue && !Labelled(stage, "D")->boolValue,
			"Revert kept an edit the ini has no key for.");
		RemovePreset("Syntax");
		ResetWorld();
	}

	// What the two dithers do to a flat image: Skyrim's 1/1023 in the colour correction, and the output copy's under EnableDithering.
	void TestDither()
	{
		std::cout << "Dither\n";
		ResetWorld();
		const std::string effect = std::string(CommonFxh) + "float4 P(float4 p : SV_Position) : SV_Target { return float4(TextureColor.Load(int3(p.xy, 0)).rgb, 1); }\ntechnique11 Draw { PASS(P) }\n";
		const auto scene = MakeTexture(64, 64, DXGI_FORMAT_R32G32B32A32_FLOAT, [](std::uint32_t, std::uint32_t) { return Pixel{ 0.5f, 0.5f, 0.5f, 1 }; });
		for (const bool dither : { false, true }) {
			WritePreset("Dither", std::string("[GLOBAL]\nUseEffect=true\n[EFFECT]\nEnableDithering=") + (dither ? "true" : "false") + "\n", { { "common.fxh", CommonFxh }, { "enbeffect.fx", effect } });
			CHECK(Activate("Dither"));
			TakeLog();
			const auto frame = Render(&scene);
			float low = 1, high = 0;
			std::size_t off = 0;
			for (const auto& pixel : frame.output.pixels) {
				low = std::min(low, pixel.r);
				high = std::max(high, pixel.r);
				off += pixel.r != 512.0f / 1023;
			}
			std::cout << "  EnableDithering=" << dither << ": flat 0.5 comes out between " << low * 1023 << "/1023 and " << high * 1023 << "/1023, "
					  << 100.0 * off / std::max<std::size_t>(1, frame.output.pixels.size()) << "% of pixels off 512/1023\n";
			if (!dither)
				PORT_DIFFERS(frame.drawn && high - low <= 2.01f / 1023 && off > 0,
					"H-009 colour correction dither. Earlier: a flat input stays flat. Port: Skyrim's colour correction adds up to 1/1023 "
					"of noise before the preset, also with EnableDithering=false.");
			else
				CHECK_MSG(frame.drawn && high - low > 2.0f / 1023, "EnableDithering did not dither the output copy.");
		}
		// FO4's cinematic scene is unsigned. A neutral correction must leave the
		// dark HDR values intact even when the final copy adds display dither.
		auto& effects = EffectManager::GetSingleton();
		auto& settings = SettingManager::GetSingleton();
		const auto dark = MakeTexture(33, 29, DXGI_FORMAT_R11G11B10_FLOAT, [](auto, auto) { return Pixel{ 0, .5f, 1.0f / 1024, 1 }; });
		const auto bright = MakeTexture(33, 29, DXGI_FORMAT_R11G11B10_FLOAT, [](auto, auto) { return Pixel{ 4, .25f, 1, 1 }; });
		const auto resized = MakeTexture(49, 31, DXGI_FORMAT_R11G11B10_FLOAT, [](auto, auto) { return Pixel{ .125f, .5f, 0, 1 }; });
		const auto signedScene = MakeTexture(49, 31, DXGI_FORMAT_R16G16B16A16_FLOAT, [](auto, auto) { return Pixel{ -.5f, .25f, -.125f, .75f }; });

		const auto checkScene = [&](const Texture& a_scene, Pixel a_expected, float a_tolerance = 0) {
			const auto frame = Render(&a_scene);
			const auto hdr = Read(&effects.textureOriginal);
			CHECK_MSG(frame.drawn && !hdr.pixels.empty() && std::ranges::all_of(hdr.pixels, [&](const Pixel& a_pixel) {
				return Near(a_pixel.r, a_expected.r, a_tolerance) && Near(a_pixel.g, a_expected.g, a_tolerance) &&
				       Near(a_pixel.b, a_expected.b, a_tolerance) && a_pixel.a == a_expected.a;
			}),
				"Cinematic colour correction changed the HDR scene.");
			return frame.output;
		};
		const auto checkPath = [&] {
			for (bool enabled : { false, true }) {
				settings.SetValue<bool>(effects.ids.enableDithering, enabled);
				const auto output = checkScene(dark, { 0, .5f, 1.0f / 1024, 1 });
				CHECK(output.width == 33 && output.height == 29);
				if (!output.pixels.empty()) {
					const auto [low, high] = std::ranges::minmax_element(output.pixels, {}, &Pixel::g);
					CHECK_MSG(enabled ? high->g - low->g > 2.0f / 1023 : high->g == low->g, "Cinematic output ignored EnableDithering.");
				}
				checkScene(bright, { 4, .25f, 1, 1 });
			}
			checkScene(resized, { .125f, .5f, 0, 1 });
			checkScene(signedScene, { .5f, .25f, .125f, .75f }, .0012f);
			// One step in either direction must not put a colour pattern back into black.
			for (float brightness : { .99f, 1.01f, 0.0f, 1.0f }) {
				settings.SetValue<float>(effects.ids.brightness, brightness);
				checkScene(dark, { 0, .5f * brightness, brightness / 1024, 1 }, brightness == 0.0f ? 0.0f : .00025f);
			}
			settings.SetValue<float>(effects.ids.gammaCurve, 1.01f);
			checkScene(dark, { 0, std::pow(.5f, 1.01f), std::pow(1.0f / 1024, 1.01f), 1 }, .00025f);
			settings.SetValue<float>(effects.ids.gammaCurve, 1.0f);
			checkScene(dark, { 0, .5f, 1.0f / 1024, 1 });
			settings.SetValue<float>(effects.ids.gammaCurve, 2.0f);
			checkScene(resized, { .015625f, .25f, 0, 1 }, .0012f);
			settings.SetValue<float>(effects.ids.gammaCurve, 1.0f);
			settings.SetValue<float>(effects.ids.brightness, 1.5f);
			checkScene(resized, { .1875f, .75f, 0, 1 }, .0012f);
			settings.SetValue<float>(effects.ids.brightness, 1.0f);
			checkScene(resized, { .125f, .5f, 0, 1 });
		};
		checkPath();
		if (effects.colorCorrectionComputeShader) {
			// A failed fallback shader must not disable manual correction on typed hardware.
			auto pixel = std::move(effects.colorCorrectionPixelShader);
			const REX::TScopeExit restore{ [&] { effects.colorCorrectionPixelShader = std::move(pixel); } };
			checkPath();
		}
		{
			auto compute = std::move(effects.colorCorrectionComputeShader);
			const REX::TScopeExit restore{ [&] { effects.colorCorrectionComputeShader = std::move(compute); } };
			CHECK(effects.colorCorrectionPixelShader);
			checkPath();
		}

		RemovePreset("Dither");
		ResetWorld();
	}

#include "Effects11PassTests.h"
#include "Effects11Replay.h"

	void TestDepthInputs()
	{
		ResetWorld();
		auto& effects = EffectManager::GetSingleton();
		auto& world = GetWorld();
		const auto scene = Flat(8);
		const auto sample = [](auto, auto) { return Pixel{ .75f, 0, 0, 1 }; };
		const auto depth = MakeTexture(8, 4, DXGI_FORMAT_R32_FLOAT, sample);
		const auto narrow = MakeTexture(7, 4, DXGI_FORMAT_R32_FLOAT, sample);
		const auto shortDepth = MakeTexture(8, 3, DXGI_FORMAT_R32_FLOAT, sample);

		const auto colour = std::string(CommonFxh) + R"(
Texture2D<float> TextureDepth;
float Wet <string UIName="Wet"; string Separation="ExteriorWeather";> = 0;
float4 Dry() : SV_Target { return float4(.125, 0, 0, 1); }
float4 WetPass() : SV_Target { return float4(TextureDepth.Load(int3(0,0,0)), Wet, 0, 1); }
technique11 Draw <string UIName="Draw";> { PASS(Dry) }
technique11 Draw1 <string UIBinding0="Wet";> { PASS(WetPass) }
)";
		WritePreset("WeatherDepth", "[GLOBAL]\nUseEffect=true\n[WEATHER]\nEnableMultipleWeathers=true\n",
			{ { "common.fxh", CommonFxh }, { "enbeffect.fx", colour },
				{ "_weatherlist.ini", "[WEATHER001]\nFileName=wet.ini\nWeatherIDs=AA\n[WEATHER002]\nFileName=dry.ini\nWeatherIDs=BB\n" },
				{ "wet.ini", "[ENBEFFECT.FX]\nWet=1\n" }, { "dry.ini", "[ENBEFFECT.FX]\nWet=0\n" } });
		CHECK(Activate("WeatherDepth"));
		world.currentWeather = world.previousWeather = 0xBB;
		CHECK_MSG(Near(First(Render(&scene)).r, .125f) && !effects.NeedsDepth(), "Dry weather requested depth.");
		world.currentWeather = 0xAA;
		world.transition = .25f;
		BeginFrame(++frameNumber);
		CHECK_MSG(effects.NeedsDepth(), "The newly active weather pass did not request depth.");
		const auto retry = [&](const Texture* a_depth) { return Render(&scene, a_depth, nullptr, nullptr, true); };
		CHECK_MSG(!retry(nullptr).drawn && !retry(&narrow).drawn && !retry(&shortDepth).drawn && !retry(&scene).drawn,
			"An absent, mismatched or non-canonical depth reached the effect.");
		const auto wet = retry(&depth);
		CHECK_MSG(wet.drawn && Near(First(wet).r, .75f) && Near(First(wet).g, .25f), "Same-frame retry lost the depth or weather blend.");
		CHECK_MSG(!retry(&narrow).drawn && retry(&depth).output == wet.output, "A cached frame bypassed depth validation or blocked a retry.");
		world.interior = true;
		const auto indoors = Render(&scene);
		CHECK_MSG(indoors.drawn && Near(First(indoors).r, .125f), "An exterior-only control still required depth indoors.");
		world.interior = false;
		CHECK_MSG(!Render(&scene).drawn && retry(&depth).drawn, "Returning outside did not reactivate the depth pass.");
		world.currentWeather = world.previousWeather = 0xBB;
		const auto dry = Render(&scene);
		CHECK_MSG(dry.drawn && Near(First(dry).r, .125f), "A disabled float binding kept the old depth requirement.");

		// A later preset may reuse any of the old host input names for a file, including one it did not ship.
		winrt::com_ptr<ID3DX11Effect> previous;
		previous.copy_from(effects.enbEffect.GetEffect());
		CHECK(TextureManager::GetSingleton().GetCommonTexture("RenderTarget64"));
		const std::string custom = R"(
float4 Vertex(float3 position : POSITION, float2 uv : TEXCOORD0) : SV_Position { return float4(position, 1); }
#define PASS(fn) pass P { SetVertexShader(CompileShader(vs_5_0, Vertex())); SetPixelShader(CompileShader(ps_5_0, fn())); }
Texture2D TextureColor <string ResourceName="lookup.dds";>;
Texture2D TextureDepth <string ResourceName="lookup.dds";>;
Texture2D RenderTarget64 <string ResourceName="lookup.dds";>;
Texture2D RenderTarget32 <string ResourceName="absent.dds";>;
float4 Fill() : SV_Target { return .875; }
float4 Show() : SV_Target
{
	return float4(RenderTarget64.Load(int3(0,0,0)).r, TextureDepth.Load(int3(0,0,0)).g,
		TextureColor.Load(int3(0,0,0)).b + RenderTarget32.Load(int3(0,0,0)).r, 1);
}
technique11 Draw <string UIName="Draw"; string RenderTarget="RenderTarget32";> { PASS(Fill) }
technique11 Draw1 { PASS(Show) }
)";
		WritePreset("ResourceAliases", "[GLOBAL]\nUseEffect=true\n", { { "enbeffect.fx", custom } });
		std::uint8_t texel[]{ 64, 128, 192, 255 };
		const DirectX::Image image{ 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, 4, 4, texel };
		CHECK_HR(DirectX::SaveToDDSFile(image, DirectX::DDS_FLAGS_NONE, (PresetRoot("ResourceAliases") / "enbseries/lookup.dds").c_str()));
		CHECK(Activate("ResourceAliases"));
		if (previous) {
			previous->AddRef();
			CHECK_MSG(previous->Release() == 1, "Depth reflection retained the previous effect on a preset switch.");
		}
		CHECK_MSG(!effects.NeedsDepth(), "A file called TextureDepth requested the game's depth.");
		const auto checkFiles = [](const Frame& a_frame) {
			const auto pixel = First(a_frame);
			CHECK_MSG(a_frame.drawn && Near(pixel.r, 64 / 255.f) && Near(pixel.g, 128 / 255.f) && Near(pixel.b, 192 / 255.f),
				"A host input replaced a file or supplied pixels for a missing ResourceName.");
		};
		checkFiles(retry(nullptr));
		const auto resized = Flat(13, .5f, 1, 7);
		checkFiles(Render(&resized, &depth));
		CHECK(Activate("WeatherDepth"));
		world.currentWeather = world.previousWeather = 0xAA;
		CHECK_MSG(!retry(nullptr).drawn && Near(First(retry(&depth)).r, .75f), "ResourceName survived the next reload.");
		RemovePreset("ResourceAliases");
		RemovePreset("WeatherDepth");
		ResetWorld();
	}

	// Stock presets on the same HDR ramp. REACTOR also exports the original stage comparisons.
	void RenderPresetImages(const std::string& a_name, const fs::path& a_source)
	{
		std::cout << a_name << " images\n";
		ResetWorld();
		auto& effects = EffectManager::GetSingleton();
		auto& settings = SettingManager::GetSingleton();
		const auto root = PresetRoot(a_name);
		const bool reactor = a_name == "REACTOR";
		if (!reactor) {
			if (!fs::is_regular_file(a_source / "enbseries.ini") || !fs::is_directory(a_source / "enbseries")) {
				FAIL("The supplied preset lacks enbseries.ini or its enbseries directory.");
				return;
			}
			fs::copy(a_source, root, fs::copy_options::recursive);
		}
		const auto before = HashTree(a_source);
		CHECK(HashTree(root) == before);
		const bool loaded = Activate(a_name);
		PrintLog("  load: ");
		if (!loaded || PresetManager::GetSingleton().GetActivePresetId() != a_name || !effects.IsPresetLoaded()) {
			FAIL("The requested preset did not load.");
			return;
		}
		CHECK(effects.GetFailedEffectCount() == 0);
		CHECK(settings.GetValue<bool>("UseEffect", "GLOBAL") && !effects.enbEffect.LeavesFrameToGame());
		constexpr std::uint32_t width = 128, height = 72;
		const auto scene = MakeTexture(width, height, DXGI_FORMAT_R32G32B32A32_FLOAT, [](std::uint32_t a_x, std::uint32_t a_y) {
			const float u = (a_x + 0.5f) / width, v = (a_y + 0.5f) / height;
			const bool light = a_x >= 96 && a_x < 104 && a_y >= 16 && a_y < 24;
			return Pixel{ light ? 6.0f : 0.05f + 0.9f * u, light ? 5.0f : 0.1f + 0.5f * v, light ? 4.0f : 0.6f - 0.5f * u * v, 1.0f };
		});
		const auto depth = MakeTexture(width, height, DXGI_FORMAT_R32_FLOAT, [](std::uint32_t a_x, std::uint32_t) {
			return Pixel{ 0.90f + 0.099f * (a_x + 0.5f) / width, 0, 0, 1 };
		});
		auto& world = GetWorld();
		world.currentWeather = 0x1B9FD;
		world.previousWeather = 0x1D670E;
		world.hour = 13.0f;
		world.camera.emplace();
		DirectX::XMStoreFloat4x4(&world.camera->Projection, DirectX::XMMatrixPerspectiveFovLH(1.2f, 16.0f / 9.0f, 15.0f, 300000.0f));
		world.frame.resets = static_cast<cs::render::ResetMask>(cs::render::ResetReason::kLoad);

		const auto bloom = Flat(width / 2, 0.05f, 1.0f, height / 2);
		const auto luminance = Flat(1, 0.18f, 1.0f, 1);
		const auto draw = [&] { return Render(&scene, &depth, &bloom, &luminance); };
		const auto frame = draw();
		PrintLog("  draw: ");
		CHECK(frame.drawn && Finite(frame.output) && frame.output.width == width && frame.output.height == height && Mean(frame.output).r > 0);
		std::cout << "  " << effects.enbEffect.GetImageTechnique() << " + " << effects.enbEffectPostPass.GetSelectedTechnique()
				  << ", mean " << Text(Mean(frame.output)) << '\n';
		CheckPresetLighting(a_name);
		Save(frame.output, reactor ? "final" : a_name);
		if (!reactor) {
			const auto stages = effects.AllEffects();
			CHECK(std::ranges::count_if(stages, [](const Effect* a_effect) { return a_effect->IsCompiled(); }) == 6);
			CHECK(effects.enbEffect.GetImageTechnique() == (a_name == "Spectrum" ? "ORIGINALPOSTPROCESS" : "Draw"));
			CHECK(effects.enbEffectPostPass.GetSelectedTechnique() == (a_name == "Candy" ? "Sharp" : "SweetFX"));
			if (a_name == "DECENT") {
				CHECK(effects.enbDepthOfField.GetImageTechnique() == "DOF" && effects.NeedsDepth());
				CHECK(effects.enbBloom.GetSelectedTechnique() == "MultiPassBloom" && effects.enbBloom.HasOutput());
				CHECK(settings.GetValue<bool>("EnableLens", "EFFECT") && effects.enbLens.GetSelectedTechnique().empty() && !effects.enbLens.HasOutput());
			}
			CHECK(settings.GetValue<bool>("EnablePostPassShader", "EFFECT"));
			settings.SetValue<bool>(settings.GetSettingID("EnablePostPassShader", "EFFECT"), false);
			const auto withoutPost = draw();
			CHECK(withoutPost.drawn && Finite(withoutPost.output) && Mean(withoutPost.output).r > 0 && MaxDifference(frame.output, withoutPost.output) > 2.0f / 1023);
			Save(withoutPost.output, a_name + "-effect");
			if (a_name == "DECENT") {
				// The DECENT 1.5.1 capture used the FX defaults for five controls.
				// Check both the editor values and the variables used for drawing.
				const auto overrideFile = UserOverrides(a_name);
				const auto checkFocus = [&](bool overridden) {
					auto& focus = effects.enbDepthOfField;
					const auto checkFloat = [&](const char* key, float expected) {
						const auto* control = Control(focus, key);
						CHECK_MSG(control && Near(control->floatValue, expected, 1e-5f), key);
						float value = 0;
						CHECK_MSG(control && control->effectVariable && SUCCEEDED(control->effectVariable->AsScalar()->GetFloat(&value)) && Near(value, expected, 1e-5f), key);
					};
					checkFloat("fADOF_AutofocusRadius", overridden ? 0.05f : 0.1f);
					checkFloat("fADOF_NearBlurCurve", overridden ? 1.0f : 5.0f);
					checkFloat("fADOF_HyperFocus", overridden ? 0.015f : 0.003f);
					checkFloat("fADOF_BokehIntensity", overridden ? 0.5f : 1.0f);
					checkFloat("fADOF_FarBlurCurve", 2.3f);
					const auto* vertices = Control(focus, "iADOF_ShapeVertices");
					const int count = overridden ? 6 : 9;
					CHECK(vertices && vertices->intValue == count);
					int value = 0;
					CHECK(vertices && vertices->effectVariable && SUCCEEDED(vertices->effectVariable->AsScalar()->GetInt(&value)) && value == count);
				};
				checkFocus(false);
				CHECK(!fs::exists(overrideFile));
				Write(overrideFile,
					"[ENBDEPTHOFFIELD.FX]\r\n"
					"DOF: Autofocus sample radius=0.05\r\nDOF: Near blur curve=1.0\r\n"
					"DOF: Hyperfocal depth distance=0.015\r\nDOF: Bokeh Intensity=0.5\r\n"
					"DOF: Bokeh shape vertices=6\r\n");
				CHECK(Activate(a_name));
				const auto corrected = draw();
				CHECK(corrected.drawn && Finite(corrected.output));
				checkFocus(true);
				CHECK(fs::remove(overrideFile));
				CHECK(Activate(a_name));
				const auto restored = draw();
				CHECK(restored.drawn && Finite(restored.output));
				checkFocus(false);
			}
			CHECK(HashTree(root) == before);
			RemovePreset(a_name);
			ResetWorld();
			return;
		}

		auto& textures = TextureManager::GetSingleton();
		Save(Read(textures.FindCommonTexture("TextureBloom")), "bloom");
		Save(Read(textures.FindCommonTexture("TextureLens")), "lens");
		auto* adaptation = effects.enbAdaptation.GetOutputSRV();
		Save(Read(textures.FindCommonTexture(adaptation == textures.FindCommonTexture("TextureAdaptation")->srv.get() ? "TextureAdaptation" : "TextureAdaptationSwap")), "adaptation");
		Save(Read(effects.textureOriginal.texture.get()), "depthoffield");

		// Each colour stage's result, by running the chain again with the later stages switched off.
		const auto off = [&](const char* a_key) { settings.SetValue<bool>(settings.GetSettingID(a_key, "EFFECT"), false); };
		off("EnablePostPassShader");
		Save(Render(&scene, &depth).output, "effect");
		off("EnableDepthOfField");
		Render(&scene, &depth);
		Save(Read(effects.textureOriginal.texture.get()), "prepass");
		off("EnablePrepass");
		Render(&scene, &depth);
		Save(Read(effects.textureOriginal.texture.get()), "corrected");
		CHECK(Activate("REACTOR"));
		TakeLog();
		ResetWorld();
	}
}

int main(int a_argc, char** a_argv)
{
	if (a_argc < 2) {
		std::cerr << "usage: Effects11Tests <staged shader directory> [image folder]\n";
		return 2;
	}
	// These third-party presets are optional. A requested preset must load from the supplied directory.
	const auto reactor = Environment(L"FO4CS_REACTOR");
	const bool hasReactor = !reactor.empty();
	if (hasReactor && (!fs::is_regular_file(reactor / "enbseries.ini") || !fs::is_directory(reactor / "enbseries"))) {
		std::cerr << "FO4CS_REACTOR lacks enbseries.ini or its enbseries directory.\n";
		return 2;
	}
	if (!hasReactor)
		std::cout << "FO4CS_REACTOR does not name a REACTOR preset: the REACTOR, preset switch and images tests are skipped.\n";
	if (a_argc > 2)
		renderFolder = a_argv[2];
	else
		renderFolder = Environment(L"FO4CS_E11_IMAGES");

	const auto presetImages = [](const wchar_t* a_key, const char* a_name) -> std::function<void()> {
		const auto source = Environment(a_key);
		if (source.empty())
			return {};
		return [source, a_name] { RenderPresetImages(a_name, source); };
	};
	const auto needsReactor = [&](std::function<void()> a_test) { return hasReactor ? std::move(a_test) : std::function<void()>(); };
	const std::pair<const char*, std::function<void()>> tests[]{
		{ "REACTOR", needsReactor([&] { TestReactor(reactor); }) },
		{ "synthetic", [] { TestSynthetic(); } },
		{ "pass outputs", [] { TestPassOutputs(); } },
		{ "weather list", [] { TestWeatherList(); } },
		{ "constant buffer uploads", [] { TestBufferUploads(); } },
		{ "preset clock", [] { TestPresetClock(); } },
		{ "tonemap inputs", [] { TestTonemapInputs(); } },
		{ "depth and cursor", [] { TestDepthAndCursor(); } },
		{ "bloom edges", [] { TestBloomEdges(); } },
		{ "stage inputs", [] { TestStageInputs(); } },
		{ "lens technique", [] { TestLensTechnique(); } },
		{ "overrides", [] { TestOverrides(); } },
		{ "histories", [] { TestHistory(); } },
		{ "stage histories", [] { TestStageHistory(); } },
		{ "draw failures", [] { TestDrawFailures(); } },
		{ "original input reload", [] { TestOriginalReload(); } },
		{ "controls", [] { TestControls(); } },
		{ "climate", [] { TestClimate(); } },
		{ "dither", [] { TestDither(); } },
		{ "pass inputs", [] { TestPassInputs(); } },
		{ "depth inputs", [] { TestDepthInputs(); } },
		{ "ini mapping", [] { TestIniMapping(); } },
		{ "compiled groups", [] { TestCompiledGroups(); } },
		{ "ini reader", [&] { TestIniReader(hasReactor ? reactor : fs::path()); } },
		{ "root FX", [] { TestRootEffects(); } },
		{ "unified presets", [] { TestUnifiedPresets(); } },
		{ "scene control", [] { TestSceneControl(); } },
		{ "pack rescan", [] { TestPackRescan(); } },
		{ "pack paths", [] { TestPackPaths(); } },
		{ "override retry", [] { TestOverrideRetry(); } },
		{ "missing preset INI", [] { TestMissingPresetIni(); } },
		{ "preset loading", [] { TestPresetLoading(); } },
		{ "weather files", [] { TestWeatherFiles(); } },
		{ "rain edits", [] { TestRainEdits(); } },
		{ "drop scene", [] { TestDropScene(); } },
		{ "world settings", [] { TestWorldSettings(); } },
		{ "sunlight gain", [] { TestSunlightGain(); } },
		{ "lighting settings", [] { TestLightingSettings(); } },
		{ "shader syntax", [] { TestShaderSyntax(); } },
		{ "preset switch", needsReactor([&] { TestSwitch(reactor); }) },
		{ "images", needsReactor([&] { RenderPresetImages("REACTOR", reactor); }) },
		{ "Candy", presetImages(L"FO4CS_CANDY", "Candy") },
		{ "Spectrum", presetImages(L"FO4CS_SPECTRUM", "Spectrum") },
		{ "DECENT", presetImages(L"FO4CS_DECENT", "DECENT") },
	};

	try {
		gameRoot = fs::canonical(ExecutableDirectory());
		// Delete only the fixture tree made by this target. A copied executable
		// must never treat a game install as its test directory.
		if (gameRoot.filename() != "Plugins" || gameRoot.parent_path().filename() != "F4SE" ||
			gameRoot.parent_path().parent_path().filename() != "Effects11Tests")
			throw std::runtime_error("Run Effects11Tests from its build directory");
		const auto data = gameRoot / "Data";
		const auto user = gameRoot.parent_path().parent_path() / "User";
		fs::remove_all(data);
		fs::remove_all(user);
		fs::remove_all(gameRoot / "CommunityShaders");
		fs::create_directories(data);
		fs::copy(a_argv[1], data / "Shaders", fs::copy_options::recursive);
		presetLibrary = data / "F4SE" / "Plugins" / "CommunityShaders" / "Effects11" / "Presets";
		fs::create_directories(presetLibrary);
		if (hasReactor)
			fs::copy(reactor, presetLibrary / "REACTOR", fs::copy_options::recursive);
		fs::current_path(gameRoot);
		GetWorld().userDirectory = user / "F4SE";
		if (const auto source = Environment(L"FO4CS_E11_REPLAY"); !source.empty()) {
			const auto name = Environment(L"FO4CS_E11_PRESET").string();
			const auto input = name == "Candy"    ? Environment(L"FO4CS_CANDY") :
			                   name == "Spectrum" ? Environment(L"FO4CS_SPECTRUM") :
			                   name == "DECENT"   ? Environment(L"FO4CS_DECENT") :
			                   name == "REACTOR"  ? reactor :
			                                        fs::path{};
			if (input.empty() || !fs::is_regular_file(input / "enbseries.ini"))
				throw std::runtime_error("No replay preset configured");
			const auto before = HashTree(input);
			if (name != "REACTOR")
				fs::copy(input, presetLibrary / name, fs::copy_options::recursive);
			if (HashTree(presetLibrary / name) != before)
				throw std::runtime_error("Replay preset copy differs from the source");
			RecordedFrame replay{ source };
			replay.Initialize();
			replay.Run(name);
			CHECK(HashTree(input) == before);
			WriteLog(gameRoot / "Effects11Tests.log");
			return cs::tests::failures || !UnmappedIds().empty() ? 1 : 0;
		}
		CreateEngine(1920, 1080);
		if (!hasReactor)
			EffectManager::GetSingleton().Initialize();
		ENBHelper::Update();
	} catch (const std::exception& error) {
		std::cerr << "Setup failed: " << error.what() << '\n';
		return 2;
	} catch (const winrt::hresult_error& error) {
		std::cerr << "Setup failed: HRESULT 0x" << std::hex << static_cast<std::uint32_t>(error.code()) << '\n';
		return 2;
	}

	for (const auto& [name, test] : tests) {
		if (!test)
			continue;
		const int before = cs::tests::failures;
		try {
			test();
		} catch (const std::exception& error) {
			std::cerr << "Unhandled exception in " << name << ": " << error.what() << '\n';
			++cs::tests::failures;
		} catch (const winrt::hresult_error& error) {
			std::cerr << "Unhandled HRESULT in " << name << ": 0x" << std::hex << static_cast<std::uint32_t>(error.code()) << std::dec << '\n';
			++cs::tests::failures;
		}
		std::cout << (cs::tests::failures == before ? "ok: " : "FAILED: ") << name << " (" << cs::tests::failures - before << " failed checks)\n";
		std::cout.flush();
	}
	WriteLog(gameRoot / "Effects11Tests.log");

	for (const auto id : UnmappedIds())
		FAIL(std::format("Address Library ID without a test object: {}", id));

	if (cs::tests::failures) {
		std::cerr << cs::tests::failures << " Effects11 test check(s) failed\n";
		return 1;
	}
	std::cout << "Effects11 tests passed, " << differences << " recorded differences from the earlier host\n";
	return 0;
}
