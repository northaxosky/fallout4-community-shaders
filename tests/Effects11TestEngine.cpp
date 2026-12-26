#include "Effects11TestEngine.h"

#include "Editor/Effects11Editor.h"

#include "RE/B/BGSLightingTemplate.h"
#include "RE/B/BGSLocation.h"
#include "RE/B/BSGraphics.h"
#include "RE/C/Calendar.h"
#include "RE/I/ImageSpaceManager.h"
#include "RE/P/PlayerCamera.h"
#include "RE/P/PlayerCharacter.h"
#include "RE/S/Sky.h"
#include "RE/T/TESObjectCELL.h"
#include "RE/T/TESWeather.h"
#include "RE/T/TESWorldSpace.h"
#include "Render/Annotation.h"
#include "Render/FrameProfiler.h"
#include "Utils/CSUtil.h"
#include "Utils/F4SEUserDirectory.h"
#include "World/GameTime.h"
#include "World/Sky.h"
#include "World/Weather.h"

#include <spdlog/sinks/base_sink.h>

#include <d3dcompiler.h>

#include <cstdio>
#include <fstream>
#include <mutex>
#include <unordered_map>

namespace
{
	using cs::tests::effects11::GetWorld;

	// Engine objects are zeroed storage of the real CommonLibF4 size; the chain reads them through CommonLibF4's own typed members.
	template <class T, int Tag = 0>
	T* Zeroed()
	{
		alignas(16) static std::byte storage[sizeof(T)]{};
		return reinterpret_cast<T*>(storage);
	}

	struct Relocations
	{
		std::unordered_map<std::uint64_t, std::uintptr_t> addresses;
		std::vector<std::uint64_t> unmapped;
		bool recording = false;
		std::uint64_t recorded = 0;
	};

	Relocations& Table()
	{
		static Relocations table;
		return table;
	}

	// An ID without a test object resolves here, so a pointer singleton reads as absent.
	alignas(16) std::byte absent[0x4000]{};

	void Map(const REL::VariantID& a_id, void* a_address)
	{
		auto& table = Table();
		table.recording = true;
		std::ignore = a_id.offset();
		table.recording = false;
		table.addresses[table.recorded] = reinterpret_cast<std::uintptr_t>(a_address);
	}

	RE::BSGraphics::RendererData* rendererData = nullptr;
	RE::ImageSpaceManager* imageSpaceManager = nullptr;
	RE::PlayerCamera* playerCamera = nullptr;
	RE::PlayerCharacter* player = nullptr;
	RE::Calendar* calendar = nullptr;

	RE::Sky* SkySingleton()
	{
		return Zeroed<RE::Sky>();
	}

	RE::BGSLocation* CellLocation(const RE::TESObjectCELL*)
	{
		const auto id = GetWorld().location;
		if (!id)
			return nullptr;
		auto* location = Zeroed<RE::BGSLocation>();
		location->formID = id;
		return location;
	}

	RE::BGSLocation* CurrentLocation(const RE::TESObjectREFR* a_ref)
	{
		const auto* cell = a_ref->GetParentCell();
		return cell ? CellLocation(cell) : nullptr;
	}

	RE::TESWorldSpace* CurrentWorldSpace(const RE::TESObjectREFR* a_ref)
	{
		const auto* cell = a_ref->GetParentCell();
		return cell ? cell->worldSpace : nullptr;
	}

	void UpdatePlayerCell()
	{
		auto& world = GetWorld();
		auto* actor = Zeroed<RE::PlayerCharacter>();
		player = actor;
		if (!world.hasCell) {
			actor->parentCell = nullptr;
			return;
		}
		auto* cell = Zeroed<RE::TESObjectCELL>();
		std::memset(static_cast<void*>(cell), 0, sizeof(RE::TESObjectCELL));
		if (world.interior) {
			cell->cellFlags.set(RE::TESObjectCELL::Flag::kInterior);
		} else if (world.worldSpace) {
			auto* worldSpace = Zeroed<RE::TESWorldSpace>();
			worldSpace->formID = world.worldSpace;
			cell->worldSpace = worldSpace;
		}
		if (world.lightingTemplate) {
			auto* lighting = Zeroed<RE::BGSLightingTemplate>();
			lighting->formID = world.lightingTemplate;
			cell->lightingTemplate = lighting;
		}
		actor->parentCell = cell;
	}

	class MemorySink final : public spdlog::sinks::base_sink<std::mutex>
	{
	public:
		std::vector<std::string> Take()
		{
			std::scoped_lock lock(mutex_);
			return std::exchange(lines, {});
		}

		std::vector<std::string> All()
		{
			std::scoped_lock lock(mutex_);
			return history;
		}

	protected:
		void sink_it_(const spdlog::details::log_msg& a_message) override
		{
			const auto level = spdlog::level::to_string_view(a_message.level);
			std::string line(level.data(), level.size());
			line += ' ';
			line.append(a_message.payload.data(), a_message.payload.size());
			lines.push_back(line);
			history.push_back(std::move(line));
		}

