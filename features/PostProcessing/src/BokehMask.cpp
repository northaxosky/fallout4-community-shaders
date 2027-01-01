#include "BokehMask.h"

#include "Utils/Bitmap.h"

#include <DirectXTex.h>
#include <algorithm>
#include <cmath>
#include <numbers>
#include <stdexcept>
#include <vector>

namespace cs::features::post_processing
{
	namespace
	{
		void Check(HRESULT hr)
		{
			if (FAILED(hr))
				throw std::runtime_error("Could not load aperture image. HRESULT " + std::to_string(hr));
		}

		DirectX::ScratchImage LoadMask(const std::filesystem::path& file)
		{
			DirectX::ScratchImage image;
			const auto ext = file.extension().wstring();
			if (_wcsicmp(ext.c_str(), L".dds") == 0)
				Check(DirectX::LoadFromDDSFile(file.c_str(), DirectX::DDS_FLAGS_NONE, nullptr, image));
			else if (_wcsicmp(ext.c_str(), L".tga") == 0)
				Check(DirectX::LoadFromTGAFile(file.c_str(), nullptr, image));
			else
				return util::DecodeBitmap(file, 4096);
			return image;
		}
	}

	bool BokehMask::Update(ID3D11DeviceContext* context, unsigned shape, const std::string& custom, const std::filesystem::path& shaders)
	{
		static constexpr std::array names{ "moyheart.png", "hex.png", "fringy_soft_chr_rb.png", "hex_fringy_soft.png", "cutestar.png", "square.png" };
		const bool fromFile = shape == names.size() + 1;
		if (shape == _shape && (!fromFile || custom == _custom))
			return false;

		// Remember a rejected path so an unavailable image never triggers I/O every frame.
		view.Reset();
		_shape = shape;
		_custom = custom;
		if (!shape || (fromFile && custom.empty()) || shape > names.size() + 1)
			return true;
		const auto file = fromFile ?
		                      std::filesystem::path{ std::u8string(reinterpret_cast<const char8_t*>(custom.data()), custom.size()) } :
		                      shaders / "PostProcessing/DoF/bokehshapes" / names[shape - 1];
		const auto image = LoadMask(file);
		const auto& info = image.GetMetadata();
		if (info.dimension != DirectX::TEX_DIMENSION_TEXTURE2D || info.arraySize != 1 || info.width > 4096 || info.height > 4096)
			throw std::runtime_error("Use a single 2D aperture up to 4096 pixels per side.");

		const auto* source = image.GetImage(0, 0, 0);
		if (!source)
			throw std::runtime_error("Empty aperture image.");
		DirectX::ScratchImage converted;
		constexpr auto format = DXGI_FORMAT_R32G32B32A32_FLOAT;
		if (source->format != format) {
			if (DirectX::IsCompressed(source->format))
				Check(DirectX::Decompress(*source, format, converted));
			else
				Check(DirectX::Convert(*source, format, DirectX::TEX_FILTER_DEFAULT, 0, converted));
			source = converted.GetImage(0, 0, 0);
		}

		// Adapted from the pinned BokehResources::BuildShapeSamples. Both gather
		// qualities read a prefix of the same coverage-weighted sample table.
		constexpr size_t bins = 256;
		const auto fract = [](float v) { return v - std::floor(v); };
		std::vector<float> cumulativeWeights(source->width * source->height);
		std::array<float, bins> directionalRadius = {};
		float totalWeight = 0.0f;
		float coverageSum = 0.0f;
		float maxCoverageRadius = 0.0f;
		for (size_t y = 0; y < source->height; ++y) {
			auto* row = reinterpret_cast<const float*>(source->pixels + y * source->rowPitch);
			for (size_t x = 0; x < source->width; ++x) {
				const float* pixel = row + x * 4;
				const float luma = 0.2126f * pixel[0] + 0.7152f * pixel[1] + 0.0722f * pixel[2];
				// sqrt importance leaves the remaining sqrt coverage to the shader. Their product is the
				// original continuous aperture value, while low-coverage edges still receive samples.
				if (!std::isfinite(luma * pixel[3]))
					throw std::runtime_error("Invalid aperture pixel.");
				const float coverage = std::clamp(luma * pixel[3], 0.0f, 1.0f);
				coverageSum += coverage;
				totalWeight += std::sqrt(coverage);
				cumulativeWeights[y * source->width + x] = totalWeight;
				if (coverage > 1e-4f) {
					const float unitX = ((float(x) + 0.5f) / float(source->width)) * 2.0f - 1.0f;
					const float unitY = ((float(y) + 0.5f) / float(source->height)) * 2.0f - 1.0f;
					const float distance = std::sqrt(unitX * unitX + unitY * unitY);
					maxCoverageRadius = std::max(maxCoverageRadius, distance);
					const float angle01 = fract(std::atan2(unitY, unitX) / (2.0f * std::numbers::pi_v<float>)+1.0f);
					const size_t direction = std::min<size_t>(static_cast<size_t>(angle01 * bins), bins - 1);
					directionalRadius[direction] = std::max(directionalRadius[direction], distance);
				}
			}
		}
		if (!std::isfinite(totalWeight) || totalWeight <= 1e-6f)
			throw std::runtime_error("The aperture has no usable coverage.");

		// Raster masks leave occasional empty angular bins, especially at low resolution. Expand each
		// direction slightly and fall back to the nearest populated ray so normalized distance remains
		// stable around corners and concave custom silhouettes.
		std::array<float, bins> filledDirectionalRadius = {};
		for (size_t direction = 0; direction < bins; ++direction) {
			float extent = 0.0f;
			for (int offset = -2; offset <= 2; ++offset) {
				const size_t neighbor = static_cast<size_t>((int(direction) + int(bins) + offset) % int(bins));
				extent = std::max(extent, directionalRadius[neighbor]);
			}
			for (size_t offset = 3; extent <= 1e-6f && offset < bins / 2; ++offset) {
				extent = std::max(
					directionalRadius[(direction + offset) % bins],
					directionalRadius[(direction + bins - offset) % bins]);
			}
			filledDirectionalRadius[direction] = std::max(extent, 1e-4f);
		}

		for (size_t i = 0; i < samples.size(); ++i) {
			// The golden-ratio sequence keeps every prefix well distributed, so the 80 and 120 tap
			// quality modes can share one table without the lower mode collapsing into scan lines.
			const float target = fract(0.5f + static_cast<float>(i) * 0.61803398875f) * totalWeight;
			auto it = std::lower_bound(cumulativeWeights.begin(), cumulativeWeights.end(), target);
			const size_t linearIndex = std::min<size_t>(std::distance(cumulativeWeights.begin(), it), cumulativeWeights.size() - 1);
			const size_t pixelX = linearIndex % source->width;
			const size_t pixelY = linearIndex / source->width;
			// Decorrelated sub-texel positions keep repeated CDF hits from collapsing to exactly the same
			// gather offset on small masks, while remaining deterministic across runs.
			const float jitterX = fract(0.5f + static_cast<float>(i) * 0.754877666f);
			const float jitterY = fract(0.5f + static_cast<float>(i) * 0.569840296f);
			const float x = ((float(pixelX) + jitterX) / float(source->width)) * 2.0f - 1.0f;
			const float y = ((float(pixelY) + jitterY) / float(source->height)) * 2.0f - 1.0f;

			const float distance = std::sqrt(x * x + y * y);
			const float angle01 = fract(std::atan2(y, x) / (2.0f * std::numbers::pi_v<float>)+1.0f);
			const size_t direction = std::min<size_t>(static_cast<size_t>(angle01 * bins), bins - 1);
			const float normalizedRadius = std::clamp(distance / std::max(filledDirectionalRadius[direction], distance), 0.0f, 1.0f);
			samples[i] = { x, y, std::clamp((normalizedRadius - 0.2f) * 1.25f, 0.0f, 1.0f), normalizedRadius };
		}

		const float area = 4.0f * coverageSum / float(source->width * source->height);
		scale = std::clamp(std::sqrt(std::numbers::pi_v<float> / std::max(area, 1e-4f)), 0.5f, 4.0f);
		radius = std::max(maxCoverageRadius * scale, 1.0f);

		Microsoft::WRL::ComPtr<ID3D11Device> device;
		context->GetDevice(&device);
		Check(DirectX::CreateShaderResourceView(device.Get(), image.GetImages(), image.GetImageCount(), info, view.GetAddressOf()));
		return true;
	}
}
