#pragma once

#include "Preset.h"

#include <Effects11/d3dx11effect.h>
#include <d3d11.h>
#include <winrt/base.h>

#include <format>
#include <memory>
#include <optional>
#include <source_location>
#include <stdexcept>

namespace cs::features::effects
{
	using View = ID3D11ShaderResourceView;

	// A rain draw cannot read the colour target it is blending into.
	class DropScene
	{
	public:
		bool Capture(ID3D11DeviceContext* a_context, View* a_source, UINT a_width, UINT a_height, std::uint64_t a_frame);
		View* Get(std::uint64_t a_frame) const { return _frame == a_frame ? _view.get() : nullptr; }

	private:
		winrt::com_ptr<ID3D11Texture2D> _texture;
		winrt::com_ptr<View> _view;
		std::uint64_t _frame = UINT64_MAX;
	};

	inline void CheckResult(HRESULT a_result, std::source_location a_location = std::source_location::current())
	{
		if (FAILED(a_result))
			throw std::runtime_error(std::format("Effects11 operation failed ({:#x}) at {}:{}.", static_cast<unsigned>(a_result), std::filesystem::path(a_location.file_name()).filename().string(), a_location.line()));
	}

	struct TargetSpec
	{
		const char* name;
		UINT size;
		DXGI_FORMAT format;
	};

	inline constexpr TargetSpec kSideTargets[]{
		{ "RenderTargetRGBA32", 0, DXGI_FORMAT_R8G8B8A8_UNORM },
		{ "RenderTargetRGBA64", 0, DXGI_FORMAT_R16G16B16A16_UNORM },
		{ "RenderTargetRGBA64F", 0, DXGI_FORMAT_R16G16B16A16_FLOAT },
		{ "RenderTargetR16F", 0, DXGI_FORMAT_R16_FLOAT },
		{ "RenderTargetR32F", 0, DXGI_FORMAT_R32_FLOAT },
		{ "RenderTargetRGB32F", 0, DXGI_FORMAT_R11G11B10_FLOAT },
		{ "RenderTarget1024", 1024, DXGI_FORMAT_R16G16B16A16_FLOAT },
		{ "RenderTarget512", 512, DXGI_FORMAT_R16G16B16A16_FLOAT },
		{ "RenderTarget256", 256, DXGI_FORMAT_R16G16B16A16_FLOAT },
		{ "RenderTarget128", 128, DXGI_FORMAT_R16G16B16A16_FLOAT },
		{ "RenderTarget64", 64, DXGI_FORMAT_R16G16B16A16_FLOAT },
		{ "RenderTarget32", 32, DXGI_FORMAT_R16G16B16A16_FLOAT },
		{ "RenderTarget16", 16, DXGI_FORMAT_R16G16B16A16_FLOAT }
	};

	struct Draw
	{
		ID3DX11EffectTechnique* technique;
		std::string target;
		std::vector<std::pair<std::string, bool>> bindings;
		std::vector<winrt::com_ptr<ID3D11InputLayout>> layouts;
		std::optional<std::size_t> output;
		std::vector<std::pair<std::size_t, ID3DX11EffectShaderResourceVariable*>> sideBindings;
		bool needsDepth = false;
	};

	struct Choice
	{
		std::string name;
		std::vector<Draw> draws;
	};

	struct Control
	{
		ID3DX11EffectVariable* variable;
		std::string name, key;
		D3D_SHADER_VARIABLE_TYPE type;
		unsigned columns;
		float low, high;
		bool compileTime, hidden, readOnly, components;
		float step;
		std::vector<std::string> options;
		void Store(Ini& a_changes, const std::string& a_file) const;
		void StoreVector(Ini& a_changes, const std::string& a_section, const Vector& a_values, unsigned a_mask) const;
		Vector Read(const Ini& a_values, const std::string& a_section, Vector a_default) const;
		std::string separation;
		Vector base{};
		std::map<unsigned, Vector> weather;
	};

