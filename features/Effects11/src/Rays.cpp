#include "Rays.h"

#include "Render/SharedDataLayout.h"
#include "Render/SubstrateSlots.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>

namespace cs::features::effects
{
	namespace
	{
		using winrt::com_ptr;
		using render::Extent;

		struct SunRaysData
		{
			float lightUV[2], uvScale[2], uvMax[2], blurFactor;
			UINT stepCount;
			float direction[3], billboardTan;
			float color[3], brightness;
			float exponent;
			UINT weighted, noise;
			float invWidth;
		};
		static_assert(sizeof(SunRaysData) == 80);

		struct VLData
		{
			int width, height, maxX, maxY;
		};
		static_assert(sizeof(VLData) == 16);

		Extent Half(Extent size)
		{
			return { (size.width + 1) / 2, (size.height + 1) / 2 };
		}

		D3D11_VIEWPORT Viewport(Extent size)
		{
			return { 0, 0, float(size.width), float(size.height), 0, 1 };
		}

		void Check(HRESULT hr)
		{
			if (FAILED(hr))
				throw std::runtime_error("Effects11 ray pass D3D11 error " + std::to_string(hr));
		}

		bool Matches(ID3D11View* view, Extent size)
		{
			com_ptr<ID3D11Resource> resource;
			view->GetResource(resource.put());
			auto texture = resource.try_as<ID3D11Texture2D>();
			if (!texture)
				return false;
			D3D11_TEXTURE2D_DESC desc{};
			texture->GetDesc(&desc);
			return desc.Width == size.width && desc.Height == size.height && desc.SampleDesc.Count == 1;
		}

		bool ValidView(ID3D11ShaderResourceView* view, D3D11_SRV_DIMENSION type, DXGI_FORMAT format)
		{
			if (!view)
				return false;
			D3D11_SHADER_RESOURCE_VIEW_DESC desc{};
			view->GetDesc(&desc);
			return desc.ViewDimension == type && desc.Format == format &&
			       (type == D3D11_SRV_DIMENSION_TEXTURECUBE ? desc.TextureCube.MostDetailedMip : desc.Texture2D.MostDetailedMip) == 0;
		}

		// Both upstream shaders unproject a direction from the camera origin. FO4's
		// view may retain translation after the engine's position adjustment.
		bool PrepareFrame(const RayFrame& frame, render::FrameDataCB& data)
		{
			using namespace DirectX;
			const auto size = frame.size.render;
			const auto full = frame.size.output;
			if (!frame.camera || !frame.target || !frame.linear || !frame.quad || !frame.vertex || !frame.layout || !frame.raster ||
			    !size.IsValid() || size.width > full.width || size.height > full.height ||
			    !ValidView(frame.depth, D3D11_SRV_DIMENSION_TEXTURE2D, DXGI_FORMAT_R32_FLOAT) ||
			    !Matches(frame.depth, full) || !Matches(frame.target, full))
				return false;
			D3D11_RENDER_TARGET_VIEW_DESC target{};
			frame.target->GetDesc(&target);
			if (target.ViewDimension != D3D11_RTV_DIMENSION_TEXTURE2D || target.Texture2D.MipSlice != 0)
				return false;

			const auto& camera = *frame.camera;
			const auto origin = engine::CameraWorldOrigin(camera);
			auto viewInverse = XMLoadFloat4x4(&camera.ViewInverse);
			viewInverse.r[3] = XMVectorSet(0, 0, 0, 1);
			const auto inverse = XMLoadFloat4x4(&camera.ProjectionInverse) * viewInverse;
			const XMFLOAT2 ratio{ float(size.width) / float(full.width), float(size.height) / float(full.height) };
			data = render::PackFrameData(camera, ratio, ratio, 0.5f / float(full.width));
			XMStoreFloat4x4(&data.CameraViewProjInverse, XMMatrixTranspose(inverse));
			data.CameraPosAdjust = { origin.x, origin.y, origin.z, 0 };
			return engine::HasFiniteMatrix(data.CameraViewProjInverse) &&
			       std::isfinite(origin.x) && std::isfinite(origin.y) && std::isfinite(origin.z);
		}

