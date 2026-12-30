#pragma once
#include "Render/SubstrateSlots.h"

#include <d3d11.h>
#include <winrt/base.h>

#include <array>
#include <cstdint>

struct ID3D11Device;

namespace cs::buffer
{
	class Texture2D;
}

namespace cs::engine
{
	enum class ShaderStage : std::uint8_t;
}

namespace cs::render
{
	void InitializeSharedData(ID3D11Device* a_device, ID3D11DeviceContext* a_context);
	bool IsSharedDataReady() noexcept;
	// Real seconds since the last frame; the shared Timer advances by it.
	[[nodiscard]] float GetRealTimeDelta() noexcept;
	// Host-owned linear clamp sampler; null until the substrate is initialized.
	[[nodiscard]] ID3D11SamplerState* GetLinearClampSampler() noexcept;
	// Host-owned point clamp sampler; null until the substrate is initialized.
	[[nodiscard]] ID3D11SamplerState* GetPointClampSampler() noexcept;
	// Debug producers invalidate the cached packet when replacing or updating its texture.
	void InvalidateFullscreenDebugData() noexcept;
	// Render thread; freed when no full-screen debug view is selected.
	[[nodiscard]] buffer::Texture2D* AcquireFullscreenDebugTarget(
		DXGI_FORMAT a_format = DXGI_FORMAT_R16G16B16A16_FLOAT) noexcept;
	// SRV for FullscreenDebugData::texture; null when unallocated.
	[[nodiscard]] ID3D11ShaderResourceView* GetFullscreenDebugTargetSRV() noexcept;

	// startup thread only
	void EnsureSharedDataUpdateInstalled();

	void BindSharedData(
		ID3D11DeviceContext* a_context,
		engine::ShaderStage a_stage) noexcept;

	// Render thread, swapped state: b4 to b7, with b4 and b5 on raw main depth.
	void BindNativeDepthSharedData(ID3D11DeviceContext* a_context);

	// Render thread; zero outside the scope so shadow and cube draws see none.
	void SetMainViewMipBias(float a_bias) noexcept;

	// Render thread. The bias last published; 0 outside the scope.
	[[nodiscard]] float GetMainViewMipBias() noexcept;

	class ScopedMainViewMipBias
	{
	public:
		explicit ScopedMainViewMipBias(float a_bias) noexcept { SetMainViewMipBias(a_bias); }
		~ScopedMainViewMipBias() noexcept { SetMainViewMipBias(0.0f); }

		ScopedMainViewMipBias(const ScopedMainViewMipBias&) = delete;
		ScopedMainViewMipBias& operator=(const ScopedMainViewMipBias&) = delete;
	};

	class SubstrateBindingSnapshot
	{
	public:
		void Save(ID3D11DeviceContext* a_context, engine::ShaderStage a_stage) noexcept;
		void Restore(ID3D11DeviceContext* a_context, engine::ShaderStage a_stage) noexcept;

	private:
		std::array<winrt::com_ptr<ID3D11Buffer>, kSubstrateBufferCount> _buffers;
		winrt::com_ptr<ID3D11ShaderResourceView> _depth;
		winrt::com_ptr<ID3D11ShaderResourceView> _debugTexture;
	};

	// Preserve the substrate around one engine dispatch.
	class ScopedComputeSharedDataBinding
	{
	public:
		explicit ScopedComputeSharedDataBinding(
			ID3D11DeviceContext* a_context) noexcept;
		~ScopedComputeSharedDataBinding() noexcept;

		ScopedComputeSharedDataBinding(
			const ScopedComputeSharedDataBinding&) = delete;
		ScopedComputeSharedDataBinding(
			ScopedComputeSharedDataBinding&&) = delete;
		ScopedComputeSharedDataBinding& operator=(
			const ScopedComputeSharedDataBinding&) = delete;
		ScopedComputeSharedDataBinding& operator=(
			ScopedComputeSharedDataBinding&&) = delete;

		[[nodiscard]] bool IsActive() const noexcept { return _active; }

	private:
		ID3D11DeviceContext* _context = nullptr;
		SubstrateBindingSnapshot _bindings;
		bool _active = false;
	};

	[[nodiscard]] bool IsDeferredLightsActive() noexcept;
}
