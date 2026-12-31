#include "ForwardDraws.h"

#include "ExtendedMaterials.h"
#include "MaterialTags.h"
#include "Render/ForwardDraw.h"
#include "Render/PrepassLane.h"
#include "Render/ShaderInjection.h"
#include "Render/ShaderObservers.h"
#include "Render/ShaderSubclassHooks.h"
#include "Render/SubstrateSlots.h"
#include "ShaderDefines.h"
#include "Utils/CSBuffer.h"

#include "RE/B/BSGeometry.h"
#include "RE/B/BSLightingShaderProperty.h"
#include "RE/B/BSRenderPass.h"
#include "RE/N/NiTexture.h"

#include <array>
#include <bit>

namespace cs::features::true_pbr
{
	namespace
	{
		// HLSL TruePBRForwardDraw in FO4/TruePBR/Forward.hlsli.
		struct ForwardDrawCB
		{
			engine::PrepassLanePayload lane;
			float lightingToWorld[3][4]{ { 1.0f }, { 0.0f, 1.0f }, { 0.0f, 0.0f, 1.0f } };
		};
		static_assert(sizeof(ForwardDrawCB) == 64);

		// BSLighting technique: bit 1 skinned, base technique 1 in bits 8-13.
		constexpr std::uint32_t kSkinned = 1u << 1;
		constexpr std::uint32_t kBaseTechniqueMask = 0x3F00;
		constexpr std::uint32_t kEnvmap = 0x0100;

		struct ForwardDrawState
		{
			ForwardDrawCB constants;
			std::array<ID3D11ShaderResourceView*, render::kTruePBRForwardTexturesSlot.count> textures{};
		};

		thread_local ForwardDrawState t_draw;
		buffer::CachedConstantBuffer<ForwardDrawCB> g_buffer;

		// Those vertex shaders light in world space, the others in model space.
		[[nodiscard]] bool LightsInWorldSpace(std::uint32_t a_technique) noexcept
		{
			return (a_technique & kSkinned) != 0 || (a_technique & kBaseTechniqueMask) == kEnvmap;
		}

		void OnForwardDraw(const render::forward_draw::Draw& a_draw)
		{
			t_draw = {};
			if (!a_draw.pass)
				return;
			engine::PrepassDrawContext context(a_draw.pass, engine::PrepassBakePath::kImmediate);
			const auto* property = context.LightingProperty();
			if (!property || !property->material)
				return;
			const auto record = Tags().Lookup(property->material);
			const auto& object = record.Object();
			if (object.id == 0)
				return;
			engine::BindShaderVariant(&kForwardDraw);
			auto& lane = t_draw.constants.lane;
			lane.recordId = object.id;
			lane.scalarBits = std::bit_cast<std::uint32_t>(property->emitColorScale);
			for (std::size_t index = 0; index < t_draw.textures.size(); ++index) {
				const auto* texture = object.textures[index];
				const auto* renderer = texture ? texture->rendererTexture : nullptr;
				if (!renderer || !renderer->srView)
					continue;
				t_draw.textures[index] = reinterpret_cast<ID3D11ShaderResourceView*>(renderer->srView);
				lane.texturesBound |= static_cast<std::uint16_t>(1u << index);
			}
			if (const auto* geometry = a_draw.pass->geometry; geometry && !LightsInWorldSpace(a_draw.pass->passEnum)) {
				const auto& rotate = geometry->world.rotate;
				for (std::size_t column = 0; column < 3; ++column) {
					t_draw.constants.lightingToWorld[0][column] = rotate.entry[column].x;
					t_draw.constants.lightingToWorld[1][column] = rotate.entry[column].y;
					t_draw.constants.lightingToWorld[2][column] = rotate.entry[column].z;
				}
			}
		}

		void EndForwardDraw(RE::BSShader*, RE::BSRenderPass*) noexcept
		{
			engine::BindShaderVariant(nullptr);
		}
	}

	void SubscribeForwardDraws(Feature& a_owner)
	{
		render::forward_draw::Subscribe(&a_owner, "True PBR forward draws", { engine::ShaderInjectionTarget::kBsLighting }, &OnForwardDraw);
		engine::ObserveShaderGeometry(engine::ShaderInjectionTarget::kBsLighting, { nullptr, &EndForwardDraw });
	}

	void CreateForwardDrawBuffer()
	{
		g_buffer.Create("TruePBR/ForwardDraw");
	}

	void BindForwardDraw(ID3D11DeviceContext* a_context)
	{
		auto* buffer = g_buffer.Update(t_draw.constants);
		engine::BindInjectionConstantBuffers(a_context, render::kTruePBRForwardDrawSlot, 1, &buffer);
		engine::BindInjectionShaderResources(a_context, render::kTruePBRForwardTexturesSlot.first, render::kTruePBRForwardTexturesSlot.count, t_draw.textures.data());
		auto* displacement = t_draw.textures[static_cast<std::size_t>(engine::PrepassRecordTexture::kDisplacement)];
		if (displacement && engine::ActiveShaderInjectionVariantBinds(engine::ShaderInjectionTarget::kBsLighting, render::kHeightPyramidSlot))
			ExtendedMaterials::GetSingleton()->BindHeightPyramid(a_context, displacement, 0);
	}
}