		bool PrepareLight(const RayFrame& frame, SunRaysData& data)
		{
			using namespace DirectX;
			const auto& light = frame.light;
			const auto peak = *std::max_element(light.color.begin(), light.color.end());
			if (!(peak > 1e-4f) || !(light.billboardTan > 0) || !(light.multiplier > 0) ||
			    !std::isfinite(light.billboardTan) || !std::isfinite(peak))
				return false;

			const auto& dir = light.direction;
			if (!std::isfinite(dir[0]) || !std::isfinite(dir[1]) || !std::isfinite(dir[2]))
				return false;
			const auto vector = XMVector3Normalize(XMVectorSet(dir[0], dir[1], dir[2], 0.0f));
			const auto clip = XMVector4Transform(vector, XMLoadFloat4x4(&frame.camera->ViewProjection));
			const float w = XMVectorGetW(clip);
			if (!(w > 1e-6f))
				return false;
			const float x = XMVectorGetX(clip) / w;
			const float y = XMVectorGetY(clip) / w;
			if (!(std::abs(x) < 2.5f && std::abs(y) < 2.5f))
				return false;

			const auto half = Half(frame.size.render);
			const auto full = Half(frame.size.output);
			data.lightUV[0] = 0.5f + 0.5f * x;
			data.lightUV[1] = 0.5f - 0.5f * y;
			data.uvScale[0] = float(half.width) / float(full.width);
			data.uvScale[1] = float(half.height) / float(full.height);
			data.uvMax[0] = (float(half.width) - 0.5f) / float(full.width);
			data.uvMax[1] = (float(half.height) - 0.5f) / float(full.height);
			data.direction[0] = XMVectorGetX(vector);
			data.direction[1] = XMVectorGetY(vector);
			data.direction[2] = XMVectorGetZ(vector);
			data.billboardTan = light.billboardTan;
			data.brightness = peak;
			data.exponent = light.sun ? 32.0f : 4.0f;
			data.invWidth = 1.0f / float(frame.size.render.width);
			const float amount = std::clamp((light.color[0] + light.color[1] + light.color[2]) * 3.0f, 0.0f, 1.0f);
			const float skyAmount = light.skyAmount * light.multiplier;
			for (int i = 0; i < 3; ++i) {
				const float tint = (light.color[i] + 1e-5f) / peak;
				if (!light.sun)
					data.color[i] = light.color[i] * light.multiplier;
				else if (light.linearMath)
					data.color[i] = tint * light.multiplier + light.horizon[i] * skyAmount;
				else
					data.color[i] = light.color[i] * tint * (1.5f * light.multiplier) + light.horizon[i] * tint * (amount * skyAmount * 0.5f);
				if (!std::isfinite(data.color[i]))
					return false;
			}
			return true;
		}

		struct Surface
		{
			com_ptr<ID3D11ShaderResourceView> srv;
			com_ptr<ID3D11RenderTargetView> rtv;
			com_ptr<ID3D11UnorderedAccessView> uav;

			Surface() = default;
			Surface(ID3D11Device* device, Extent size, DXGI_FORMAT format, bool blur)
			{
				const UINT flags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET | (blur ? D3D11_BIND_UNORDERED_ACCESS : 0u);
				D3D11_TEXTURE2D_DESC desc{ size.width, size.height, 1, 1, format, { 1, 0 }, D3D11_USAGE_DEFAULT, flags };
				com_ptr<ID3D11Texture2D> texture;
				Check(device->CreateTexture2D(&desc, nullptr, texture.put()));
				Check(device->CreateShaderResourceView(texture.get(), nullptr, srv.put()));
				Check(device->CreateRenderTargetView(texture.get(), nullptr, rtv.put()));
				if (blur)
					Check(device->CreateUnorderedAccessView(texture.get(), nullptr, uav.put()));
			}
		};

		template <class T>
		com_ptr<ID3D11Buffer> Constants(ID3D11Device* device)
		{
			static_assert(sizeof(T) % 16 == 0);
			const D3D11_BUFFER_DESC desc{ sizeof(T), D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER };
			com_ptr<ID3D11Buffer> buffer;
			Check(device->CreateBuffer(&desc, nullptr, buffer.put()));
			return buffer;
		}
	}

