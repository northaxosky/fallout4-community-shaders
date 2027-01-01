#pragma once

#include "Render/ShaderCompileBatch.h"
#include "Render/ShaderStage.h"
#include "Utils/ShaderResourceUse.h"

#include <d3d11.h>
#include <winrt/base.h>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace cs::engine
{
	enum class ShaderVariantCompilationState : std::uint8_t
	{
		kReady,
		kPending,
		kFailed
	};

	struct ShaderVariantCompilationRequest
	{
		winrt::com_ptr<ID3D11Device> device;
		std::filesystem::path sourcePath;
		std::string entryPoint;
		std::string profile;
		ShaderStage stage = ShaderStage::kPixel;
		std::vector<std::pair<std::string, std::string>> defines;
		std::uint32_t familyId = 0xFFFFFFFFU;
		std::uint32_t descriptor = 0;
		std::string owner;
		std::uint64_t sourceGeneration = 0;
	};

	class ShaderVariantCompilationHandle
	{
	public:
		virtual ~ShaderVariantCompilationHandle() = default;

		virtual ShaderVariantCompilationState GetState() const noexcept = 0;
		virtual winrt::com_ptr<ID3D11DeviceChild> Acquire() noexcept = 0;
		virtual std::string GetError() const = 0;
		virtual util::ShaderResourceUse GetSamplerUse() const noexcept { return {}; }
	};

	struct ShaderVariantCompilationOutput
	{
		winrt::com_ptr<ID3D11DeviceChild> shader;
		std::string error;
		util::ShaderResourceUse samplers;
		bool cacheHit = false;
	};

	using ShaderVariantCompiler =
		std::function<ShaderVariantCompilationOutput(
			ShaderVariantCompilationRequest)>;

	class ShaderVariantCompilationCache
	{
	public:
		virtual ~ShaderVariantCompilationCache() = default;

		virtual std::shared_ptr<ShaderVariantCompilationHandle> Request(
			ShaderVariantCompilationRequest a_request) = 0;
		virtual void Demand(const std::shared_ptr<ShaderVariantCompilationHandle>& a_handle) = 0;
		// Caps running compiles below the worker count; running ones finish.
		virtual void SetConcurrency(std::size_t a_limit) = 0;
		virtual std::uint64_t Generation() const noexcept = 0;
		virtual void Invalidate() = 0;
		virtual void Stop() noexcept = 0;
	};

	// Runtime passes use the published device pool so cache clears and shutdown reach their work.
	std::shared_ptr<ShaderVariantCompilationCache> GetShaderVariantCompilationCache(ID3D11Device* a_device) noexcept;

	using ShaderCompileBatchObserver = std::function<void(const ShaderCompileBatch&)>;

	// Observers run on compile worker threads and must not block.
	void AddShaderCompileBatchObserver(ShaderCompileBatchObserver a_observer);
	ShaderCompileBatch GetShaderCompileBatch();
	// True from the first enqueued task until the batch settles.
	[[nodiscard]] bool IsShaderCompileBatchActive() noexcept;
	// Failed since the compiled shaders were last dropped.
	[[nodiscard]] std::uint32_t FailedShaderVariants() noexcept;

	std::shared_ptr<ShaderVariantCompilationCache>
	CreateAsyncShaderVariantCompilationCache(
		ShaderVariantCompiler a_compiler,
		std::size_t a_workerCount = 1);

	std::shared_ptr<ShaderVariantCompilationCache>
	CreateCachingShaderVariantCompilationCache();
}
