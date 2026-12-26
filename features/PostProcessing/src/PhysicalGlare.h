#pragma once

#include "PostProcessingValues.h"
#include "Utils/CSUtil.h"

#include <d3d11.h>
#include <filesystem>
#include <memory>

namespace cs::features::post_processing
{
	class PhysicalGlare
	{
		using Compiler = winrt::com_ptr<ID3D11ComputeShader> (*)(const wchar_t*, const util::ShaderDefines&, const char*);

	public:
		// Only the game links the cached compiler. Standalone tests supply their own shader root.
		explicit PhysicalGlare(Compiler compiler = util::CompileShaderAs<ID3D11ComputeShader>);
		explicit PhysicalGlare(std::filesystem::path root);
		~PhysicalGlare();
		ID3D11ShaderResourceView* Packed() const;
		void ReleaseTargets() noexcept;
		static bool AnimatedPupil(const Settings& s) { return s.ApertureMode == 1 && s.TearFilmStrength > 0; }

		// The shared composite removes the source peak and clamps the contribution at zero. Null means no contribution.
		ID3D11ShaderResourceView* Draw(ID3D11DeviceContext*, ID3D11ShaderResourceView*, const Settings&, const CameraOptics&, UINT, UINT, float frameSeconds = 0);

	private:
		struct Pipeline;
		std::unique_ptr<Pipeline> pipeline;
		std::filesystem::path root;
		Compiler compiler = nullptr;
		float filmSeconds = 0;
	};
}
