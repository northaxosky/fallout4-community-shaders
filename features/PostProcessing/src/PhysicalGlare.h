#pragma once

#include "PostProcessingValues.h"
#include "Utils/CSUtil.h"

#include <d3d11.h>
#include <filesystem>
#include <memory>
#include <string_view>

namespace cs::features::post_processing
{
	class PhysicalGlare
	{
		using Compiler = winrt::com_ptr<ID3D11ComputeShader> (*)(const wchar_t*, const util::ShaderDefines&, const char*);

	public:
		static constexpr std::string_view kPassName = "PostProcessing::PhysicalGlare";

		// Only the game links the cached compiler. Standalone tests supply their own shader root.
		explicit PhysicalGlare(Compiler compiler = util::CompileShaderAs<ID3D11ComputeShader>);
		PhysicalGlare(std::filesystem::path root, bool skyrim);
		~PhysicalGlare();
		ID3D11ShaderResourceView* Packed() const;
		void ReleaseTargets() noexcept;
		static bool AnimatedPupil(const Settings& s) { return s.ApertureMode == 1 && s.TearFilmStrength > 0; }

		// Signed FP16 correction for the cinematic draw. Null means no contribution.
		ID3D11ShaderResourceView* Draw(ID3D11DeviceContext*, ID3D11ShaderResourceView*, const Settings&, const CameraOptics&, UINT, UINT, float frameSeconds = 0);

	private:
		struct Pipeline;
		std::unique_ptr<Pipeline> pipeline;
		std::filesystem::path root;
		Compiler compiler = nullptr;
		bool reference = false;
		float filmSeconds = 0;
	};
}
