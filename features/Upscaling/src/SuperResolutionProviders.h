#pragma once

#include "Render/TemporalProvider.h"
#include "Render/TemporalRenderSettings.h"

namespace cs::features
{
	class Streamline;

	class StreamlineSuperResolution final :
		public render::temporal::ISuperResolutionProvider
	{
	public:
		StreamlineSuperResolution(
			Streamline& a_runtime, render::temporal::SuperResolutionMethod a_method) noexcept;

		[[nodiscard]] const char* Name() const noexcept override;
		[[nodiscard]] render::temporal::ProviderResult Initialize(
			const render::temporal::SuperResolutionInitContext& a_context) override;
		[[nodiscard]] render::temporal::SuperResolutionSizeResult QueryRenderSize(
			const render::temporal::SuperResolutionSizeRequest& a_request) override;
		[[nodiscard]] render::temporal::ProviderResult Record(
			const render::temporal::SuperResolutionRequest& a_request) override;
		[[nodiscard]] bool NeedsRetirement(
			const render::temporal::SuperResolutionRequest& a_request) const noexcept override;
		[[nodiscard]] render::temporal::ProviderResult
		DestroyAfterDrain() noexcept override;

	private:
		Streamline& _runtime;
		render::temporal::SuperResolutionMethod _method;
		render::temporal::SuperResolutionSizeCache _sizeCache;
	};
}
