#include "LandscapeSeams.h"

#include "Log.h"
#include "PCH.h"
#include "Render/Annotation.h"
#include "Render/Engine.h"
#include "Render/FrameBindings.h"
#include "Render/HookRegistry.h"
#include "Render/PrepassLane.h"
#include "Render/PrepassTechnique.h"
#include "Render/ShaderObservers.h"
#include "Render/SubstrateSlots.h"
#include "World/CellReader.h"

#include "RE/B/BGSTextureSet.h"
#include "RE/B/BSGeometry.h"
#include "RE/B/BSRenderPass.h"
#include "RE/B/BSTriShape.h"
#include "RE/N/NiTexture.h"
#include "RE/T/TESLandTexture.h"
#include "RE/T/TESObjectCELL.h"
#include "RE/T/TESObjectLAND.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <compare>
#include <map>
#include <memory>
#include <mutex>
#include <numeric>
#include <optional>
#include <set>
#include <shared_mutex>
#include <unordered_map>
#include <utility>
#include <vector>

namespace cs::features::shader_fixes
{
	namespace
	{
		auto* L = cs::log::Get("cs.shaderfixes.landscapeseams");

		// FO4: the engine draws four layers per quad, Skyrim six.
		constexpr std::size_t kEngineLayers = engine::kPrepassRecordLayers;
		constexpr std::size_t kExtraLayers = 2;
		constexpr std::size_t kMaxLayers = kEngineLayers + kExtraLayers;
		constexpr std::size_t kTexturesPerExtra = 4;  // color, normal, _s, RMAOS

		constexpr int kSide = static_cast<int>(engine::kLandQuadSide);
		constexpr int kGridMax = kSide - 1;
		constexpr float kQuadSize = 2048.0f;
		constexpr int kBlendRadius = 3;
		// The height blend sharpens weights, so a few steps already show a line.
		constexpr float kMinDelta = 2.0f / 255.0f;
		constexpr float kMinLayerWeight = 4.0f / 255.0f;

		using LayerGrid = std::array<std::uint8_t, engine::kLandQuadVertices>;
		using LayerWeights = std::array<float, kMaxLayers>;

		constexpr int VertexIndex(int a_x, int a_y) noexcept { return a_y * kSide + a_x; }

		struct QuadKey
		{
			std::int32_t x;
			std::int32_t y;

			auto operator<=>(const QuadKey&) const = default;
		};

		// What a border vertex blends to, and the textures it borrows for that.
		struct Blend
		{
			std::array<LayerGrid, kMaxLayers> weights{};
			std::array<RE::BGSTextureSet*, kExtraLayers> extras{};

			bool operator==(const Blend&) const = default;
		};

		struct Resources
		{
			Blend blend;
			winrt::com_ptr<ID3D11ShaderResourceView> weights;
			winrt::com_ptr<ID3D11ShaderResourceView> quad;
			std::array<RE::NiPointer<RE::NiTexture>, kExtraLayers * kTexturesPerExtra> textures;
		};

		// Kept after its cell unloads, so later neighbors still blend against it.
		struct Quad
		{
			std::array<RE::BGSTextureSet*, kEngineLayers> slots{};
			std::array<LayerGrid, kEngineLayers> weights{};
			std::array<RE::BGSTextureSet*, kExtraLayers> extras{};
			bool extrasValid = false;
			bool pbr = false;
			const RE::BSTriShape* geometry = nullptr;  // null once unloaded

			[[nodiscard]] float Total(int a_vertex) const noexcept
			{
				float total = 0.0f;
				for (const auto& layer : weights)
					total += layer[a_vertex];
				return total;
			}

			// A repeated texture resolves to its first layer.
			[[nodiscard]] std::optional<std::size_t> LayerOf(const RE::BGSTextureSet* a_texture) const noexcept
			{
				if (const auto slot = std::ranges::find(slots, a_texture); slot != slots.end())
					return static_cast<std::size_t>(slot - slots.begin());
				if (const auto extra = std::ranges::find(extras, a_texture); extra != extras.end())
					return kEngineLayers + static_cast<std::size_t>(extra - extras.begin());
				return std::nullopt;
			}

			[[nodiscard]] const RE::BGSTextureSet* Texture(std::size_t a_layer) const noexcept
			{
				return a_layer < kEngineLayers ? slots[a_layer] : extras[a_layer - kEngineLayers];
			}

