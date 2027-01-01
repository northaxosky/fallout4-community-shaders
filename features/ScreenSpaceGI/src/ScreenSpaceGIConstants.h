#pragma once

#include <DirectXMath.h>

#include <cstddef>
#include <cstdint>

namespace cs::features::ssgi
{
	// FO4: fill the unchanged upstream b1 ABI from the world-camera record.
	struct alignas(16) Constants
	{
		DirectX::XMFLOAT4X4 PrevInvViewMat{};
		DirectX::XMFLOAT4 NDCToViewMul{}, NDCToViewAdd{};
		DirectX::XMFLOAT2 TexDim{}, RcpTexDim{}, FrameDim{}, RcpFrameDim{};
		float pad0{};
		std::uint32_t NumSlices{}, NumSteps{};
		float MinScreenRadius{}, AORadius{}, GIRadius{}, EffectRadius{}, Thickness{};
		DirectX::XMFLOAT2 DepthFadeRange{};
		float DepthFadeScaleConst{}, GISaturation{}, GIDistanceCompensation{};
		float GICompensationMaxDist{}, pad1{}, AOPower{}, GIStrength{};
		float DepthDisocclusion{}, NormalDisocclusion{};
		std::uint32_t MaxAccumFrames{};
		float BlurRadius{}, DistanceNormalisation{}, pad[2]{};
	};
	static_assert(sizeof(Constants) == 224);
	static_assert(offsetof(Constants, NumSlices) == 132);
	static_assert(offsetof(Constants, MaxAccumFrames) == 204);

	// FO4 preparation and deferred composition share b10.
	struct alignas(16) ConsumerCB
	{
		std::uint32_t GIActive{}, Tiled{}, Specular{};
		float Amount = 1;
		float Indirect = 1;
		std::uint32_t Preset{}, Combined{}, RejectSelf{};
		std::uint32_t ComplexAO{}, SourceMip{};
		float FilterRadius{};
		std::uint32_t FilterTaps{};
		std::uint32_t RenderWidth{}, RenderHeight{}, pad[2]{};
		bool operator==(const ConsumerCB&) const = default;
	};
	static_assert(sizeof(ConsumerCB) == 64 && offsetof(ConsumerCB, Indirect) == 16 && offsetof(ConsumerCB, RenderWidth) == 48);
}