	struct Rays::Pipeline
	{
		com_ptr<ID3D11Buffer> cameraCB, blurCB, lightCB;
		com_ptr<ID3D11BlendState> additive;
		std::array<com_ptr<ID3D11PixelShader>, 4> raymarch;
		std::array<com_ptr<ID3D11PixelShader>, 2> mask;
		com_ptr<ID3D11PixelShader> apply, radial, composite;
		com_ptr<ID3D11ComputeShader> horizontal, vertical;
		std::array<bool, 4> triedVolume{};
		std::array<bool, 2> triedShafts{};
		Surface a, b, linearDepth;
		Extent allocated{};

		explicit Pipeline(ID3D11Device* device)
		{
			cameraCB = Constants<render::FrameDataCB>(device);
			blurCB = Constants<VLData>(device);
			lightCB = Constants<SunRaysData>(device);
			D3D11_BLEND_DESC desc{};
			auto& blend = desc.RenderTarget[0];
			blend.BlendEnable = TRUE;
			blend.SrcBlend = blend.DestBlend = D3D11_BLEND_ONE;
			blend.BlendOp = blend.BlendOpAlpha = D3D11_BLEND_OP_ADD;
			blend.SrcBlendAlpha = D3D11_BLEND_ZERO;
			blend.DestBlendAlpha = D3D11_BLEND_ONE;
			blend.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_RED | D3D11_COLOR_WRITE_ENABLE_GREEN | D3D11_COLOR_WRITE_ENABLE_BLUE;
			Check(device->CreateBlendState(&desc, additive.put()));
		}

		// Compile only requested stages and shadow combinations. A failed variant
		// leaves the other path available and is not recompiled on every frame.
		bool PrepareVolume(const Compiler& compiler, unsigned variant)
		{
			if (!triedVolume[variant]) {
				triedVolume[variant] = true;
				Defines defs{ { "CLOUD_SHADOWS_SUN_DIRECTION", "SharedData::SunDirection.xyz" } };
				if (variant & 1)
					defs.emplace_back("TERRAIN_SHADOWS", "1");
				if (variant & 2)
					defs.emplace_back("CLOUD_SHADOWS", "1");
				raymarch[variant] = compiler.pixel(L"Effects11\\RaymarchVolumetricRaysPS.hlsl", defs);
				if (!apply)
					apply = compiler.pixel(L"Effects11\\ApplyVolumetricRaysPS.hlsl", {});
				const auto* blur = L"Effects11\\BlurVolumetricRaysCS.hlsl";
				if (!horizontal)
					horizontal = compiler.compute(blur, { { "HORIZONTAL", "1" } });
				if (!vertical)
					vertical = compiler.compute(blur, {});
			}
			return raymarch[variant] && apply && horizontal && vertical;
		}

		bool PrepareShafts(const Compiler& compiler, bool clouds)
		{
			if (!triedShafts[clouds]) {
				triedShafts[clouds] = true;
				Defines defs{ { "MASK", "1" } };
				if (clouds)
					defs.emplace_back("CLOUD_SHADOWS", "1");
				const auto* file = L"Effects11\\SunRaysPS.hlsl";
				mask[clouds] = compiler.pixel(file, defs);
				if (!radial)
					radial = compiler.pixel(file, { { "BLUR", "1" } });
				if (!composite)
					composite = compiler.pixel(file, { { "COMPOSITE", "1" } });
			}
			return mask[clouds] && radial && composite;
		}

		void Resize(ID3D11Device* device, Extent size, bool volume)
		{
			if (size == allocated && (!volume || linearDepth.srv))
				return;
			// The two paths never overlap. Reuse the half-resolution ping-pong pair.
			UINT support{};
			const bool needsFloat = volume && (FAILED(device->CheckFormatSupport(DXGI_FORMAT_R16_FLOAT, &support)) ||
			                                    !(support & D3D11_FORMAT_SUPPORT_TYPED_UNORDERED_ACCESS_VIEW));
			const auto format = needsFloat ? DXGI_FORMAT_R32_FLOAT : DXGI_FORMAT_R16_FLOAT;
			Surface newA(device, size, format, volume);
			Surface newB(device, size, format, volume);
			Surface depth = volume ? Surface(device, size, DXGI_FORMAT_R32_FLOAT, false) : Surface{};
			a = std::move(newA);
			b = std::move(newB);
			linearDepth = std::move(depth);
			allocated = size;
		}

