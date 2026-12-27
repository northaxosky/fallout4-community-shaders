#include "SuperResolutionProviders.h"

#include "Streamline.h"

namespace cs::features
{
	namespace
	{
		using render::temporal::SuperResolutionMethod;

		sl::FSRAlgorithm FsrAlgorithm(SuperResolutionMethod a_method) noexcept
		{
			return a_method == SuperResolutionMethod::kFSR4 ? sl::FSRAlgorithm::eFSR4 : sl::FSRAlgorithm::eFSR3;
		}
	}

	StreamlineSuperResolution::StreamlineSuperResolution(
		Streamline& a_runtime, SuperResolutionMethod a_method) noexcept :
		_runtime(a_runtime),
		_method(a_method)
	{}

	const char* StreamlineSuperResolution::Name() const noexcept
	{
		switch (_method) {
		case SuperResolutionMethod::kDLSS:
			return "DLSS Super Resolution";
		case SuperResolutionMethod::kFSR3:
			return "FSR 3 Super Resolution (Streamline)";
		case SuperResolutionMethod::kFSR4:
			return "FSR 4 Super Resolution (Streamline)";
		default:
			return "Unknown Super Resolution";
		}
	}

	render::temporal::ProviderResult StreamlineSuperResolution::Initialize(
		const render::temporal::SuperResolutionInitContext& a_context)
	{
		_sizeCache.Clear();
		const auto* device12 =
			std::get_if<ID3D12Device*>(&a_context.device);
		if (!device12 || !*device12) {
			return render::temporal::ProviderResult::Fail(
				"Streamline super-resolution is unavailable for the requested "
				"graphics API.",
				render::temporal::FailureDomain::kStreamline);
		}
		if (_method == SuperResolutionMethod::kDLSS) {
			return _runtime.featureDLSS &&
			               _runtime.slDLSSGetOptimalSettings ?
			           render::temporal::ProviderResult::Ok() :
			           render::temporal::ProviderResult::Fail(
						   "DLSS super-resolution is unavailable in this Streamline "
						   "session.",
						   render::temporal::FailureDomain::kStreamline);
		}
		return _runtime.ValidateFSRAlgorithm(FsrAlgorithm(_method));
	}

	render::temporal::SuperResolutionSizeResult
	StreamlineSuperResolution::QueryRenderSize(
		const render::temporal::SuperResolutionSizeRequest& a_request)
	{
		if (const auto* cached = _sizeCache.Find(a_request)) {
			return *cached;
		}
		auto result = _method == SuperResolutionMethod::kDLSS ? _runtime.QueryDLSSRenderSize(a_request) : _runtime.QueryFSRRenderSize(a_request, FsrAlgorithm(_method));
		_sizeCache.Store(a_request, result);
		return result;
	}

	render::temporal::ProviderResult StreamlineSuperResolution::Record(
		const render::temporal::SuperResolutionRequest& a_request)
	{
		if (_method != SuperResolutionMethod::kDLSS) {
			return _runtime.UpscaleFSRD3D12(a_request, FsrAlgorithm(_method));
		}
		return _runtime.UpscaleD3D12(a_request);
	}

	bool StreamlineSuperResolution::NeedsRetirement(
		const render::temporal::SuperResolutionRequest& a_request) const noexcept
	{
		return _method == SuperResolutionMethod::kDLSS && _runtime.NeedsDLSSRetirement(a_request);
	}

	render::temporal::ProviderResult
	StreamlineSuperResolution::DestroyAfterDrain() noexcept
	{
		_sizeCache.Clear();
		return _method == SuperResolutionMethod::kDLSS ?
		           _runtime.DestroyDLSSResources() :
		           _runtime.DestroyFSRResources(FsrAlgorithm(_method));
	}
}