			// Normalized weights by layer.
			[[nodiscard]] LayerWeights Weights(int a_vertex) const noexcept
			{
				LayerWeights result{};
				const float total = Total(a_vertex);
				for (std::size_t slot = 0; total > 0.0f && slot < kEngineLayers; ++slot) {
					if (slots[slot])
						result[*LayerOf(slots[slot])] += weights[slot][a_vertex] / total;
				}
				return result;
			}
		};

		// Another quad that owns a vertex, and the vertex's index there.
		struct Sharer
		{
			const Quad* quad;
			int vertex;
		};

		[[nodiscard]] RE::BGSTextureSet* DefaultLandTextureSet()
		{
			static REL::Relocation<RE::TESLandTexture**> texture{ RE::ID::TESObjectLAND::DefaultTexture };
			return *texture ? (*texture)->textureSet : nullptr;
		}

		// The layers CreateGeometry draws: equal texture sets merge, four remain.
		void ReadLayers(const RE::TESObjectLAND::LoadedLandData& a_land, std::size_t a_quad, Quad& a_out)
		{
			const auto* base = a_land.defQuadTexture[a_quad];
			auto* const baseSet = base ? base->textureSet : nullptr;
			a_out.slots[0] = baseSet ? baseSet : DefaultLandTextureSet();

			std::array<const RE::BGSTextureSet*, engine::kLandQuadLayers> merged{};
			std::array<std::optional<std::size_t>, engine::kLandQuadLayers> slotOf;
			std::size_t count = 0;
			for (std::size_t layer = 0; layer < engine::kLandQuadLayers; ++layer) {
				const auto* texture = a_land.quadTextureArray[a_quad][layer];
				auto* const set = texture ? texture->textureSet : nullptr;
				// The base takes whatever weight the other layers leave.
				if (!set || set == baseSet)
					continue;
				const auto end = merged.begin() + count;
				const auto found = std::find(merged.begin(), end, set);
				if (found == end) {
					merged[count++] = set;
					if (count < kEngineLayers)
						a_out.slots[count] = set;
				}
				slotOf[layer] = static_cast<std::size_t>(found - merged.begin()) + 1;
			}

			for (std::size_t vertex = 0; vertex < engine::kLandQuadVertices; ++vertex) {
				std::array<int, engine::kLandQuadLayers + 1> weights{};
				for (std::size_t layer = 0; layer < engine::kLandQuadLayers; ++layer) {
					if (slotOf[layer])
						weights[*slotOf[layer]] += a_land.percentArrays[a_quad][vertex][layer];
				}
				weights[0] = 255 - std::accumulate(weights.begin(), weights.end(), 0);
				for (std::size_t slot = 0; slot < kEngineLayers; ++slot)
					a_out.weights[slot][vertex] = static_cast<std::uint8_t>(std::clamp(weights[slot], 0, 255));
			}
		}

		[[nodiscard]] bool IsPbr(const RE::BGSTextureSet* a_set)
		{
			RE::NiPointer<RE::NiTexture> rmaos;
			return a_set && engine::ClassifyPrepassLand(*a_set, rmaos) != 0;
		}

		template <class Function>
		void ForEachBorderVertex(Function&& a_function)
		{
			for (int y = 0; y <= kGridMax; ++y) {
				for (int x = 0; x <= kGridMax; x += (y == 0 || y == kGridMax) ? 1 : kGridMax)
					a_function(x, y);
			}
		}

		template <class Keys>
		[[nodiscard]] std::set<QuadKey> WithNeighbors(const Keys& a_keys)
		{
			std::set<QuadKey> result;
			for (const auto& key : a_keys) {
				for (int dy = -1; dy <= 1; ++dy) {
					for (int dx = -1; dx <= 1; ++dx)
						result.insert({ key.x + dx, key.y + dy });
				}
			}
			return result;
		}

		// Matches LandscapeSeams::QuadData.
		struct QuadData
		{
			float origin[2];
			std::uint32_t valid;
			std::uint32_t records;  // 16 bits per borrowed layer
			float wetness[kExtraLayers][4];
		};
		static_assert(sizeof(QuadData) == 48);

