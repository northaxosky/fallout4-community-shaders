#pragma once

#include "GradingData.h"
#include "Telemetry/Telemetry.h"

#include <atomic>
#include <chrono>
#include <d3d11.h>
#include <filesystem>
#include <mutex>
#include <optional>
#include <winrt/base.h>

namespace cs::features::post_processing
{
	class Grading
	{
	public:
		explicit Grading(ID3D11Device* a_device);
		void Bind(ID3D11DeviceContext* a_context, const Settings& a_settings) noexcept;
		void CollectTelemetry(telemetry::Sink& a_sink) const;
		using Curves = std::array<std::array<float, 64>, 3>;
		std::optional<Curves> Preview();
		[[nodiscard]] bool CanLoadLut(const std::string& name) const;
		void Reload() noexcept { reload = true; }
		int LutType() const noexcept { return lutType.load(); }

	private:
		struct Volume
		{
			std::string name;
			std::filesystem::path source;
			std::filesystem::file_time_type modified{};
			winrt::com_ptr<ID3D11ShaderResourceView> view;
			settings::Float3 size{};
		};
		bool RefreshVolume(Volume& volume, const std::string& name, bool force) const;
		std::array<Volume, kLutCount> volumes;
		std::chrono::steady_clock::time_point nextProbe{};
		bool pixelLuts{};
		std::atomic_uint displayCount{}, finishingCount{}, volumeUpdates{};
		void ReadCurve(ID3D11DeviceContext* a_context) noexcept;
		winrt::com_ptr<ID3D11Texture3D> staging;
		std::mutex curveMutex;
		std::optional<Curves> curves;
		std::atomic_bool requested{};
		unsigned pending{}, displayed{};
		void Load(ID3D11DeviceContext* a_context, const std::string& a_path);
		winrt::com_ptr<ID3D11ComputeShader> shader;
		winrt::com_ptr<ID3D11UnorderedAccessView> output;
		winrt::com_ptr<ID3D11ShaderResourceView> lut, external;
		winrt::com_ptr<ID3D11Buffer> gradeBuffer, outputBuffer;
		std::optional<ColorCB> previous;
		std::optional<GradeOutput> lastOutput;
		std::string path;
		std::atomic_bool reload{};
		std::atomic_int lutType{ -1 };
		std::atomic<float> lutStrength{};
		std::atomic_uint generations{};
	};
}
