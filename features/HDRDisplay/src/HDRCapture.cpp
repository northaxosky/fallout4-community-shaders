#include "HDRCapture.h"

#include "Log.h"
#include "Render/RendererContext.h"
#include "Render/TemporalPipeline.h"

namespace cs::features::hdr_display
{
	namespace
	{
		auto* L = cs::log::Get("cs.feature.hdrdisplay.capture");

		constexpr auto kSdrFormat = DXGI_FORMAT_R8G8B8A8_UNORM;
		constexpr auto kHdrFormat = DXGI_FORMAT_R10G10B10A2_UNORM;
		constexpr UINT kComposeBind = D3D11_BIND_UNORDERED_ACCESS;
		constexpr UINT kFrameBind = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
	}

	const buffer::Texture2D* CaptureComposer::Target(std::unique_ptr<buffer::Texture2D>& a_target,
		DXGI_FORMAT a_format, UINT a_width, UINT a_height, UINT a_bind, const char* a_name)
	{
		try {
			if (!a_target || a_target->desc.Width != a_width || a_target->desc.Height != a_height || a_target->desc.Format != a_format)
				a_target = buffer::CreateRenderSizeTexture(a_width, a_height, a_format, a_bind, a_name);
			return a_target.get();
		} catch (const std::exception& error) {
			L->error("Capture target creation failed: {}", error.what());
			a_target.reset();
			return nullptr;
		}
	}

	const buffer::Texture2D* CaptureComposer::Compose(
		ID3D11ShaderResourceView& a_source, const render::hdr::OutputSettings& a_settings)
	{
		auto& pipeline = render::TemporalPipeline::Get();
		if (!pipeline.IsHdrContainerActive())
			return nullptr;
		winrt::com_ptr<ID3D11Resource> resource;
		a_source.GetResource(resource.put());
		const auto texture = resource.try_as<ID3D11Texture2D>();
		if (!texture)
			return nullptr;
		D3D11_TEXTURE2D_DESC desc{};
		texture->GetDesc(&desc);
		const auto* target = a_settings.enabled ?
		                         Target(_hdr, kHdrFormat, desc.Width, desc.Height, kComposeBind, "HDRDisplay/CaptureHdr") :
		                         Target(_sdr, kSdrFormat, desc.Width, desc.Height, kComposeBind, "HDRDisplay/CaptureSdr");
		if (!target || !pipeline.ComposeToTarget(a_source, *target->uav, desc.Width, desc.Height, a_settings))
			return nullptr;
		return target;
	}

	const buffer::Texture2D* CaptureComposer::Copy(ID3D11DeviceContext& a_context, ID3D11Texture2D& a_frame)
	{
		D3D11_TEXTURE2D_DESC desc{};
		a_frame.GetDesc(&desc);
		const auto* target = Target(_frame, desc.Format, desc.Width, desc.Height, kFrameBind, "HDRDisplay/CaptureFrame");
		if (target)
			engine::CopyResourcePreservingOM(&a_context, target->resource.get(), &a_frame);
		return target;
	}
}
