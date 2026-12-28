#pragma once

#include "Render/ShaderStage.h"
#include "Utils/CSSha256.h"
#include "Utils/ShaderCache/CompilerIdentity.h"

#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace cs::shader_cache
{
	using ShaderCacheStage = engine::ShaderStage;

	// Cached shipped shaders do not need FXC's validation pass.
	inline constexpr std::uint32_t kCachedOptimizedFlags1 = 0x00008802u;

	struct ShaderRecipe
	{
		std::filesystem::path source;
		std::vector<std::filesystem::path> includeRoots;
		std::vector<std::pair<std::string, std::string>> defines;
		std::string entryPoint;
		std::string profile;
		ShaderCacheStage stage = ShaderCacheStage::kPixel;
		std::uint32_t flags1 = kCachedOptimizedFlags1;
		std::uint32_t flags2 = 0;
	};

	enum class DebugCompile : std::uint8_t
	{
		kOff,
		// Debug info at the release optimization level, so timings stay real.
		kOptimized,
		// Unoptimized for step debugging.
		kUnoptimized
	};

	void SkipOptimization(ShaderRecipe& a_recipe) noexcept;

	// RenderDoc sets this in Load(), before any compile.
	void SetDebugCompile(DebugCompile a_mode) noexcept;
	// Flags and defines are digested, so debug and optimized caches stay apart.
	void ApplyDebugCompile(ShaderRecipe& a_recipe);

	const char* DescribeStage(ShaderCacheStage a_stage) noexcept;
	// False for profiles the cache does not store (gs, hs, ds).
	bool TryGetShaderCacheStage(std::string_view a_profile, ShaderCacheStage& a_stage) noexcept;
	bool IsKnownStage(std::uint8_t a_stage) noexcept;

	// canonical UTF-8 keeps path hashes stable
	std::string EncodeLocator(const std::filesystem::path& a_path);
	// avoid interpreting UTF-8 through the ANSI code page
	std::filesystem::path DecodeLocator(std::string_view a_locator);

	std::vector<std::uint8_t> EncodeShaderRecipe(
		const ShaderRecipe& a_recipe,
		const CompilerIdentity& a_identity);
	sha256::Sha256Result ComputeLogicalDigest(
		std::span<const std::uint8_t> a_recipeBytes) noexcept;
	sha256::Sha256Result ComputeFullRecipeDigest(
		std::span<const std::uint8_t> a_recipeBytes,
		const sha256::Sha256Result& a_dependencyDigest);
}
