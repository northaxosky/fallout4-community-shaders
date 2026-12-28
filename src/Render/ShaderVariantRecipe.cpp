#include "Render/ShaderVariantRecipe.h"

#include "Utils/ShaderDefines.h"

#include <utility>

namespace cs::engine
{
	namespace
	{
		// O3 costs compile time here and gains no frame time.
		bool SkipsOptimization(const ShaderVariantCompilationRequest& a_request)
		{
			switch (a_request.target) {
			case ShaderInjectionTarget::kDeferredPrepass:
			case ShaderInjectionTarget::kBsdfLight:
			case ShaderInjectionTarget::kEffect:
				return a_request.stage == ShaderStage::kPixel;
			case ShaderInjectionTarget::kDfTiledLighting:
				return true;
			default:
				return false;
			}
		}
	}

	shader_cache::ShaderRecipe BuildShaderVariantRecipe(
		const ShaderVariantCompilationRequest& a_request,
		const std::filesystem::path& a_shaderRoot)
	{
		shader_cache::ShaderRecipe recipe;
		recipe.source = a_request.sourcePath;
		recipe.includeRoots.push_back(a_shaderRoot);
		recipe.defines = a_request.defines;
		util::AppendStandardShaderDefines(recipe.defines, a_request.profile);
		recipe.entryPoint = a_request.entryPoint;
		recipe.profile = a_request.profile;
		recipe.stage = a_request.stage;
		if (SkipsOptimization(a_request))
			shader_cache::SkipOptimization(recipe);
		shader_cache::ApplyDebugCompile(recipe);
		return recipe;
	}
}
