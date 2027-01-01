#include "ENBAdaptation.h"

#include "../EffectManager.h"
#include "../SettingManager.h"
#include "../TextureManager.h"

#include "Render/Annotation.h"
#include "Render/Engine.h"
#include "Render/FrameBuffer.h"
#include "Render/SharedFeatureData.h"
#include "Utils/CSUtil.h"
#include "Utils/Logging.h"
#include "World/Sky.h"

#include <cmath>
#include <cstring>

namespace
{
	// Mirrors the shared Effects11/AdaptationSunMaskPS.hlsl.
	struct alignas(16) SunMaskCB
	{
		DirectX::XMFLOAT4X4 CameraViewProj, CameraViewProjInverse;
		DirectX::XMFLOAT4 SunDirection, DynamicResolution, MaskParams;
	};
	static_assert(sizeof(SunMaskCB) == 176);
	constexpr float kSunMaskMarginRadians = DirectX::XMConvertToRadians(0.75f);
}

void ENBAdaptation::SetSunMask(uint32_t a_frame, const cs::render::ENBSettings& a_settings) noexcept
{
	ClearSunMask();
	if (a_settings.Enable && a_settings.EnableProceduralSun &&
		a_settings.SunBillboardTan > 0.0f && std::isfinite(a_settings.SunBillboardTan) &&
		a_settings.ProceduralSunDiskCos > 0.0f && a_settings.ProceduralSunDiskCos < 1.0f)
		sunMask = { a_frame, a_settings.ProceduralSunDiskCos, false };
}

void ENBAdaptation::ConfirmSunMask(uint32_t a_frame) noexcept
{
	sunMask.confirmed = sunMask.frame == a_frame && sunMask.diskCos > 0.0f;
}

void ENBAdaptation::ClearSunMask() noexcept
{
	sunMask = {};
}

void ENBAdaptation::Unload()
{
	EffectBase::Unload();
	ClearSunMask();
	ResetHistory();
	textureCurrent = {};
	textureSunMasked = {};
	sunMaskPS = nullptr;
	sunMaskCB = nullptr;
	sunMaskSampler = nullptr;
	sunMaskFailed = false;
}

bool ENBAdaptation::EnsureSunMaskResources()
{
	if (sunMaskPS && sunMaskCB && sunMaskSampler && textureSunMasked.srv && textureSunMasked.rtv)
		return true;

	auto* device = cs::engine::GetDevice();
	if (!device)
		return false;
	sunMaskPS = cs::util::CompilePixelShader("ENBAdaptation::SunMask", L"Data\\Shaders\\Effects11\\AdaptationSunMaskPS.hlsl");
	if (!sunMaskPS)
		return false;

	D3D11_BUFFER_DESC desc{};
	desc.ByteWidth = sizeof(SunMaskCB);
	desc.Usage = D3D11_USAGE_DYNAMIC;
	desc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
	desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
	if (FAILED(device->CreateBuffer(&desc, nullptr, sunMaskCB.put())))
		return false;

	cs::render::annotation::SetName(sunMaskCB.get(), "ENBAdaptation::SunMaskCB");
	D3D11_SAMPLER_DESC sampler{};
	sampler.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
	sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
	sampler.ComparisonFunc = D3D11_COMPARISON_NEVER;
	sampler.MaxLOD = D3D11_FLOAT32_MAX;
	if (FAILED(device->CreateSamplerState(&sampler, sunMaskSampler.put())))
		return false;

	textureSunMasked = CreateTexture(256, 256, DXGI_FORMAT_R11G11B10_FLOAT, "ENBAdaptation::TextureSunMasked");
	return textureSunMasked.srv && textureSunMasked.rtv;
}