		void DrawVolume(ID3D11DeviceContext* context, const RayFrame& frame, unsigned variant)
		{
			const auto size = Half(frame.size.render);
			const auto half = Viewport(size);
			ID3D11RenderTargetView* targets[]{ a.rtv.get(), linearDepth.rtv.get() };
			context->OMSetRenderTargets(2, targets, nullptr);
			context->RSSetViewports(1, &half);
			context->OMSetBlendState(nullptr, nullptr, UINT_MAX);
			context->PSSetShader(raymarch[variant].get(), nullptr, 0);
			context->Draw(4, 0);
			context->OMSetRenderTargets(0, nullptr, nullptr);

			const VLData data{ int(size.width), int(size.height), int(size.width) - 1, int(size.height) - 1 };
			auto* cb = blurCB.get();
			context->UpdateSubresource(cb, 0, nullptr, &data, 0, 0);
			context->CSSetConstantBuffers(1, 1, &cb);
			ID3D11ShaderResourceView* empty[2]{};
			const auto blur = [&](ID3D11ComputeShader* shader, const Surface& source, const Surface& output, UINT x, UINT y) {
				ID3D11ShaderResourceView* views[]{ source.srv.get(), linearDepth.srv.get() };
				auto* uav = output.uav.get();
				context->CSSetShader(shader, nullptr, 0);
				context->CSSetShaderResources(0, 2, views);
				context->CSSetUnorderedAccessViews(0, 1, &uav, nullptr);
				context->Dispatch(x, y, 1);
				uav = nullptr;
				context->CSSetUnorderedAccessViews(0, 1, &uav, nullptr);
				context->CSSetShaderResources(0, 2, empty);
			};
			// BlurVolumetricRaysCS loads 12 halo lanes on either side of its 256 lanes.
			constexpr UINT step = 256 - 2 * 12;
			blur(horizontal.get(), a, b, (size.width + step - 1) / step, size.height);
			blur(vertical.get(), b, a, size.width, (size.height + step - 1) / step);

			const auto full = Viewport(frame.size.render);
			context->OMSetRenderTargets(1, &frame.target, nullptr);
			context->RSSetViewports(1, &full);
			context->OMSetBlendState(additive.get(), nullptr, UINT_MAX);
			context->PSSetShader(apply.get(), nullptr, 0);
			context->PSSetConstantBuffers(1, 1, &cb);
			ID3D11ShaderResourceView* views[]{ a.srv.get(), linearDepth.srv.get() };
			context->PSSetShaderResources(0, 2, views);
			context->Draw(4, 0);
			context->PSSetShaderResources(0, 2, empty);
			context->OMSetRenderTargets(0, nullptr, nullptr);
		}