		void flush_() override {}

	private:
		std::vector<std::string> lines;
		std::vector<std::string> history;
	};

	std::shared_ptr<MemorySink> Sink()
	{
		static auto sink = std::make_shared<MemorySink>();
		return sink;
	}
}

// The test executable carries no Address Library; the IDs the chain resolves are the test objects mapped in CreateEngine.
REL::IDDB::IDDB() = default;

std::uint64_t REL::IDDB::offset(std::uint64_t a_id) const
{
	auto& table = Table();
	if (table.recording) {
		table.recorded = a_id;
		return 0;
	}
	const auto base = REX::FModule::GetExecutingModule().GetBaseAddress();
	if (const auto it = table.addresses.find(a_id); it != table.addresses.end())
		return it->second - base;
	table.unmapped.push_back(a_id);
	std::fprintf(stderr, "Address Library ID %llu has no test object.\n", static_cast<unsigned long long>(a_id));
	return reinterpret_cast<std::uintptr_t>(absent) - base;
}

namespace cs::tests::effects11
{
	World& GetWorld()
	{
		static World world;
		return world;
	}

	void CreateEngine(std::uint32_t a_screenWidth, std::uint32_t a_screenHeight, bool a_hardware)
	{
		auto& world = GetWorld();
		winrt::check_hresult(D3D11CreateDevice(nullptr, a_hardware ? D3D_DRIVER_TYPE_HARDWARE : D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr, 0,
			D3D11_SDK_VERSION, world.device.put(), nullptr, world.context.put()));

		rendererData = Zeroed<RE::BSGraphics::RendererData>();
		rendererData->device = reinterpret_cast<decltype(rendererData->device)>(world.device.get());
		rendererData->context = reinterpret_cast<decltype(rendererData->context)>(world.context.get());

		auto* state = Zeroed<RE::BSGraphics::State>();
		state->screenWidth = state->backBufferWidth = a_screenWidth;
		state->screenHeight = state->backBufferHeight = a_screenHeight;

		playerCamera = Zeroed<RE::PlayerCamera>();
		playerCamera->worldFOV = 70.0f;
		UpdatePlayerCell();

		Map(RE::ID::BSGraphics::GetRendererData, &rendererData);
		Map(RE::ID::BSGraphics::State::Singleton, state);
		Map(RE::ID::ImageSpaceManager::Singleton, &imageSpaceManager);
		Map(RE::ID::PlayerCamera::Singleton, &playerCamera);
		Map(RE::ID::PlayerCharacter::Singleton, &player);
		Map(RE::ID::Calendar::Singleton, &calendar);
		Map(RE::ID::Sky::Singleton, &SkySingleton);
		Map(RE::ID::TESObjectCELL::GetLocation, &CellLocation);
		Map(RE::ID::TESObjectREFR::GetCurrentLocation, &CurrentLocation);
		Map(RE::ID::TESObjectREFR::GetWorldSpace, &CurrentWorldSpace);
	}

	void SetEngineFrame(std::uint32_t a_frame)
	{
		Zeroed<RE::BSGraphics::State>()->frameCount = a_frame;
		GetWorld().frame.engineFrame = a_frame;
		if (GetWorld().camera)
			GetWorld().camera->frameCount = a_frame;
		UpdatePlayerCell();
	}

	void SetFieldOfView(float a_fieldOfView)
	{
		playerCamera->worldFOV = a_fieldOfView;
	}

	void SetImageSpace(const ImageSpace* a_data)
	{
		if (!a_data) {
			imageSpaceManager = nullptr;
			return;
		}
		imageSpaceManager = Zeroed<RE::ImageSpaceManager>();
		auto& base = imageSpaceManager->currentEOFData.baseData;
		base.hdrData.autoExposureMax = a_data->autoExposureMax;
		base.hdrData.autoExposureMin = a_data->autoExposureMin;
		base.hdrData.middleGray = a_data->middleGray;
		base.hdrData.tonemapE = a_data->tonemapE;
		base.hdrData.bloomThreshold = a_data->bloomThreshold;
		base.hdrData.bloomScale = a_data->bloomScale;
		base.cinematicData.saturation = a_data->saturation;
		base.cinematicData.brightness = a_data->brightness;
		base.cinematicData.contrast = a_data->contrast;
		base.tintData.amount = a_data->tintAmount;
		base.tintData.color.red = a_data->tint[0];
		base.tintData.color.green = a_data->tint[1];
		base.tintData.color.blue = a_data->tint[2];
		imageSpaceManager->currentEOFData.modData.fadeAmount = a_data->fadeAmount;
	}

	std::vector<std::string> TakeLog()
	{
		return Sink()->Take();
	}

	void WriteLog(const std::filesystem::path& a_path)
	{
		std::ofstream file(a_path, std::ios::binary);
		for (const auto& line : Sink()->All())
			file << line << '\n';
	}