		class LandscapeSeams
		{
		public:
			void Attach(const RE::TESObjectLAND& a_land)
			{
				const auto* cell = a_land.parentCell;
				const auto* land = a_land.loadedData;
				if (!cell || !cell->worldSpace || !land)
					return;

				const std::scoped_lock lock(_buildLock);
				if (std::exchange(_world, cell->worldSpace) != cell->worldSpace) {
					_quads.clear();
					Publish([](auto& a_bound) { a_bound.clear(); });
				}

				std::vector<QuadKey> changed;
				for (std::size_t index = 0; index < 4; ++index) {
					const auto* geometry = land->geom[index].get();
					const auto key = KeyOf(*land, index);
					if (!geometry || _quads[key].geometry == geometry)
						continue;
					Quad quad;
					ReadLayers(*land, index, quad);
					quad.geometry = geometry;
					quad.pbr = std::ranges::any_of(quad.slots, &IsPbr);
					_quads[key] = std::move(quad);
					changed.push_back(key);
				}
				if (!changed.empty())
					Rebuild(changed);
			}

			// The engine pools the geometry and hands it to another quad next.
			void Detach(const RE::TESObjectLAND& a_land)
			{
				const auto* land = a_land.loadedData;
				if (!land)
					return;
				const std::scoped_lock lock(_buildLock);
				for (std::size_t index = 0; index < 4; ++index) {
					const auto* geometry = land->geom[index].get();
					const auto found = _quads.find(KeyOf(*land, index));
					if (!geometry || found == _quads.end() || found->second.geometry != geometry)
						continue;
					Bind(geometry, nullptr);
					found->second.geometry = nullptr;
				}
			}

			[[nodiscard]] std::shared_ptr<const Resources> Find(const RE::BSGeometry* a_geometry) const
			{
				const std::shared_lock lock(_boundLock);
				const auto found = _bound.find(a_geometry);
				return found != _bound.end() ? found->second : nullptr;
			}

		private:
			using Bound = std::unordered_map<const RE::BSGeometry*, std::shared_ptr<const Resources>>;

			[[nodiscard]] static QuadKey KeyOf(const RE::TESObjectLAND::LoadedLandData& a_land, std::size_t a_quad) noexcept
			{
				return { a_land.cellX * 2 + static_cast<std::int32_t>(a_quad % 2), a_land.cellY * 2 + static_cast<std::int32_t>(a_quad / 2) };
			}

			template <class Change>
			void Publish(Change&& a_change)
			{
				const std::unique_lock lock(_boundLock);
				a_change(_bound);
			}

			void Bind(const RE::BSGeometry* a_geometry, std::shared_ptr<const Resources> a_resources)
			{
				Publish([&](Bound& a_bound) {
					if (a_resources)
						a_bound.insert_or_assign(a_geometry, std::move(a_resources));
					else
						a_bound.erase(a_geometry);
				});
			}

			[[nodiscard]] std::vector<Sharer> FindSharers(const QuadKey& a_key, int a_x, int a_y) const
			{
				const int sideX = a_x == 0 ? -1 : (a_x == kGridMax ? 1 : 0);
				const int sideY = a_y == 0 ? -1 : (a_y == kGridMax ? 1 : 0);
				std::vector<Sharer> result;
				const auto add = [&](int a_dx, int a_dy) {
					const auto found = _quads.find({ a_key.x + a_dx, a_key.y + a_dy });
					const int vertex = VertexIndex(a_dx ? kGridMax - a_x : a_x, a_dy ? kGridMax - a_y : a_y);
					if (found != _quads.end() && found->second.Total(vertex) > 0.0f)
						result.push_back({ &found->second, vertex });
				};
				if (sideX)
					add(sideX, 0);
				if (sideY)
					add(0, sideY);
				// The diagonal neighbor meets the quad only at a corner.
				if (sideX && sideY)
					add(sideX, sideY);
				return result;
			}