		void DrawShafts(ID3D11DeviceContext* context, const RayFrame& frame, SunRaysData data, bool clouds)
		{
			const auto half = Viewport(Half(frame.size.render));
			const auto full = Viewport(frame.size.render);
			auto* cb = lightCB.get();
			context->PSSetConstantBuffers(1, 1, &cb);
			const auto draw = [&](ID3D11PixelShader* shader, ID3D11RenderTargetView* output, ID3D11ShaderResourceView* input, bool final = false) {
				context->UpdateSubresource(cb, 0, nullptr, &data, 0, 0);
				context->OMSetRenderTargets(1, &output, nullptr);
				context->RSSetViewports(1, final ? &full : &half);
				context->OMSetBlendState(final ? additive.get() : nullptr, nullptr, UINT_MAX);
				context->PSSetShader(shader, nullptr, 0);
				context->PSSetShaderResources(0, 1, &input);
				context->Draw(4, 0);
				input = nullptr;
				context->PSSetShaderResources(0, 1, &input);
			};
			static constexpr UINT steps[3][5] = { { 7, 6, 5, 4, 4 }, { 7, 6, 6, 5, 4 }, { 7, 7, 6, 5, 4 } };
			static constexpr UINT compositeSteps[5] = { 8, 8, 7, 6, 4 };
			static constexpr float shortBlur[5] = { 0.15f, 0.3f, 0.6f, 0.3f, 0.9f };
			static constexpr float longBlur[5] = { 0.4f, 0.7f, 0.6f, 1.0f, 0.9f };
			const int type = std::clamp(frame.light.type, 0, 4);
			const int quality = std::clamp(frame.light.quality, -2, 2) + 2;
			draw(mask[clouds].get(), a.rtv.get(), nullptr);
			data.blurFactor = shortBlur[type];
			data.stepCount = steps[0][quality];
			draw(radial.get(), b.rtv.get(), a.srv.get());
			data.blurFactor = longBlur[type];
			data.stepCount = steps[1][quality];
			data.weighted = data.noise = 1;
			draw(radial.get(), a.rtv.get(), b.srv.get());
			data.blurFactor = shortBlur[type];
			data.stepCount = steps[2][quality];
			data.weighted = 0;
			draw(radial.get(), b.rtv.get(), a.srv.get());
			data.stepCount = compositeSteps[quality];
			data.noise = quality == 4;
			draw(composite.get(), frame.target, b.srv.get(), true);
			context->OMSetRenderTargets(0, nullptr, nullptr);
		}
	};

	Rays::Rays() = default;
	Rays::~Rays() = default;

	void Rays::Reset()
	{
		pipeline.reset();
	}

	Rays::Result Rays::Draw(ID3D11DeviceContext* context, const RayFrame& frame, const Compiler& compiler)
	{
		if (!context || (!frame.volume && !(frame.light.multiplier > 0)))
			return {};
		render::FrameDataCB camera{};
		if (!PrepareFrame(frame, camera))
			return { .failed = true };
		SunRaysData data{};
		const bool shafts = PrepareLight(frame, data);
		if (!frame.volume && !shafts)
			return {};

		com_ptr<ID3D11Device> device;
		context->GetDevice(device.put());
		if (!pipeline)
			pipeline = std::make_unique<Pipeline>(device.get());
		auto& pass = *pipeline;
		const bool clouds = ValidView(frame.clouds, D3D11_SRV_DIMENSION_TEXTURECUBE, DXGI_FORMAT_R8_UNORM);
		const bool terrain = ValidView(frame.terrain, D3D11_SRV_DIMENSION_TEXTURE2D, DXGI_FORMAT_R16G16_UNORM);
		const unsigned variant = (terrain ? 1u : 0u) | (clouds ? 2u : 0u);
		Result result;
		result.volume = frame.volume && pass.PrepareVolume(compiler, variant);
		result.shafts = shafts && pass.PrepareShafts(compiler, clouds);
		result.failed = result.volume != frame.volume || result.shafts != shafts;
		if (!result.volume && !result.shafts)
			return result;
		pass.Resize(device.get(), Half(frame.size.output), result.volume);

		const UINT stride = sizeof(float) * 5, offset = 0;
		context->IASetVertexBuffers(0, 1, &frame.quad, &stride, &offset);
		context->IASetInputLayout(frame.layout);
		context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
		context->VSSetShader(frame.vertex, nullptr, 0);
		context->RSSetState(frame.raster);
		context->OMSetDepthStencilState(nullptr, 0);

		auto* cb = pass.cameraCB.get();
		context->UpdateSubresource(cb, 0, nullptr, &camera, 0, 0);
		context->PSSetConstantBuffers(render::kFrameDataSlot, 1, &cb);
		context->PSSetSamplers(0, 1, &frame.linear);
		context->PSSetShaderResources(render::kCanonicalDepthSlot.first, 1, &frame.depth);
		if (clouds)
			context->PSSetShaderResources(render::kCloudShadowsSlot.first, 1, &frame.clouds);
		if (terrain)
			context->PSSetShaderResources(render::kTerrainShadowsHeightSlot.first, 1, &frame.terrain);
		if (result.volume)
			pass.DrawVolume(context, frame, variant);
		if (result.shafts)
			pass.DrawShafts(context, frame, data, clouds);
		return result;
	}
}
