#include "D3D11FlipPresenter.h"

#include "Log.h"
#include "Render/Annotation.h"
#include "Render/DXGISwapChainFacadeContract.h"
#include "Render/TemporalPipeline.h"

namespace cs::render
{
	namespace
	{
		auto* L = cs::log::Get("cs.render.d3d11presenter");
	}

	HRESULT D3D11FlipPresenter::Create(ID3D11Device& a_device,
		const ChainRequest& a_request, std::unique_ptr<D3D11FlipPresenter>& a_presenter) noexcept
	{
		if (!a_request.window) {
			return E_INVALIDARG;
		}
		// The chain's own device, beneath ReShade's proxy.
		winrt::com_ptr<IDXGIDevice> dxgiDevice;
		winrt::com_ptr<IDXGIAdapter> adapter;
		winrt::com_ptr<IDXGIFactory2> factory;
		HRESULT result = a_device.QueryInterface(IID_PPV_ARGS(dxgiDevice.put()));
		if (SUCCEEDED(result)) {
			result = dxgiDevice->GetAdapter(adapter.put());
		}
		if (SUCCEEDED(result)) {
			result = adapter->GetParent(IID_PPV_ARGS(factory.put()));
		}
		if (FAILED(result)) {
			return result;
		}
		auto presenter = std::make_unique<D3D11FlipPresenter>();
		auto& desc = presenter->_chain.desc;
		desc.Width = a_request.width;
		desc.Height = a_request.height;
		desc.Format = a_request.format;
		desc.SampleDesc.Count = 1;
		desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
		desc.BufferCount = 2;
		desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
		desc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
		desc.Flags = a_request.flags;

		winrt::com_ptr<IDXGISwapChain1> chain;
		result = factory->CreateSwapChainForHwnd(&a_device, a_request.window, &desc, nullptr, nullptr, chain.put());
		if (FAILED(result)) {
			return result;
		}
		result = chain->QueryInterface(IID_PPV_ARGS(presenter->_chain.chain.put()));
		if (FAILED(result)) {
			return result;
		}
		result = presenter->RefreshBackBuffer();
		if (FAILED(result)) {
			return result;
		}
		L->info("D3D11 flip presenter created at {}x{} format {}",
			desc.Width, desc.Height, static_cast<unsigned>(desc.Format));
		a_presenter = std::move(presenter);
		return S_OK;
	}

	HRESULT D3D11FlipPresenter::RefreshBackBuffer() noexcept
	{
		_backBuffer = nullptr;
		return _chain.chain->GetBuffer(0, IID_PPV_ARGS(_backBuffer.put()));
	}

	HRESULT D3D11FlipPresenter::Present(const PresentFrame& a_frame, const PresentArgs& a_args) noexcept
	{
		if (!_framePending) {
			if (a_frame.hdrContainer) {
				ApplyHdrColorSpace(a_frame.hdr);
			}
			const auto* source = a_frame.ComposeDisplay();
			if (source && _chain.AcceptsSource(*source)) {
				a_frame.context->CopyResource(_backBuffer.get(), source->texture11.get());
			}
			_framePending = true;
		}
		cs::render::annotation::SetMarker("Presentation/D3D11Flip/Present");
		auto& pipeline = render::TemporalPipeline::Get();
		pipeline.BeginPresentAttempt(a_args.flags);
		const HRESULT result = _chain.Present(a_args);
		pipeline.EndPresentAttempt(a_args.flags, result);
		if (result != DXGI_ERROR_WAS_STILL_DRAWING) {
			_framePending = false;
		}
		return result;
	}

	ResizeOutcome D3D11FlipPresenter::Resize(UINT a_width, UINT a_height, UINT a_flags) noexcept
	{
		_framePending = false;
		_backBuffer = nullptr;
		const UINT flags = swap_chain_facade::PreservePrivateResizeFlags(a_flags, _chain.desc);
		const HRESULT resizeResult = _chain.chain->ResizeBuffers(_chain.desc.BufferCount, a_width, a_height, _chain.desc.Format, flags);
		if (FAILED(resizeResult)) {
			(void)RefreshBackBuffer();
			return { .result = resizeResult };
		}
		DXGI_SWAP_CHAIN_DESC1 resized{};
		HRESULT result = _chain.chain->GetDesc1(&resized);
		if (SUCCEEDED(result)) {
			result = RefreshBackBuffer();
		}
		if (FAILED(result)) {
			return { .result = result };
		}
		_chain.desc = resized;
		_chain.appliedColorSpace.reset();
		return { .result = resizeResult, .resized = true };
	}
}  // namespace cs::render
