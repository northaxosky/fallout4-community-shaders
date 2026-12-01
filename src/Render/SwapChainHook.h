#pragma once

#include <d3d11.h>
#include <dxgi.h>

#include <optional>

namespace cs::render
{
	using CreateDeviceAndSwapChain = decltype(&D3D11CreateDeviceAndSwapChain);
	using CreateDevice = decltype(&D3D11CreateDevice);

	struct CreateDeviceAndSwapChainContext
	{
		CreateDevice createDevice;
		IDXGIAdapter* adapter;
		D3D_DRIVER_TYPE driverType;
		HMODULE software;
		UINT flags;
		const D3D_FEATURE_LEVEL* featureLevels;
		UINT featureLevelCount;
		UINT sdkVersion;
		const DXGI_SWAP_CHAIN_DESC* swapChainDesc;
		IDXGISwapChain** swapChain;
		ID3D11Device** device;
		D3D_FEATURE_LEVEL* featureLevel;
		ID3D11DeviceContext** immediateContext;
	};

	// The swap chain's one creation consumer, called on the creating thread.
	class ISwapChainCreateHandler
	{
	public:
		virtual ~ISwapChainCreateHandler() = default;
		// Runs before the real creation call; may adjust the descriptor.
		virtual void OnPreCreateDeviceAndSwapChain(DXGI_SWAP_CHAIN_DESC* a_desc) = 0;
		// A result replaces the real creation call.
		virtual std::optional<HRESULT> OnReplacementCreateDeviceAndSwapChain(CreateDeviceAndSwapChainContext& a_context) = 0;
		// Before the D3D bootstrap; may upgrade device and swap chain in place.
		virtual void OnPostCreateDeviceAndSwapChain(IDXGIAdapter* a_adapter, ID3D11Device** a_device, IDXGISwapChain** a_swapChain) = 0;
	};

	// Startup thread, before swap chain creation; false once set.
	bool SetSwapChainCreateHandler(ISwapChainCreateHandler& a_handler);

	bool InstallSwapChainHook();
}
