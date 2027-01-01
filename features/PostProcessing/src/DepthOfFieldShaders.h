#pragma once

#include "Render/ShaderVariantCompilation.h"

#include <optional>

namespace cs::features::post_processing
{
	class DepthOfFieldShaders
	{
	public:
		using Shader = winrt::com_ptr<ID3D11ComputeShader>;
		struct Set
		{
			Shader circle, down, reduce, reduceColor, flatten, horizontal, vertical;
			Shader farLayer, nearLayer, postfilter, combine, smooth, finish;
		};

		DepthOfFieldShaders(ID3D11Device* device, std::shared_ptr<engine::ShaderVariantCompilationCache> cache);
		const Set* Resolve(bool adaptive, unsigned quality, bool smooth);

	private:
		struct Selection
		{
			std::uint64_t generation;
			unsigned quality;
			bool adaptive, smooth;
			bool operator==(const Selection&) const = default;
		};

		struct Pass
		{
			Shader Set::* slot;
			const char* name;
			std::shared_ptr<engine::ShaderVariantCompilationHandle> handle;
		};

		void Request(const Selection& selection);

		winrt::com_ptr<ID3D11Device> _device;
		std::shared_ptr<engine::ShaderVariantCompilationCache> _cache;
		std::optional<Selection> _selection;
		std::vector<Pass> _pending;
		engine::ShaderVariantCompilationState _state = engine::ShaderVariantCompilationState::kPending;
		Set _shaders;
	};
}