			// Borrows the neighbors' heaviest border textures that the quad lacks.
			void SelectExtras(const QuadKey& a_key, Quad& a_quad) const
			{
				struct Candidate
				{
					RE::BGSTextureSet* texture;
					float sum = 0.0f;
					float max = 0.0f;
				};
				std::vector<Candidate> candidates;
				ForEachBorderVertex([&](int a_x, int a_y) {
					const auto sharers = FindSharers(a_key, a_x, a_y);
					for (const auto& [quad, vertex] : sharers) {
						const float scale = 1.0f / (quad->Total(vertex) * static_cast<float>(sharers.size() + 1));
						for (std::size_t slot = 0; slot < kEngineLayers; ++slot) {
							auto* const texture = quad->slots[slot];
							if (!texture || quad->weights[slot][vertex] == 0 || std::ranges::contains(a_quad.slots, texture))
								continue;
							auto found = std::ranges::find(candidates, texture, &Candidate::texture);
							if (found == candidates.end())
								found = candidates.insert(candidates.end(), Candidate{ texture });
							const float weight = quad->weights[slot][vertex] * scale;
							found->sum += weight;
							found->max = std::max(found->max, weight);
						}
					}
				});
				// A vanilla quad would read the PBR base color as diffuse.
				std::erase_if(candidates, [&](const Candidate& a_candidate) {
					return a_candidate.max < kMinLayerWeight || (!a_quad.pbr && IsPbr(a_candidate.texture));
				});
				std::ranges::sort(candidates, [](const Candidate& a_left, const Candidate& a_right) {
					return a_left.sum != a_right.sum ? a_left.sum > a_right.sum : a_left.texture->GetFormID() < a_right.texture->GetFormID();
				});
				a_quad.extras.fill(nullptr);
				for (std::size_t i = 0; i < std::min(candidates.size(), kExtraLayers); ++i)
					a_quad.extras[i] = candidates[i].texture;
				a_quad.extrasValid = true;
			}

			// The weights the quad needs to meet its neighbors; empty for none.
			[[nodiscard]] std::optional<Blend> Heal(const QuadKey& a_key, const Quad& a_quad) const
			{
				std::array<std::array<float, engine::kLandQuadVertices>, kMaxLayers> delta{};
				float maxDelta = 0.0f;
				ForEachBorderVertex([&](int a_x, int a_y) {
					const int vertex = VertexIndex(a_x, a_y);
					const auto sharers = FindSharers(a_key, a_x, a_y);
					if (sharers.empty() || a_quad.Total(vertex) <= 0.0f)
						return;

					// Every quad at the vertex sums the same weights, so all reach one blend.
					const auto own = a_quad.Weights(vertex);
					auto target = own;
					for (const auto& [quad, sharedVertex] : sharers) {
						const auto weights = quad->Weights(sharedVertex);
						for (std::size_t slot = 0; slot < kEngineLayers; ++slot) {
							if (const auto layer = quad->slots[slot] ? a_quad.LayerOf(quad->slots[slot]) : std::nullopt)
								target[*layer] += weights[slot];
						}
					}
					// A texture one of them cannot draw would end in a line, so it fades out.
					float kept = 0.0f;
					for (std::size_t layer = 0; layer < kMaxLayers; ++layer) {
						if (target[layer] > 0.0f && std::ranges::any_of(sharers, [&](const Sharer& a_sharer) { return !a_sharer.quad->LayerOf(a_quad.Texture(layer)); }))
							target[layer] = 0.0f;
						kept += target[layer];
					}
					if (kept <= 0.0f)
						return;
					for (std::size_t layer = 0; layer < kMaxLayers; ++layer) {
						delta[layer][vertex] = target[layer] / kept - own[layer];
						maxDelta = std::max(maxDelta, std::abs(delta[layer][vertex]));
					}
				});
				if (maxDelta < kMinDelta)
					return std::nullopt;

				std::array<float, engine::kLandQuadSide> falloff{};
				for (int distance = 0; distance <= kGridMax; ++distance) {
					const float t = std::min(1.0f, static_cast<float>(distance) / static_cast<float>(kBlendRadius));
					falloff[distance] = 1.0f - t * t * (3.0f - 2.0f * t);
				}

				Blend blend{ .extras = a_quad.extras };
				for (int y = 0; y <= kGridMax; ++y) {
					for (int x = 0; x <= kGridMax; ++x) {
						const float west = falloff[x];
						const float east = falloff[kGridMax - x];
						const float south = falloff[y];
						const float north = falloff[kGridMax - y];
						const int vertex = VertexIndex(x, y);
						auto weights = a_quad.Weights(vertex);
						float total = 0.0f;
						for (std::size_t layer = 0; layer < kMaxLayers; ++layer) {
							const auto at = [&](int a_x, int a_y) { return delta[layer][VertexIndex(a_x, a_y)]; };
							const float edges = west * at(0, y) + east * at(kGridMax, y) + south * at(x, 0) + north * at(x, kGridMax);
							const float corners = west * south * at(0, 0) + east * south * at(kGridMax, 0) + west * north * at(0, kGridMax) + east * north * at(kGridMax, kGridMax);
							weights[layer] = std::max(0.0f, weights[layer] + edges - corners);
							total += weights[layer];
						}
						for (std::size_t layer = 0; layer < kMaxLayers; ++layer) {
							const float weight = total > 0.0f ? weights[layer] / total : (layer == 0 ? 1.0f : 0.0f);
							blend.weights[layer][vertex] = static_cast<std::uint8_t>(std::lround(weight * 255.0f));
						}
					}
				}
				return blend;
			}