	struct TimeGroup
	{
		ID3DX11EffectVariable* target;
		unsigned columns;
		bool exterior;
		Vector initial{};
		std::array<ID3DX11EffectVariable*, 7> inputs{};
	};

	struct Stage
	{
		Stage(ID3D11Device* a_device, const std::filesystem::path& a_path, const Ini& a_changes = {}, ColorCorrection a_correction = {},
			const std::map<unsigned, Ini>& a_weather = {});
		void Resource(const char* a_name, View* a_view) const;
		void Set(const char* a_name, const Vector& a_value) const;
		bool Enabled(const Draw& a_draw) const;
		void LoadWeather(const Preset& a_preset);
		void UpdateWeather(const Environment& a_env, bool a_interior) const;
		std::vector<TimeGroup> timeGroups;
		std::string file, warning;
		bool codeReused = false;
		winrt::com_ptr<ID3DX11Effect> effect;
		std::map<std::string, Draw> helpers;
		std::vector<Choice> choices;
		std::string techniqueLabel = "Technique";
		bool showTechniques = true;
		std::vector<Control> controls;
		std::size_t selected = 0;
		std::vector<std::pair<ID3DX11EffectVectorVariable*, std::size_t>> camera;
	};

	struct Surface
	{
		winrt::com_ptr<View> srv, mips, blurry;
		winrt::com_ptr<ID3D11RenderTargetView> rtv;
		UINT width, height;
	};

	class Host
	{
	public:
		Host(ID3D11Device* a_device, const std::filesystem::path& a_root,
			const std::filesystem::path& a_correction, const Ini& a_changes = {});
		bool NeedsDepth() const;
		View* RenderTonemap(ID3D11DeviceContext* a_context, View* a_depth, const Frame& a_frame, bool a_og);
		View* Render(ID3D11DeviceContext* a_context, View* a_scene, View* a_depth, const Frame& a_frame,
			View* a_bloom = nullptr, View* a_adaptation = nullptr);
		std::vector<Stage> stages;
		Preset preset;
		bool needsCamera = false;
		bool needsSun = false;

	private:
		Surface& Target(const std::string& a_key, UINT a_size = 0, DXGI_FORMAT a_format = DXGI_FORMAT_R16G16B16A16_FLOAT, UINT a_height = 0);
		View* GameBloom(View* a_input, const Vector& a_ratio);
		void DrawTechnique(const Stage& a_stage, const Draw& a_draw, Surface& a_output);
		Stage _correction;
		winrt::com_ptr<ID3D11Device> _device;
		winrt::com_ptr<ID3D11DeviceContext> _commands;
		winrt::com_ptr<ID3D11Buffer> _quad;
		winrt::com_ptr<ID3D11RasterizerState> _raster;
		std::map<std::string, Surface> _targets;
		// Map nodes stay at the same address until a resize clears the targets.
		std::array<Surface*, std::size(kSideTargets)> _sides{};
		UINT _width = 0, _height = 0;
		bool _swap = false;
		std::optional<std::uint32_t> _lastFrame;
		View* _lastOutput = nullptr;
	};

	// The editor remains usable even when a disabled or broken preset has no render host.
	struct Editor
	{
		Editor(const std::filesystem::path& a_root, const std::filesystem::path& a_file);
		void Apply(ID3D11Device* a_device, const std::filesystem::path& a_correction, bool a_save);
		void Reload(ID3D11Device* a_device, const std::filesystem::path& a_correction);
		void Revert(bool a_defaults);
		Vector EditValue(const Control& a_control, const std::string& a_file, const std::string& a_weather) const;
		bool Modified() const { return draft.sections != saved.sections; }
		std::filesystem::path root, file;
		Ini source, saved, draft;
		struct WeatherEntry
		{
			std::string label;
			Ini values;
		};
		std::map<std::string, WeatherEntry> weather;
		void ResetWeather(const std::string& a_section);
		std::unique_ptr<Host> host;
	};

	std::filesystem::path OverridePath(const std::filesystem::path& a_user, const std::filesystem::path& a_preset);
}
