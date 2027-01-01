#pragma once

#include "PostProcessingValues.h"

#include <filesystem>
#include <functional>
#include <iosfwd>

namespace DirectX
{
	class ScratchImage;
}

namespace cs::features::post_processing
{
	using GradeLutProbe = std::function<bool(const std::string&)>;
	[[nodiscard]] bool ApplyGradeLuts(Settings& settings, std::istream& stream, const GradeLutProbe& probe = {});
	[[nodiscard]] std::filesystem::path ResolveGradeLut(const std::string& name, const std::filesystem::path& root);
	[[nodiscard]] DirectX::ScratchImage GradeVolume(DirectX::ScratchImage image);
	void UseGameImageSpace(Settings& settings);
	void UseSkyrimGrade(Settings& settings);
	[[nodiscard]] bool ApplySkyrimGrade(Settings& settings, std::istream& stream, const GradeLutProbe& probe = {}, bool* fallback = nullptr);
	[[nodiscard]] bool ApplySkyrimScenePack(Settings& settings, const std::filesystem::path& folder,
		const GradeLutProbe& probe = {}, bool* fallback = nullptr);
	[[nodiscard]] bool ApplyGradePreset(Settings& settings, const std::filesystem::path& baseline, const std::filesystem::path& interior,
		const GradeLutProbe& probe = {}, bool* fallback = nullptr);
}
