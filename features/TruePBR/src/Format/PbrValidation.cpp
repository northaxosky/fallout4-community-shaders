#include "Format/PbrValidation.h"

#include "Utils/StringCompare.h"

#include <algorithm>
#include <array>
#include <format>

namespace cs::features::true_pbr
{
	namespace
	{
		constexpr std::string_view kPbrPrefix = "pbr";

		bool UnderPbr(std::string_view a_path)
		{
			return a_path.size() > kPbrPrefix.size() && (a_path[kPbrPrefix.size()] == '\\' || a_path[kPbrPrefix.size()] == '/') &&
			       util::EqualsIgnoreCase(a_path.substr(0, kPbrPrefix.size()), kPbrPrefix);
		}

		// BSLightingShaderMaterialPBR.cpp:178-193 clamps these; the rest pass.
		constexpr std::array<std::string_view, 4> kClamped{ "subsurfaceBalance", "thinSurfaceSpecularWeight", "thinSurfaceBackSpecularWeight", "thinSurfaceBackRoughnessScale" };

		// The game lacks some gradient variants for these; such a draw vanishes.
		bool HasPaletteShader(const PbrMaterial& a_material)
		{
			const bool cutGlow = (a_material.alphaBlend != 0 || a_material.alphaTest) && !a_material.Texture(PbrTexture::kEmissive).empty();
			return !a_material.modelSpaceNormals && !(a_material.tree && a_material.alphaTest) && !cutGlow;
		}

		std::string ComponentLabel(const ParameterComponent& a_at)
		{
			if (a_at.parameter->count == 1)
				return std::string(a_at.parameter->label);
			return std::format("{} {}", a_at.parameter->label, "RGB"[a_at.component]);
		}
	}

	Validation Normalize(PbrMaterial& a_material)
	{
		Validation result;
		if (a_material.version != kVersion)
			result.errors.push_back(std::format("Version must be {} (is {}).", kVersion, a_material.version));

		const auto flags = ResolveFeatures(a_material.featureFlags);
		for (const auto& feature : kFeatures) {
			if ((a_material.featureFlags & ~flags & feature.mask) != 0)
				result.warnings.push_back(std::format("{} does not apply beside the other features.", feature.label));
		}
		a_material.featureFlags = flags;

		for (std::size_t index = 0; index < kParameterCount; ++index) {
			const auto at = ParameterAt(index);
			auto& value = a_material.parameters[index];
			const auto clamped = std::clamp(value, at.parameter->min, at.parameter->max);
			if (value == clamped)
				continue;
			const bool clamps = std::ranges::contains(kClamped, at.parameter->name);
			result.warnings.push_back(std::format("{} is {}, {} {}.", ComponentLabel(at), value, clamps ? "clamped to" : "past the usual limit of", clamped));
			if (clamps)
				value = clamped;
		}

		for (std::size_t slot = 0; slot < kTextureSlots.size(); ++slot) {
			const auto& info = kTextureSlots[slot];
			const auto& path = a_material.textures[slot];
			if (path.empty()) {
				if (slot == static_cast<std::size_t>(PbrTexture::kRmaos))
					result.errors.push_back(std::format("{} texture is required.", info.label));
				else if (info.required || (flags & info.requiredByFeature) != 0)
					result.warnings.push_back(std::format("{} texture is missing.", info.label));
			} else if (info.pbrOnly && !UnderPbr(path)) {
				result.warnings.push_back(std::format("{} texture is not under pbr\\; vanilla has no such map.", info.label));
			}
		}

		auto& palette = a_material.textures[static_cast<std::size_t>(PbrTexture::kPalette)];
		if (!palette.empty() && !HasPaletteShader(a_material)) {
			result.warnings.push_back("Palette does not apply with model space normals, cutout trees, or glow on cutout or see-through materials.");
			palette.clear();
		}
		return result;
	}
}
