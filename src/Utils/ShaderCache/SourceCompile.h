#pragma once

#include "Utils/ShaderCache/DependencyTrace.h"
#include "Utils/ShaderCache/ShaderRecipe.h"
#include "Utils/ShaderSamplerBindings.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace cs::shader_cache
{
	struct PreprocessedSource
	{
		bool succeeded = false;
		std::vector<std::uint8_t> root;
		std::string text;
		DependencyManifest manifest;
		std::string error;
	};

	struct SourceCompileOutcome
	{
		bool succeeded = false;
		std::vector<std::uint8_t> bytecode;
		std::optional<util::ShaderSamplerUse> samplers;
		std::string error;
	};

	PreprocessedSource PreprocessSource(const ShaderRecipe& a_recipe);
	// No path or define list, so recipes with the same text share bytecode.
	sha256::Sha256Result ComputeContentDigest(
		const ShaderRecipe& a_recipe,
		const PreprocessedSource& a_source,
		const CompilerIdentity& a_identity);
	SourceCompileOutcome CompileSource(const ShaderRecipe& a_recipe, const PreprocessedSource& a_source);
	SourceCompileOutcome CompileSource(const ShaderRecipe& a_recipe);
}