			[[nodiscard]] static std::shared_ptr<const Resources> CreateResources(const QuadKey& a_key, const Blend& a_blend)
			{
				auto resources = std::make_shared<Resources>();
				resources->blend = a_blend;

				QuadData data{ .origin = { static_cast<float>(a_key.x) * kQuadSize, static_cast<float>(a_key.y) * kQuadSize }, .valid = 1 };
				for (std::size_t extra = 0; extra < kExtraLayers; ++extra) {
					auto* const set = a_blend.extras[extra];
					if (!set)
						continue;
					// As SetLandscapeTextureSet loads the engine's layers.
					using Type = RE::BSShaderProperty::TextureTypeEnum;
					auto* const textures = &resources->textures[extra * kTexturesPerExtra];
					set->GetTexture(Type::kBase, &textures[0], true);
					set->GetTexture(Type::kNormal, &textures[1], false);
					set->GetTexture(Type::kSmoothSpec, &textures[2], false);
					if (!textures[1])
						textures[1] = RE::BSGraphics::State::GetSingleton()->defaultTextureNormalMap;
					data.records |= static_cast<std::uint32_t>(engine::ClassifyPrepassLand(*set, textures[3])) << (extra * 16);

					const auto& material = set->materialData;
					data.wetness[extra][0] = material.wetnessControl_SpecScale_ShaderDataEntry;
					data.wetness[extra][1] = material.wetnessControl_SpecPowerScale_ShaderDataEntry;
					data.wetness[extra][2] = material.wetnessControl_SpecMin_ShaderDataEntry;
					data.wetness[extra][3] = material.wetnessControl_Metalness_ShaderDataEntry;
				}

				constexpr UINT kSlices = (kMaxLayers + 3) / 4;
				std::array<std::array<std::uint8_t, engine::kLandQuadVertices * 4>, kSlices> pixels{};
				for (std::size_t layer = 0; layer < kMaxLayers; ++layer) {
					for (std::size_t vertex = 0; vertex < engine::kLandQuadVertices; ++vertex)
						pixels[layer / 4][vertex * 4 + layer % 4] = a_blend.weights[layer][vertex];
				}
				std::array<D3D11_SUBRESOURCE_DATA, kSlices> slices{};
				for (std::size_t slice = 0; slice < kSlices; ++slice)
					slices[slice] = { pixels[slice].data(), engine::kLandQuadSide * 4, 0 };

				auto* const device = engine::GetDevice();
				const CD3D11_TEXTURE2D_DESC textureDesc{ DXGI_FORMAT_R8G8B8A8_UNORM, engine::kLandQuadSide, engine::kLandQuadSide, kSlices, 1, D3D11_BIND_SHADER_RESOURCE, D3D11_USAGE_IMMUTABLE };
				const CD3D11_BUFFER_DESC bufferDesc{ sizeof(QuadData), D3D11_BIND_SHADER_RESOURCE, D3D11_USAGE_IMMUTABLE, 0, D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, sizeof(QuadData) };
				const D3D11_SUBRESOURCE_DATA bufferData{ &data, 0, 0 };
				winrt::com_ptr<ID3D11Texture2D> texture;
				winrt::com_ptr<ID3D11Buffer> buffer;
				if (!device ||
					FAILED(device->CreateTexture2D(&textureDesc, slices.data(), texture.put())) ||
					FAILED(device->CreateShaderResourceView(texture.get(), nullptr, resources->weights.put())) ||
					FAILED(device->CreateBuffer(&bufferDesc, &bufferData, buffer.put())) ||
					FAILED(device->CreateShaderResourceView(buffer.get(), nullptr, resources->quad.put()))) {
					L->warn("Border blend of quad ({}, {}) could not be created.", a_key.x, a_key.y);
					return nullptr;
				}
				render::annotation::SetName(resources->weights.get(), "LandscapeSeams::Weights SRV");
				render::annotation::SetName(resources->quad.get(), "LandscapeSeams::Quad SRV");
				return resources;
			}

