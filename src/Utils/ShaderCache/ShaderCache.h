#pragma once

#include "Utils/ShaderCache/CacheRecord.h"
#include "Utils/ShaderCache/RevalidationContext.h"
#include "Utils/ShaderCache/ShaderRecipe.h"
#include "Utils/ShaderResourceUse.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace cs::shader_cache
{
	enum class CacheMode : std::uint8_t
	{
		kReadWrite,
		// bypass lookup to heal device-rejected bytecode
		kRecompile
	};

	enum class CompileOrigin : std::uint8_t
	{
		kCacheHit,
		kFreshCompile
	};

	enum class CacheDisposition : std::uint8_t
	{
		kHit,
		kNoCompilerIdentity,
		kAbsent,
		kRejected,
		kStale,
		kBypassed
	};

	const char* DescribeDisposition(CacheDisposition a_disposition) noexcept;

	struct ShaderCacheCounters
	{
		std::uint64_t hit = 0;
		std::uint64_t absent = 0;
		std::uint64_t stale = 0;
		std::uint64_t rejected = 0;
		// Misses whose source text another recipe had already compiled.
		std::uint64_t reused = 0;
		std::uint64_t written = 0;
	};

	void ResetShaderCacheCounters() noexcept;
	ShaderCacheCounters GetShaderCacheCounters() noexcept;
	void SetShaderCacheMaxBytes(std::uint64_t a_maxBytes) noexcept;

	struct ShaderCacheOptions
	{
		std::filesystem::path cacheRoot;
		// optional batch-wide dependency snapshot
		RevalidationContext* revalidation = nullptr;
	};

	struct ShaderCacheOutcome
	{
		bool succeeded = false;
		CompileOrigin origin = CompileOrigin::kFreshCompile;
		CacheDisposition disposition = CacheDisposition::kAbsent;
		std::vector<std::uint8_t> bytecode;
		// Names the source text and recipe; zero while the cache is unavailable.
		sha256::Sha256Result contentDigest{};
		// Reflected with the slot check; empty when reflection failed.
		std::optional<util::ShaderResourceUse> samplers;
		std::filesystem::path recordPath;
		bool recordWritten = false;
		std::string error;
		std::string cacheNote;
	};

	std::string DescribeCacheOutcome(const ShaderCacheOutcome& a_outcome);

	ShaderCacheOutcome LoadOrCompileShader(
		const ShaderRecipe& a_recipe,
		const ShaderCacheOptions& a_options = {},
		CacheMode a_mode = CacheMode::kReadWrite);
}
