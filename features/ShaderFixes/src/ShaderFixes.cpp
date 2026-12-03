#include "ShaderFixes.h"

#include "Render/FeatureShaderBindings.h"

namespace cs::features
{
	ShaderFixes* ShaderFixes::GetSingleton()
	{
		static ShaderFixes instance;
		return &instance;
	}

	void ShaderFixes::Load()
	{
		if (!cs::engine::RegisterFeatureShaderBindings(*this))
			FailLoad("Shader Fixes shader contribution registration failed.");
	}

	namespace
	{
		cs::AutoRegister<ShaderFixes> _autoRegister;
	}
}