			void Rebuild(const std::vector<QuadKey>& a_changed)
			{
				// Border weights change the neighbors' choice of borrowed textures.
				const auto reselected = WithNeighbors(a_changed);
				for (const auto& key : reselected) {
					if (const auto found = _quads.find(key); found != _quads.end())
						found->second.extrasValid = false;
				}
				// And that choice changes what their own neighbors may keep.
				const auto rebuilt = WithNeighbors(reselected);
				for (const auto& key : WithNeighbors(rebuilt)) {
					if (const auto found = _quads.find(key); found != _quads.end() && !found->second.extrasValid)
						SelectExtras(key, found->second);
				}
				for (const auto& key : rebuilt) {
					const auto found = _quads.find(key);
					if (found == _quads.end() || !found->second.geometry)
						continue;
					const auto* geometry = found->second.geometry;
					const auto blend = Heal(key, found->second);
					const auto bound = Find(geometry);
					if (blend && bound && bound->blend == *blend)
						continue;
					Bind(geometry, blend ? CreateResources(key, *blend) : nullptr);
				}
			}

			std::mutex _buildLock;
			std::map<QuadKey, Quad> _quads;
			const RE::TESWorldSpace* _world = nullptr;

			mutable std::shared_mutex _boundLock;
			Bound _bound;
		};

		LandscapeSeams& Seams()
		{
			static LandscapeSeams instance;
			return instance;
		}

		// Builds the four quads of a cell's land; runs again on every reattach.
		struct TESObjectLAND_Attach3D
		{
			static void thunk(RE::TESObjectLAND* a_land, bool a_collision)
			{
				func(a_land, a_collision);
				Seams().Attach(*a_land);
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};

		struct TESObjectLAND_Detach3D
		{
			static void thunk(RE::TESObjectLAND* a_land)
			{
				Seams().Detach(*a_land);
				func(a_land);
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};

		// Unblended quads bind nulls, so the shader reads QuadData::valid as 0.
		void BindSeams(RE::BSShader*, RE::BSRenderPass* a_pass) noexcept
		{
			if (!a_pass || (a_pass->passEnum & engine::prepass_technique::kLandscape) == 0)
				return;
			auto* const context = engine::GetImmediateContext();
			if (!context)
				return;
			std::array<ID3D11ShaderResourceView*, 2 + kExtraLayers * kTexturesPerExtra> views{};
			static_assert(render::kLandscapeSeamsSlot.count == views.size());
			if (const auto resources = Seams().Find(a_pass->geometry)) {
				views[0] = resources->weights.get();
				views[1] = resources->quad.get();
				// Texture streaming replaces the view, so each draw reads the current one.
				for (std::size_t i = 0; i < resources->textures.size(); ++i) {
					const auto* texture = resources->textures[i].get();
					if (!texture)
						continue;
					// Still loading; the quad draws unblended until then.
					if (!texture->rendererTexture) {
						views = {};
						break;
					}
					views[2 + i] = reinterpret_cast<ID3D11ShaderResourceView*>(texture->rendererTexture->srView);
				}
			}
			engine::BindDrawShaderResources(context, engine::ShaderStage::kPixel, render::kLandscapeSeamsSlot.first, static_cast<std::uint32_t>(views.size()), views.data());
		}
	}

	void InstallLandscapeSeams()
	{
		engine::ObserveShaderGeometry(engine::ShaderInjectionTarget::kDeferredPrepass, { &BindSeams, nullptr });
		stl::detour_thunk<TESObjectLAND_Attach3D>(RE::ID::TESObjectLAND::Attach3D);
		stl::detour_thunk<TESObjectLAND_Detach3D>(RE::ID::TESObjectLAND::Detach3D);
	}
}