	const std::vector<std::uint64_t>& UnmappedIds()
	{
		return Table().unmapped;
	}
}

namespace cs::log
{
	spdlog::logger* Get(const char*)
	{
		static spdlog::logger logger = [] {
			spdlog::logger result("effects11-tests", Sink());
			result.set_level(spdlog::level::trace);
			return result;
		}();
		return &logger;
	}
}

namespace cs::engine
{
	std::optional<WorldCameraRecord> GetCapturedWorldCameraRecord(std::optional<std::uint64_t> a_frame) noexcept
	{
		const auto& camera = GetWorld().camera;
		if (!camera || (a_frame && camera->frameCount != *a_frame))
			return std::nullopt;
		return camera;
	}

	WeatherSnapshot SnapshotWeather() noexcept
	{
		const auto& world = GetWorld();
		WeatherSnapshot snapshot;
		if (world.currentWeather) {
			auto* weather = Zeroed<RE::TESWeather, 0>();
			weather->formID = world.currentWeather;
			snapshot.current = weather;
		}
		if (world.previousWeather) {
			auto* weather = Zeroed<RE::TESWeather, 1>();
			weather->formID = world.previousWeather;
			snapshot.previous = weather;
		}
		snapshot.transitionPct = world.transition;
		return snapshot;
	}

	std::optional<float> GetGameHour()
	{
		return GetWorld().hour;
	}

	bool IsInterior() noexcept
	{
		return GetWorld().interior;
	}

	bool IsSkylessInterior() noexcept
	{
		return GetWorld().skylessInterior;
	}

	bool IsSkyHidden() noexcept
	{
		return GetWorld().skyHidden;
	}

	bool TryGetSunDiscDirectionWS(float& outX, float& outY, float& outZ) noexcept
	{
		const auto& direction = GetWorld().sunDirection;
		if (!direction)
			return false;
		outX = (*direction)[0];
		outY = (*direction)[1];
		outZ = (*direction)[2];
		return true;
	}

	float SunDiscVisibility() noexcept
	{
		return GetWorld().sunVisibility;
	}
}

namespace cs::render
{
	FrameState GetFrameState() noexcept
	{
		return GetWorld().frame;
	}

	RenderResolution GetRenderResolution() noexcept
	{
		return GetWorld().resolution;
	}

	namespace annotation
	{
		void SetName(ID3D11DeviceChild*, std::string_view) noexcept {}
		ScopedEvent::ScopedEvent(std::string_view, bool) noexcept {}
		ScopedEvent::~ScopedEvent() noexcept = default;
	}

	namespace profiling
	{
		Profiler& GetProfiler() noexcept
		{
			static Profiler profiler;
			return profiler;
		}

		bool BeginPass(std::string_view)
		{
			return false;
		}

		void EndPass() noexcept {}
	}
}

namespace cs::util
{
	// The plugin compiles through its shader cache; here the staged file is compiled directly.
	ID3D11DeviceChild* CompileShader(const wchar_t* a_filePath, const std::vector<std::pair<const char*, const char*>>& a_defines, const char* a_programType, const char* a_program)
	{
		std::vector<D3D_SHADER_MACRO> macros;
		for (const auto& [name, value] : a_defines)
			macros.push_back({ name, value });
		macros.push_back({ nullptr, nullptr });
		winrt::com_ptr<ID3DBlob> code, errors;
		if (FAILED(D3DCompileFromFile(a_filePath, macros.data(), D3D_COMPILE_STANDARD_FILE_INCLUDE, a_program, a_programType, 0, 0, code.put(), errors.put()))) {
			log::Get("")->error("Shader {} did not compile. {}", std::filesystem::path(a_filePath).string(),
				errors ? static_cast<const char*>(errors->GetBufferPointer()) : "");
			return nullptr;
		}
		auto* device = GetWorld().device.get();
		const std::string_view type = a_programType;
		if (type.starts_with("ps")) {
			ID3D11PixelShader* shader = nullptr;
			return SUCCEEDED(device->CreatePixelShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &shader)) ? shader : nullptr;
		}
		if (type.starts_with("vs")) {
			ID3D11VertexShader* shader = nullptr;
			return SUCCEEDED(device->CreateVertexShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &shader)) ? shader : nullptr;
		}
		ID3D11ComputeShader* shader = nullptr;
		return SUCCEEDED(device->CreateComputeShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &shader)) ? shader : nullptr;
	}

	namespace detail
	{
		void SetShaderName(ID3D11DeviceChild*, std::string_view) noexcept {}
	}

	std::filesystem::path F4SEUserDirectory()
	{
		return GetWorld().userDirectory;
	}
}

// The editor is DearModdingUI drawing code and is not part of the offline chain; the chain only asks whether it is open.
Effects11Editor& Effects11Editor::GetSingleton()
{
	static Effects11Editor editor;
	return editor;
}
