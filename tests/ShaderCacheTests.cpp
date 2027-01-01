#ifndef NOMINMAX
#	define NOMINMAX
#endif

#include <Windows.h>
#include <d3d11.h>

#include "Check.h"
#include "DepthOfFieldShaders.h"
#include "Render/ShaderVariantCompilation.h"
#include "Render/ShaderVariantRecipe.h"
#include "Utils/ShaderCache/CacheRecord.h"
#include "Utils/ShaderCache/CacheStorage.h"
#include "Utils/ShaderCache/CompilerIdentity.h"
#include "Utils/ShaderCache/ShaderCache.h"
#include "Utils/ShaderCompile.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <barrier>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace
{
	using namespace cs::shader_cache;

	void CheckDisposition(
		const ShaderCacheOutcome& a_outcome,
		CacheDisposition a_expected,
		std::string_view a_message)
	{
		if (a_outcome.disposition != a_expected) {
			FAIL(
				std::string(a_message) + ": expected " + DescribeDisposition(a_expected) + ", got " + DescribeDisposition(a_outcome.disposition));
		}
	}

	class Workspace
	{
	public:
		explicit Workspace(std::string_view a_name)
		{
			static std::atomic<unsigned> counter{ 0 };
			_root = std::filesystem::temp_directory_path() / ("fo4cs-shader-cache-" + std::string(a_name) + "-" + std::to_string(counter.fetch_add(1)));
			std::filesystem::remove_all(_root);
			std::filesystem::create_directories(Sources() / "Sub");
			std::filesystem::create_directories(CacheRoot());
		}

		~Workspace()
		{
			std::error_code error;
			std::filesystem::remove_all(_root, error);
		}

		[[nodiscard]] std::filesystem::path Root() const { return _root; }
		[[nodiscard]] std::filesystem::path Sources() const { return _root / "Shaders"; }
		[[nodiscard]] std::filesystem::path CacheRoot() const { return _root / "Cache"; }
		[[nodiscard]] ShaderCacheOptions Options() const { return { CacheRoot() }; }

		void Write(
			const std::filesystem::path& a_relative,
			std::string_view a_text) const
		{
			const auto path = Sources() / a_relative;
			std::filesystem::create_directories(path.parent_path());
			std::ofstream file(path, std::ios::binary | std::ios::trunc);
			file.write(a_text.data(), static_cast<std::streamsize>(a_text.size()));
		}

		void WriteDefaultTree() const
		{
			Write("Root.hlsl", R"(#include "Sub/Wrapper.hlsli"
float4 main() : SV_Target { return Wrapped(); }
)");
			Write("Sub/Wrapper.hlsli", R"(#include "Shared.hlsli"
float4 Wrapped() { return SharedValue(); }
)");
			Write("Shared.hlsli", R"(float4 SharedValue()
{
#ifdef TINT
	return float4(0.25, 0.5, 0.75, 1.0);
#else
	return float4(1.0, 0.0, 0.0, 1.0);
#endif
}
)");
		}

		[[nodiscard]] ShaderRecipe Recipe() const
		{
			ShaderRecipe recipe;
			recipe.source = Sources() / "Root.hlsl";
			recipe.includeRoots.push_back(Sources());
			recipe.entryPoint = "main";
			recipe.profile = "ps_5_0";
			recipe.stage = ShaderCacheStage::kPixel;
			return recipe;
		}

	private:
		std::filesystem::path _root;
	};

	void WriteAll(
		const std::filesystem::path& a_path,
		const std::vector<std::uint8_t>& a_bytes)
	{
		std::ofstream file(a_path, std::ios::binary | std::ios::trunc);
		file.write(
			reinterpret_cast<const char*>(a_bytes.data()),
			static_cast<std::streamsize>(a_bytes.size()));
	}

	std::vector<std::uint8_t> ReadAll(const std::filesystem::path& a_path)
	{
		std::vector<std::uint8_t> bytes;
		ReadFileBytes(a_path, kMaxRecordBytes, bytes);
		return bytes;
	}

	std::vector<std::uint8_t> CompileDirect(const ShaderRecipe& a_recipe)
	{
		std::vector<std::pair<const char*, const char*>> defines;
		for (const auto& [name, value] : a_recipe.defines)
			defines.emplace_back(name.c_str(), value.c_str());

		std::string error;
		const auto blob = cs::util::CompileShaderToBlob(
			a_recipe.source.c_str(),
			defines,
			a_recipe.profile.c_str(),
			a_recipe.entryPoint.c_str(),
			a_recipe.flags1,
			&error,
			a_recipe.includeRoots.front());
		if (!blob) {
			FAIL("direct compilation failed: " + error);
			return {};
		}
		const auto* begin =
			static_cast<const std::uint8_t*>(blob->GetBufferPointer());
		return { begin, begin + blob->GetBufferSize() };
	}

	struct PrimedCache
	{
		ShaderCacheOutcome cold;
		std::vector<std::uint8_t> record;
	};

	PrimedCache Prime(const Workspace& a_workspace, const ShaderRecipe& a_recipe)
	{
		PrimedCache primed;
		primed.cold = LoadOrCompileShader(a_recipe, a_workspace.Options());
		CHECK_MSG(
			primed.cold.succeeded && primed.cold.origin == CompileOrigin::kFreshCompile && primed.cold.recordWritten,
			"cold compile must succeed and publish");
		const auto warm = LoadOrCompileShader(a_recipe, a_workspace.Options());
		CheckDisposition(warm, CacheDisposition::kHit, "second compile must hit");
		CHECK_MSG(warm.bytecode == primed.cold.bytecode, "cache hit must preserve bytecode");
		primed.record = ReadAll(primed.cold.recordPath);
		CHECK_MSG(!primed.record.empty(), "published record must be readable");
		return primed;
	}

	void TestHitAndInvalidation()
	{
		Workspace workspace("hit-invalidation");
		workspace.WriteDefaultTree();
		workspace.Write("Sub/Shared.hlsli", "#error Includes must resolve from the shader root\n");
		auto recipe = workspace.Recipe();
		const auto primed = Prime(workspace, recipe);
		CHECK_MSG(
			primed.cold.bytecode == CompileDirect(recipe),
			"cache output must match direct compilation");

		auto tinted = recipe;
		tinted.defines.emplace_back("TINT", "1");
		const auto tintedCold =
			LoadOrCompileShader(tinted, workspace.Options());
		CHECK_MSG(
			tintedCold.succeeded && tintedCold.recordPath != primed.cold.recordPath && tintedCold.bytecode != primed.cold.bytecode,
			"defines must address and compile distinct variants");

		workspace.Write("Root.hlsl", R"(#include "Sub/Wrapper.hlsli"
float4 main() : SV_Target { return Wrapped() * 0.5; }
)");
		const auto rootStale =
			LoadOrCompileShader(recipe, workspace.Options());
		CheckDisposition(
			rootStale,
			CacheDisposition::kStale,
			"root edits must invalidate the record");
		CHECK_MSG(
			rootStale.succeeded && rootStale.bytecode != primed.cold.bytecode,
			"root edits must return recompiled bytecode");

		workspace.Write("Shared.hlsli", R"(float4 SharedValue()
{
	return float4(0.0, 0.0, 1.0, 1.0);
}
)");
		const auto includeStale =
			LoadOrCompileShader(recipe, workspace.Options());
		CheckDisposition(
			includeStale,
			CacheDisposition::kStale,
			"transitive include edits must invalidate the record");
		CHECK_MSG(
			includeStale.succeeded && includeStale.bytecode != rootStale.bytecode,
			"transitive include edits must return recompiled bytecode");

		const auto forced = LoadOrCompileShader(
			recipe, workspace.Options(), CacheMode::kRecompile);
		CHECK_MSG(
			forced.succeeded && forced.disposition == CacheDisposition::kBypassed && forced.recordWritten && forced.bytecode == includeStale.bytecode,
			"recompile mode must bypass and republish the cache");

		workspace.Write("Root.hlsl", "this is not HLSL\n");
		auto broken = recipe;
		broken.defines.emplace_back("BROKEN", "1");
		const auto failed = LoadOrCompileShader(broken, workspace.Options());
		CHECK_MSG(
			!failed.succeeded && !failed.recordWritten && !std::filesystem::exists(failed.recordPath),
			"failed compilation must publish no cache artifact");
	}

	void TestIdenticalTextSharesBytecode()
	{
		Workspace workspace("identical-text");
		workspace.WriteDefaultTree();
		const auto recipe = workspace.Recipe();
		const auto primed = Prime(workspace, recipe);
		const auto reuses = [&](const ShaderRecipe& a_recipe, CacheDisposition a_expected, std::string_view a_message) {
			const auto before = GetShaderCacheCounters().reused;
			const auto outcome = LoadOrCompileShader(a_recipe, workspace.Options());
			CheckDisposition(outcome, a_expected, a_message);
			CHECK_MSG(
				outcome.succeeded && outcome.recordWritten && outcome.bytecode == primed.cold.bytecode && GetShaderCacheCounters().reused == before + 1,
				std::string(a_message));
		};

		auto unread = recipe;
		unread.defines.emplace_back("UNREAD", "1");
		reuses(unread, CacheDisposition::kAbsent, "a define the source never reads must reuse the bytecode");

		Workspace copy("identical-text-copy");
		copy.WriteDefaultTree();
		reuses(copy.Recipe(), CacheDisposition::kAbsent, "the same tree in another folder must reuse the bytecode");

		workspace.Write("Sub/Wrapper.hlsli", R"(// A new comment shifts every line.
#include "Shared.hlsli"

float4 Wrapped() { return SharedValue(); }
)");
		reuses(recipe, CacheDisposition::kStale, "a comment edit must reuse the bytecode");

		for (const auto& entry : std::filesystem::recursive_directory_iterator(workspace.CacheRoot())) {
			if (entry.is_regular_file() && entry.path() != primed.cold.recordPath)
				std::filesystem::remove(entry.path());
		}
		const auto trimmed = LoadOrCompileShader(recipe, workspace.Options());
		CHECK_MSG(
			trimmed.succeeded && trimmed.origin == CompileOrigin::kFreshCompile && trimmed.bytecode == primed.cold.bytecode,
			"a record whose bytecode was trimmed must recompile");

		workspace.Write("Sub/Wrapper.hlsli", "float4 Wrapped() { return Missing; }\n");
		const auto broken = LoadOrCompileShader(recipe, workspace.Options());
		CHECK_MSG(
			!broken.succeeded && broken.error.find("Wrapper.hlsli(1,27") != std::string::npos,
			"a compile error must name the original file and column: " + broken.error);
	}

	void TestDebugCompileSeparatesCache()
	{
		Workspace workspace("debug-compile");
		workspace.WriteDefaultTree();
		const auto release = workspace.Recipe();
		const auto primed = Prime(workspace, release);

		auto debug = release;
		SetDebugCompile(DebugCompile::kOptimized);
		ApplyDebugCompile(debug);
		SetDebugCompile(DebugCompile::kOff);
		const auto debugCold = LoadOrCompileShader(debug, workspace.Options());
		CHECK_MSG(
			debugCold.succeeded && debugCold.recordPath != primed.cold.recordPath && debugCold.bytecode != primed.cold.bytecode,
			"debug compiles must not share a record with optimized ones");
	}

	void TestCompilerIdentityReset()
	{
		Workspace workspace("identity-reset");
		const auto root = workspace.CacheRoot();
		const auto module = workspace.Root() / "D3DCompiler_47.dll";
		const auto oldIdentity = MakeVersionCompilerIdentity(
			module, 4'669'440, { 10, 0, 26'100, 9'168 });
		const auto newIdentity = MakeVersionCompilerIdentity(
			module, 4'669'440, { 10, 0, 26'100, 9'278 });

		const auto initialized =
			SynchronizeCacheIdentity(root, oldIdentity, kRecordSchemaVersion);
		CHECK_MSG(
			initialized.firstRun && !initialized.reset && initialized.error.empty(),
			"first identity must initialize without a reset");

		const auto record = root / "ps" / "record.fxc";
		std::filesystem::create_directories(record.parent_path());
		WriteAll(record, { 1, 2, 3, 4 });
		const auto changed =
			SynchronizeCacheIdentity(root, newIdentity, kRecordSchemaVersion);
		CHECK_MSG(
			changed.reset && changed.error.empty() && !std::filesystem::exists(record),
			"compiler replacement must discard incompatible records");
	}

	void TestCorruptRecord()
	{
		Workspace workspace("corrupt");
		workspace.WriteDefaultTree();
		const auto recipe = workspace.Recipe();
		const auto primed = Prime(workspace, recipe);

		auto corrupted = primed.record;
		corrupted.front() ^= 0xFF;
		WriteAll(primed.cold.recordPath, corrupted);

		const auto repaired =
			LoadOrCompileShader(recipe, workspace.Options());
		CheckDisposition(
			repaired,
			CacheDisposition::kRejected,
			"corrupt records must fall through");
		CHECK_MSG(
			repaired.succeeded && repaired.recordWritten && repaired.bytecode == primed.cold.bytecode,
			"corrupt records must recompile and republish");
		CheckDisposition(
			LoadOrCompileShader(recipe, workspace.Options()),
			CacheDisposition::kHit,
			"repaired records must hit");
	}

	void TestConcurrentWriters()
	{
		Workspace workspace("concurrent-writers");
		workspace.WriteDefaultTree();
		const auto primed = Prime(workspace, workspace.Recipe());

		ShaderCacheRecord record;
		if (ParseShaderCacheRecord(primed.record, record) != RecordStatus::kOk) {
			FAIL("pristine record must parse");
			return;
		}

		constexpr int writers = 4;
		constexpr int rounds = 16;
		std::vector<std::vector<std::uint8_t>> encoded(writers);
		for (int index = 0; index < writers; ++index) {
			auto variant = record;
			variant.contentDigest.bytes.back() = static_cast<std::uint8_t>(index);
			CHECK_MSG(
				SerializeShaderCacheRecord(variant, encoded[index]),
				"writer record must serialize");
		}
		WriteAll(primed.cold.recordPath, encoded.front());

		std::barrier start(writers + 1);
		std::atomic<bool> running{ true };
		std::atomic<int> acceptedForeign{ 0 };
		std::vector<std::thread> threads;
		for (int index = 0; index < writers; ++index) {
			threads.emplace_back([&, index] {
				start.arrive_and_wait();
				for (int round = 0; round < rounds; ++round) {
					std::string error;
					WriteRecord(primed.cold.recordPath, encoded[index], error);
				}
			});
		}
		// torn reads are expected; accepting anything but a whole writer record is not
		std::thread reader([&] {
			start.arrive_and_wait();
			while (running.load()) {
				const auto bytes = ReadAll(primed.cold.recordPath);
				ShaderCacheRecord seen;
				if (!bytes.empty() && ParseShaderCacheRecord(bytes, seen) == RecordStatus::kOk && std::ranges::find(encoded, bytes) == encoded.end()) {
					++acceptedForeign;
				}
			}
		});
		for (auto& thread : threads)
			thread.join();
		running.store(false);
		reader.join();

		const auto finalBytes = ReadAll(primed.cold.recordPath);
		CHECK_MSG(
			acceptedForeign.load() == 0 && std::ranges::find(encoded, finalBytes) != encoded.end(),
			"concurrent writers must never yield an accepted partial record");
	}

	// The gate only pins when the in-flight compile finishes; the compile itself goes through the real cache.
	class CompilerGate
	{
	public:
		void Enter()
		{
			std::unique_lock lock(_mutex);
			_entered = true;
			_condition.notify_all();
			_condition.wait(lock, [&] { return _released; });
		}

		void WaitEntered()
		{
			std::unique_lock lock(_mutex);
			if (!_condition.wait_for(lock, std::chrono::seconds(10), [&] { return _entered; }))
				FAIL("compiler did not reach the gate");
		}

		void Release()
		{
			{
				std::scoped_lock lock(_mutex);
				_released = true;
			}
			_condition.notify_all();
		}

	private:
		std::mutex _mutex;
		std::condition_variable _condition;
		bool _entered = false;
		bool _released = false;
	};

	winrt::com_ptr<ID3D11Device> CreateWarpDevice()
	{
		winrt::com_ptr<ID3D11Device> device;
		const D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
		if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, &level, 1, D3D11_SDK_VERSION, device.put(), nullptr, nullptr)))
			return nullptr;
		return device;
	}

	struct VariantFixture
	{
		explicit VariantFixture(std::string_view a_name, std::size_t a_workers = 1) :
			workspace(a_name)
		{
			workspace.WriteDefaultTree();
			device = CreateWarpDevice();
			cache = cs::engine::CreateAsyncShaderVariantCompilationCache(
				[this](cs::engine::ShaderVariantCompilationRequest a_request) {
					attempts.fetch_add(1);
					{
						std::scoped_lock lock(orderMutex);
						order.push_back(a_request.defines.front().second);
					}
					gate.Enter();
					cs::engine::ShaderVariantCompilationOutput output;
					const auto outcome = LoadOrCompileShader(workspace.Recipe(), workspace.Options());
					winrt::com_ptr<ID3D11PixelShader> shader;
					if (outcome.succeeded && SUCCEEDED(a_request.device->CreatePixelShader(outcome.bytecode.data(), outcome.bytecode.size(), nullptr, shader.put())))
						shader->QueryInterface(IID_PPV_ARGS(output.shader.put()));
					output.samplers.declared = 0x6000;
					finished.store(true);
					return output;
				},
				a_workers);
		}

		cs::engine::ShaderVariantCompilationRequest Request(std::string_view a_tag) const
		{
			cs::engine::ShaderVariantCompilationRequest request;
			request.device = device;
			request.sourcePath = workspace.Sources() / "Root.hlsl";
			request.entryPoint = "main";
			request.profile = "ps_5_0";
			request.defines = { { "TAG", std::string(a_tag) } };
			return request;
		}

		Workspace workspace;
		winrt::com_ptr<ID3D11Device> device;
		CompilerGate gate;
		std::atomic<unsigned> attempts{ 0 };
		std::atomic<bool> finished{ false };
		std::mutex orderMutex;
		std::vector<std::string> order;
		std::shared_ptr<cs::engine::ShaderVariantCompilationCache> cache;
	};

	bool WaitForState(const std::shared_ptr<cs::engine::ShaderVariantCompilationHandle>& a_handle, cs::engine::ShaderVariantCompilationState a_state)
	{
		const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
		while (a_handle->GetState() != a_state && std::chrono::steady_clock::now() < deadline)
			std::this_thread::yield();
		return a_handle->GetState() == a_state;
	}

	void TestVariantCompilationCoalescesAndPublishes()
	{
		using namespace cs::engine;
		VariantFixture fixture("variant-coalesce", 2);
		if (!fixture.device) {
			FAIL("could not create WARP device");
			return;
		}

		constexpr std::size_t requesterCount = 12;
		std::barrier start(static_cast<std::ptrdiff_t>(requesterCount));
		std::array<std::shared_ptr<ShaderVariantCompilationHandle>, requesterCount> handles;
		{
			std::vector<std::jthread> requesters;
			for (std::size_t index = 0; index < requesterCount; ++index) {
				requesters.emplace_back([&, index] {
					start.arrive_and_wait();
					handles[index] = fixture.cache->Request(fixture.Request("A"));
				});
			}
		}
		fixture.gate.WaitEntered();
		CHECK_MSG(
			std::ranges::all_of(handles, [&](const auto& handle) { return handle == handles.front(); }) && fixture.attempts.load() == 1,
			"concurrent requests must coalesce to one handle and one compile");
		CHECK_MSG(
			handles.front()->GetState() == ShaderVariantCompilationState::kPending && !handles.front()->Acquire(),
			"pending compilation must neither block nor return a shader");

		fixture.gate.Release();
		CHECK_MSG(
			WaitForState(handles.front(), ShaderVariantCompilationState::kReady) && !!handles.front()->Acquire() && handles.front()->GetSamplerUse().declared == 0x6000,
			"completed compilation must publish its shader and sampler usage");
	}

	void TestVariantCompilationDemandPromotes()
	{
		using namespace cs::engine;
		VariantFixture fixture("variant-demand");
		if (!fixture.device) {
			FAIL("could not create WARP device");
			return;
		}

		const auto inflight = fixture.cache->Request(fixture.Request("A"));
		const auto first = fixture.cache->Request(fixture.Request("B"));
		const auto second = fixture.cache->Request(fixture.Request("C"));
		const auto third = fixture.cache->Request(fixture.Request("D"));
		fixture.gate.WaitEntered();
		fixture.cache->Demand(third);
		// A running or already promoted handle must not be requeued.
		fixture.cache->Demand(inflight);
		fixture.cache->Demand(third);
		fixture.gate.Release();
		CHECK_MSG(
			WaitForState(first, ShaderVariantCompilationState::kReady) && WaitForState(second, ShaderVariantCompilationState::kReady) && WaitForState(third, ShaderVariantCompilationState::kReady),
			"every queued compilation must still complete after promotion");
		std::scoped_lock lock(fixture.orderMutex);
		CHECK_MSG(
			fixture.order == (std::vector<std::string>{ "A", "D", "B", "C" }),
			"a demanded compilation must run ahead of earlier queued ones");
	}

	void TestVariantCompilationConcurrency()
	{
		using namespace cs::engine;
		VariantFixture fixture("variant-concurrency", 2);
		if (!fixture.device) {
			FAIL("could not create WARP device");
			return;
		}

		fixture.cache->SetConcurrency(1);
		const auto first = fixture.cache->Request(fixture.Request("A"));
		const auto second = fixture.cache->Request(fixture.Request("B"));
		fixture.gate.WaitEntered();
		std::this_thread::sleep_for(std::chrono::milliseconds(100));
		CHECK_MSG(fixture.attempts.load() == 1, "an idle worker must not exceed the concurrency limit");

		// The gate holds the first compile; only the raise can start the second.
		fixture.cache->SetConcurrency(2);
		const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
		while (fixture.attempts.load() != 2 && std::chrono::steady_clock::now() < deadline)
			std::this_thread::yield();
		CHECK_MSG(fixture.attempts.load() == 2, "raising the limit must wake a waiting worker");
		fixture.gate.Release();
		CHECK_MSG(
			WaitForState(first, ShaderVariantCompilationState::kReady) && WaitForState(second, ShaderVariantCompilationState::kReady),
			"both compilations must complete");
	}

	void TestVariantCompilationSafeShutdown()
	{
		using namespace cs::engine;
		VariantFixture fixture("variant-shutdown");
		if (!fixture.device) {
			FAIL("could not create WARP device");
			return;
		}

		const auto inflight = fixture.cache->Request(fixture.Request("A"));
		const auto queued = fixture.cache->Request(fixture.Request("B"));
		fixture.gate.WaitEntered();

		std::thread stopping([&] { fixture.cache->Stop(); });
		// Stop fails queued work before it joins, so the worker is provably still blocked here.
		CHECK_MSG(
			WaitForState(queued, ShaderVariantCompilationState::kFailed) && !fixture.finished.load(),
			"shutdown must fail queued work while the in-flight compile is still running");
		fixture.gate.Release();
		stopping.join();
		CHECK_MSG(
			fixture.finished.load() && inflight->GetState() == ShaderVariantCompilationState::kFailed && !inflight->Acquire(),
			"shutdown must wait for the in-flight worker and drop its result");
	}

	void TestDepthOfFieldShaders()
	{
		using namespace cs::engine;
		using cs::features::post_processing::DepthOfFieldShaders;
		auto device = CreateWarpDevice();
		winrt::com_ptr<ID3DBlob> code;
		constexpr char source[] = "[numthreads(1,1,1)] void main() {}";
		if (!device || FAILED(D3DCompile(source, sizeof(source) - 1, nullptr, nullptr, nullptr, "main", "cs_5_0", 0, 0, code.put(), nullptr))) {
			FAIL("could not prepare WARP compute shader");
			return;
		}

		CompilerGate gate;
		CompilerGate restart;
		std::atomic<std::uint64_t> blockedGeneration{ 0 };
		std::vector<ShaderVariantCompilationRequest> requests;
		std::atomic_bool rejectFive{ false };
		auto cache = CreateAsyncShaderVariantCompilationCache([&](ShaderVariantCompilationRequest request) {
			gate.Enter();
			if (request.sourceGeneration == blockedGeneration.load())
				restart.Enter();
			requests.push_back(request);
			ShaderVariantCompilationOutput output;
			if (rejectFive && request.entryPoint == "CS_NearGather" && request.defines.back().second == "5")
				return output;
			winrt::com_ptr<ID3D11ComputeShader> shader;
			if (SUCCEEDED(request.device->CreateComputeShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, shader.put())))
				shader->QueryInterface(IID_PPV_ARGS(output.shader.put()));
			return output;
		});
		const auto settle = [] {
			const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(10);
			while (GetShaderCompileBatch().active && std::chrono::steady_clock::now() < end)
				std::this_thread::yield();
			if (GetShaderCompileBatch().active) {
				FAIL("shader workers did not settle");
				return false;
			}
			return true;
		};

		{
			DepthOfFieldShaders pending(device.get(), cache);
			CHECK(!pending.Resolve(true, 0, false));
			gate.WaitEntered();
			CHECK(GetShaderCompileBatch().totalTasks == 11);
			CHECK(!pending.Resolve(true, 1, false));
			CHECK(GetShaderCompileBatch().totalTasks == 13);
		}
		// Releasing the feature while a worker is blocked must leave the device pool running.
		DepthOfFieldShaders shaders(device.get(), cache);
		CHECK(!shaders.Resolve(true, 0, false));
		gate.Release();
		if (!settle())
			return;
		const auto* four = shaders.Resolve(true, 0, false);
		CHECK(four && four->farLayer && four->nearLayer && four->reduce && !four->smooth);
		const auto* five = shaders.Resolve(true, 9, false);
		CHECK(five && five->farLayer && five->nearLayer);
		shaders.Resolve(false, 1, true);
		if (!settle())
			return;
		const auto* legacy = shaders.Resolve(false, 0, true);
		CHECK(legacy && legacy->down && !legacy->reduce && !legacy->reduceColor && legacy->smooth && legacy->finish);
		CHECK(shaders.Resolve(true, 0, false));
		CHECK(requests.size() == 18);
		for (const auto& request : requests) {
			CHECK(request.device == device);
			CHECK(request.sourcePath == L"Data\\Shaders\\PostProcessing\\DoF\\dof.cs.hlsl");
			const bool gather = request.entryPoint == "CS_NearGather" || request.entryPoint == "CS_FarGather";
			std::vector<std::pair<const char*, const char*>> defines;
			if (gather && !request.defines.empty()) {
				CHECK(request.defines.size() == 2);
				const auto& rings = request.defines.back().second;
				CHECK(rings == "4" || rings == "5");
				defines.emplace_back("GATHER_RING_COUNT", rings.c_str());
			}
			const auto utility = cs::util::BuildUtilityShaderRecipe(request.sourcePath, defines, "cs_5_0", request.entryPoint.c_str());
			const auto variant = BuildShaderVariantRecipe(request);
			CHECK(utility && EncodeShaderRecipe(*utility, {}) == EncodeShaderRecipe(variant, {}));
		}

		rejectFive = true;
		cache->Invalidate();
		shaders.Resolve(true, 1, false);
		if (!settle())
			return;
		CHECK(!shaders.Resolve(true, 1, false));
		CHECK(requests.size() == 29);
		shaders.Resolve(true, 0, false);
		if (!settle())
			return;
		CHECK(shaders.Resolve(true, 0, false));
		CHECK(requests.size() == 31);
		// The old selection must not remain visible while its replacement is compiling.
		cache->Invalidate();
		blockedGeneration.store(cache->Generation());
		CHECK(!shaders.Resolve(true, 0, false));
		restart.WaitEntered();
		cache->Invalidate();
		CHECK(!shaders.Resolve(true, 0, false));
		restart.Release();
		if (!settle())
			return;
		CHECK(shaders.Resolve(true, 0, false));
		CHECK(requests.size() == 43);
		CHECK(requests.back().sourceGeneration == cache->Generation());
		shaders.Resolve(true, 1, false);
		if (!settle())
			return;
		CHECK(!shaders.Resolve(true, 1, false));
		rejectFive = false;
		cache->Invalidate();
		shaders.Resolve(true, 1, false);
		if (!settle())
			return;
		CHECK(shaders.Resolve(true, 1, false));
		cache->Stop();
		CHECK(!shaders.Resolve(true, 1, false));
	}

	struct TestCase
	{
		const char* name;
		void (*run)();
	};

	constexpr TestCase tests[]{
		{ "hit-and-invalidation", &TestHitAndInvalidation },
		{ "identical-text-shares-bytecode", &TestIdenticalTextSharesBytecode },
		{ "debug-compile-separates-cache", &TestDebugCompileSeparatesCache },
		{ "compiler-identity-reset", &TestCompilerIdentityReset },
		{ "corrupt-record", &TestCorruptRecord },
		{ "concurrent-writers", &TestConcurrentWriters },
		{ "variant-compilation-coalesces", &TestVariantCompilationCoalescesAndPublishes },
		{ "variant-compilation-demand", &TestVariantCompilationDemandPromotes },
		{ "variant-compilation-concurrency", &TestVariantCompilationConcurrency },
		{ "depth-of-field-shaders", &TestDepthOfFieldShaders },
		{ "variant-compilation-shutdown", &TestVariantCompilationSafeShutdown }
	};
}

int main()
{
	for (const auto& test : tests) {
		const int before = cs::tests::failures;
		test.run();
		std::printf(
			"%-36s %s\n",
			test.name,
			cs::tests::failures == before ? "ok" : "FAILED");
	}
	std::printf(
		cs::tests::failures == 0 ? "ShaderCache passed\n" : "%d shader cache assertion(s) failed\n",
		cs::tests::failures);
	return cs::tests::failures == 0 ? 0 : 1;
}