ID3D11ShaderResourceView* ENBAdaptation::MaskProceduralSun(ID3D11ShaderResourceView* a_source)
{
	if (!sunMask.confirmed || sunMaskFailed || sunMask.frame != cs::engine::GetFrameCount() ||
		cs::engine::IsInterior() || cs::engine::IsSkyHidden() || !(cs::engine::SunDiscVisibility() > 0.0f))
		return a_source;
	float x, y, z;
	if (!cs::engine::TryGetSunDiscDirectionWS(x, y, z))
		return a_source;
	const auto camera = cs::engine::GetCapturedWorldCameraRecord(sunMask.frame);
	if (!camera)
		return a_source;

	// FO4: unproject around the camera origin. DirectX uses row vectors and the shared shader uses mul(M, v).
	using namespace DirectX;
	auto view = XMLoadFloat4x4(&camera->View);
	view.r[3] = XMVectorSet(0, 0, 0, 1);
	const auto vp = XMMatrixMultiply(view, XMLoadFloat4x4(&camera->ProjectionUnjittered));
	const auto clip = XMVector4Transform(XMVectorSet(x, y, z, 0), vp);
	if (!(XMVectorGetW(clip) > 1e-5f))
		return a_source;
	XMVECTOR determinant;
	const auto inverse = XMMatrixInverse(&determinant, vp);
	if (!std::isfinite(XMVectorGetX(determinant)) || XMVectorGetX(determinant) == 0.0f)
		return a_source;

	SunMaskCB constants{};
	XMStoreFloat4x4(&constants.CameraViewProj, XMMatrixTranspose(vp));
	XMStoreFloat4x4(&constants.CameraViewProjInverse, XMMatrixTranspose(inverse));
	if (!cs::engine::HasFiniteMatrix(constants.CameraViewProj) || !cs::engine::HasFiniteMatrix(constants.CameraViewProjInverse))
		return a_source;
	const float maskAngle = std::acos(sunMask.diskCos) + kSunMaskMarginRadians;
	const float sampleAngle = maskAngle + kSunMaskMarginRadians;
	constants.SunDirection = { x, y, z, 0.0f };
	// FO4: TextureCurrent is made from the resolved ISHDR scene and covers the full UV range.
	constants.DynamicResolution = { 1, 1, 1, 1 };
	constants.MaskParams = { std::cos(maskAngle), std::cos(sampleAngle), std::sin(sampleAngle), 0.0f };

	try {
		sunMaskFailed = !EnsureSunMaskResources();
	} catch (...) {
		sunMaskFailed = true;
	}
	if (sunMaskFailed) {
		cs::log::Get("cs.feature.effects11")->warn("Could not create the adaptation sun mask. Metering the unmodified scene until the preset reloads.");
		return a_source;
	}

	auto* context = cs::engine::GetImmediateContext();
	D3D11_MAPPED_SUBRESOURCE mapped{};
	if (FAILED(context->Map(sunMaskCB.get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped)))
		return a_source;
	std::memcpy(mapped.pData, &constants, sizeof(constants));
	context->Unmap(sunMaskCB.get(), 0);

	const cs::render::annotation::ScopedEvent event{ "Effects11::AdaptationSunMask" };
	auto* sampler = sunMaskSampler.get();
	context->PSSetSamplers(0, 1, &sampler);
	const bool drawn = EffectManager::GetSingleton().CopyTexture(a_source, textureSunMasked.rtv.get(), false, sunMaskPS.get(), sunMaskCB.get());
	context->OMSetRenderTargets(0, nullptr, nullptr);
	return drawn ? textureSunMasked.srv.get() : a_source;
}

