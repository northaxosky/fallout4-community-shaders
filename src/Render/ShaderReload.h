#pragma once

#include "Utils/CSSha256.h"
#include "Utils/ShaderCache/ShaderRecipe.h"

struct ID3D11DeviceChild;

namespace cs::engine
{
	// Main thread. While on, saved shader files recompile and replace live ones.
	void SetReloadShadersOnSave(bool a_enabled);
	[[nodiscard]] bool ReloadsShadersOnSave() noexcept;

	// Remembers how a feature shader was compiled until it is released.
	void TrackCompiledShader(ID3D11DeviceChild& a_shader, const shader_cache::ShaderRecipe& a_recipe, const sha256::Sha256Result& a_contentDigest);
}