void ENBAdaptation::Execute()
{
	const auto [texturePreviousName, textureAdaptationName] = GetTextureNames();
	const bool hasHistory = outputTextureName != nullptr;
	outputTextureName = nullptr;

	auto& textureManager = TextureManager::GetSingleton();

	auto* currentSRV = textureManager.GetDownsampleTextureBlurry();
	if (!currentSRV) {
		return RejectPass();
	}

	SetShaderResourceVariable("TextureCurrent", MaskProceduralSun(currentSRV));

	// Without Downsample, Draw can still sample the scene directly
	if ((!textureCurrent.rtv || !textureCurrent.srv) && GetEnabledHelper("Downsample"))
		return RejectPass();
	if (ExecuteTechnique("Downsample", textureCurrent))
		SetShaderResourceVariable("TextureCurrent", textureCurrent.srv.get());

	// Set input texture (previous frame's adaptation value)
	auto* texturePrevious = textureManager.GetCommonTexture(texturePreviousName);
	if (!texturePrevious || !texturePrevious->rtv || !texturePrevious->srv) {
		return RejectPass();
	}
	if (!hasHistory) {
		static constexpr float neutral[4] = { 1.0f };
		cs::engine::GetImmediateContext()->ClearRenderTargetView(texturePrevious->rtv.get(), neutral);
	}
	SetShaderResourceVariable("TexturePrevious", texturePrevious->srv.get());

	// Execute adaptation technique, writing to output texture
	auto* textureAdaptation = textureManager.GetCommonTexture(textureAdaptationName);
	if (!textureAdaptation || !textureAdaptation->rtv || !textureAdaptation->srv) {
		return RejectPass();
	}
	if (ExecuteTechnique("Draw", *textureAdaptation))
		outputTextureName = textureAdaptationName;
	// FO4: Fallout 4 presets can switch Draw off through its UIBinding to hold the exposure, so the last result stays the output.
	else if (hasHistory)
		outputTextureName = texturePreviousName;
}

std::pair<const char*, const char*> ENBAdaptation::GetTextureNames() const
{
	const bool swap = outputTextureName && std::string_view(outputTextureName) == "TextureAdaptationSwap";
	return swap ? std::pair{ "TextureAdaptationSwap", "TextureAdaptation" } : std::pair{ "TextureAdaptation", "TextureAdaptationSwap" };
}

ID3D11ShaderResourceView* ENBAdaptation::GetOutputSRV() const
{
	if (!outputTextureName)
		return nullptr;
	auto* texture = TextureManager::GetSingleton().FindCommonTexture(outputTextureName);
	return texture ? texture->srv.get() : nullptr;
}

void ENBAdaptation::UpdateEffectVariables()
{
	auto& settingManager = SettingManager::GetSingleton();

	if (!idsCached) {
		idForceMinMax = settingManager.GetSettingID("ForceMinMaxValues", "ADAPTATION");
		idAdaptTime = settingManager.GetSettingID("AdaptationTime", "ADAPTATION");
		idAdaptMin = settingManager.GetSettingID("AdaptationMin", "ADAPTATION");
		idAdaptMax = settingManager.GetSettingID("AdaptationMax", "ADAPTATION");
		idAdaptSens = settingManager.GetSettingID("AdaptationSensitivity", "ADAPTATION");
		idsCached = true;
	}

	auto forceMinMaxValues = settingManager.GetValue<bool>(idForceMinMax);

	float adaptationTime = settingManager.GetValue<float>(idAdaptTime);
	// FO4: the frame time is the chain's own Timer.w, a wall-clock delta.
	float deltaTime = EffectManager::GetSingleton().GetCommonData().timer[3];

	float4 adaptationParameters{};
	adaptationParameters.x = !forceMinMaxValues ? 0.0f : settingManager.GetValue<float>(idAdaptMin);
	adaptationParameters.y = !forceMinMaxValues ? 65535.0f : settingManager.GetValue<float>(idAdaptMax);
	adaptationParameters.z = settingManager.GetValue<float>(idAdaptSens);
	adaptationParameters.w = outputTextureName && adaptationTime > 0.0f ? std::clamp(deltaTime / adaptationTime, 0.0f, 1.0f) : 1.0f;

	SetVectorVariable("AdaptationParameters", &adaptationParameters, sizeof(adaptationParameters));
}

void ENBAdaptation::CreateEffectTextures()
{
	outputTextureName = nullptr;
	textureCurrent = CreateTexture(16, 16, DXGI_FORMAT_R32_FLOAT, "ENBAdaptation::TextureCurrent");
}
