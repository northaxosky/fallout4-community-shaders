#include "GrassPlacement.h"

#include "RE/B/BGSGrassManager.h"
#include "RE/B/BSRandom.h"
#include "RE/N/NiMath.h"
#include "RE/N/NiPoint3.h"
#include "RE/S/Setting.h"
#include "RE/T/TESDataHandler.h"
#include "RE/T/TESGrass.h"
#include "RE/T/TESLandTexture.h"
#include "World/LoadedCells.h"

#include <algorithm>
#include <bit>
#include <cfloat>
#include <cmath>
#include <memory>
#include <optional>
#include <span>
#include <utility>

// Every expression keeps the engine's operation order; the bits depend on it.
namespace cs::features::grass_optimizations
{
	namespace
	{
		using RE::NiPoint3;

		constexpr std::int32_t kCellUnits = static_cast<std::int32_t>(engine::kCellSize);
		constexpr std::int32_t kQuadUnits = kCellUnits / 2;
		constexpr std::int32_t kVertexUnits = 128;
		constexpr float kVertexScale = 0.0078125f;
		constexpr std::int32_t kQuadSide = static_cast<std::int32_t>(engine::kLandQuadSide);
		constexpr float kByteScale = 0.0039215689f;
		constexpr std::size_t kMaxPatchTypes = 16;
		// The engine drops a patch that would fill its build buffer.
		constexpr std::size_t kBuildBufferBytes = 0x40000;
		constexpr std::uint32_t kTableMask = 0x1FF;

		std::uint64_t Mix(std::uint64_t a_value) noexcept
		{
			a_value = (a_value ^ (a_value >> 30)) * 0xBF58476D1CE4E5B9ull;
			a_value = (a_value ^ (a_value >> 27)) * 0x94D049BB133111EBull;
			return a_value ^ (a_value >> 31);
		}

		std::uint16_t ToHalf(float a_value) noexcept
		{
			const auto bits = std::bit_cast<std::uint32_t>(a_value);
			const auto sign = static_cast<std::uint16_t>((bits >> 16) & 0x8000);
			auto value = bits & 0x7FFFFFFF;
			if (value == 0)
				return sign;
			if (value > 0x477FE000)
				return sign | 0x7C00;
			if (value < 0x38800000)
				// The engine's shift wraps at 32, so tiny values are not zero.
				value = ((value & 0x7FFFFF) | 0x800000) >> ((0x71 - (value >> 23)) & 31);
			else
				value += 0xC8000000;
			return sign | static_cast<std::uint16_t>(((value + 0xFFF + ((value >> 13) & 1)) >> 13) & 0x7FFF);
		}

		float FromHalf(std::uint16_t a_value) noexcept
		{
			std::uint32_t exponent = (a_value >> 10) & 0x1F;
			std::uint32_t mantissa = a_value & 0x3FF;
			if (exponent == 0) {
				if (mantissa == 0)
					return std::bit_cast<float>((a_value & 0x8000u) << 16);
				const auto shift = static_cast<std::uint32_t>(std::countl_zero(mantissa)) - 21;
				exponent = 1 - shift;
				mantissa = (mantissa << shift) & 0x3FF;
			}
			return std::bit_cast<float>(((a_value & 0x8000u) << 16) | ((exponent + 0x70) << 23) | (mantissa << 13));
		}

		NiPoint3 Unit(float a_x, float a_y, float a_z) noexcept
		{
			const float length = std::sqrt((a_x * a_x + a_y * a_y) + a_z * a_z);
			if (!(length > 1e-06f))
				return {};
			const float scale = 1.0f / length;
			return { a_x * scale, a_y * scale, a_z * scale };
		}

		// The index of a grid step below a_offset; an exact edge belongs below.
		std::int32_t GridStep(float a_offset, float a_scale, std::int32_t a_size) noexcept
		{
			const auto step = static_cast<std::int32_t>(a_offset * a_scale);
			const auto whole = static_cast<std::int32_t>(a_offset);
			return whole % a_size == 0 && whole != 0 ? step - 1 : step;
		}

		class LandSurface
		{
		public:
			struct Point
			{
				float height;
				NiPoint3 normal;
				float brightness;
			};

			LandSurface(const engine::LandRecord& a_land, std::int32_t a_cellX, std::int32_t a_cellY) noexcept :
				_land(a_land),
				_cellY(a_cellY),
				_baseX(static_cast<float>(a_cellX) * engine::kCellSize),
				_baseY(static_cast<float>(a_cellY) * engine::kCellSize)
			{}

			// Empty outside the cell.
			[[nodiscard]] std::optional<Point> Sample(float a_x, float a_y) const noexcept
			{
				if (a_x < _baseX || a_x > _baseX + engine::kCellSize || a_y < _baseY || a_y > _baseY + engine::kCellSize)
					return std::nullopt;

				constexpr float kQuadScale = 0.00048828125f;
				const auto quadX = GridStep(a_x - _baseX, kQuadScale, kQuadUnits);
				const auto quadY = GridStep(a_y - _baseY, kQuadScale, kQuadUnits);
				const auto quad = quadX + 2 * quadY;
				const float quadBaseX = static_cast<float>(quadX * kQuadUnits) + _baseX;
				const float quadBaseY = static_cast<float>(quadY * kQuadUnits) + _baseY;
				const float localX = a_x - quadBaseX;
				const float localY = a_y - quadBaseY;
				const auto column = GridStep(localX, kVertexScale, kVertexUnits);
				const auto row = GridStep(localY, kVertexScale, kVertexUnits);
				const float fx = a_x - (static_cast<float>(column * kVertexUnits) + quadBaseX);
				const float fy = a_y - (static_cast<float>(row * kVertexUnits) + quadBaseY);

				// The square's diagonal alternates like a checkerboard.
				const auto corner = column + kQuadSide * row;
				const bool odd = ((column + row) & 1) != 0;
				const bool upper = odd ? fx + fy > static_cast<float>(kVertexUnits) : fx <= fy;
				const std::array<std::int32_t, 3> triangle = odd ?
				                                                 std::array{ upper ? corner + kQuadSide + 1 : corner, corner + 1, corner + kQuadSide } :
				                                                 std::array{ upper ? corner + kQuadSide : corner + 1, corner, corner + kQuadSide + 1 };
				const std::array points{ Vertex(quad, triangle[0]), Vertex(quad, triangle[1]), Vertex(quad, triangle[2]) };
				const float z0 = points[0].z, z1 = points[1].z, z2 = points[2].z;

				Point result{};
				if (odd && upper) {
					constexpr auto kSide = static_cast<float>(kVertexUnits);
					result.height = z0 - ((z0 - z1) * (kSide - fy) + (z0 - z2) * (kSide - fx)) * kVertexScale;
				} else if (odd) {
					result.height = ((z1 - z0) * kVertexScale * fx + z0) + (z2 - z0) * kVertexScale * fy;
				} else if (upper) {
					result.height = ((z0 - z1) * kVertexScale * fy + z1) + (z2 - z0) * kVertexScale * fx;
				} else {
					result.height = ((z0 - z1) * kVertexScale * fx + z1) + (z2 - z0) * kVertexScale * fy;
				}

				const auto nearest = NearestVertex(a_x, a_y, localX, localY, triangle, points);
				const auto vertex = engine::LandCellVertex(static_cast<std::size_t>(quad), static_cast<std::size_t>(nearest));
				result.normal = UsesVertexNormal(quad, nearest) ? VertexNormal(vertex) : FaceNormal(points, odd == upper);
				const auto& color = _land.colors[vertex];
				result.brightness = (static_cast<float>(color[0]) * kByteScale * 0.31f + static_cast<float>(color[1]) * kByteScale * 0.37f) +
				                    static_cast<float>(color[2]) * kByteScale * 0.32f;
				return result;
			}

		private:
			// Relative to the cell's center.
			[[nodiscard]] NiPoint3 Vertex(std::int32_t a_quad, std::int32_t a_vertex) const noexcept
			{
				return {
					static_cast<float>(a_vertex % kQuadSide * kVertexUnits + (a_quad % 2 - 1) * kQuadUnits),
					static_cast<float>(a_vertex / kQuadSide * kVertexUnits + (a_quad / 2 - 1) * kQuadUnits),
					_land.heights[engine::LandCellVertex(static_cast<std::size_t>(a_quad), static_cast<std::size_t>(a_vertex))]
				};
			}

			[[nodiscard]] std::int32_t NearestVertex(float a_x, float a_y, float a_localX, float a_localY,
				const std::array<std::int32_t, 3>& a_triangle, const std::array<NiPoint3, 3>& a_points) const noexcept
			{
				if (static_cast<std::int32_t>(a_x) % kVertexUnits == 0 && static_cast<std::int32_t>(a_y) % kVertexUnits == 0)
					return static_cast<std::int32_t>(a_localX) / kVertexUnits + kQuadSide * (static_cast<std::int32_t>(a_localY) / kVertexUnits);
				const float x = a_x - (_baseX + static_cast<float>(kQuadUnits));
				const float y = a_y - (_baseY + static_cast<float>(kQuadUnits));
				float best = FLT_MAX;
				std::int32_t nearest = a_triangle[0];
				for (std::size_t i = 0; i < a_points.size(); ++i) {
					const float dx = a_points[i].x - x;
					const float dy = a_points[i].y - y;
					const float distance = dy * dy + dx * dx;
					if (distance < best) {
						best = distance;
						nearest = a_triangle[i];
					}
				}
				return nearest;
			}

			// A bug in the engine's position test decides this on every runtime.
			[[nodiscard]] bool UsesVertexNormal(std::int32_t a_quad, std::int32_t a_vertex) const noexcept
			{
				const auto vertex = Vertex(a_quad, a_vertex);
				// OG adds the vertex offset twice.
				if (REX::FModule::IsRuntimeOG())
					return vertex.x == 0.0f && vertex.y == 0.0f;
				// NG and AE add a stale stack slot that holds cell y's bits.
				const float stale = std::bit_cast<float>(_cellY);
				const auto matches = [&](float a_base, float a_offset) {
					const float position = (a_base + static_cast<float>(kQuadUnits)) + a_offset;
					const float sum = position + stale;
					// Unordered counts as equal, as in the engine's compare.
					return !(sum < position || sum > position);
				};
				return matches(_baseX, vertex.x) && matches(_baseY, vertex.y);
			}

			[[nodiscard]] NiPoint3 VertexNormal(std::size_t a_vertex) const noexcept
			{
				constexpr float kScale = 0.0078740157f;
				const auto& normal = _land.normals[a_vertex];
				return Unit(static_cast<float>(normal[0]) * kScale, static_cast<float>(normal[1]) * kScale, static_cast<float>(normal[2]) * kScale);
			}

			[[nodiscard]] static NiPoint3 FaceNormal(const std::array<NiPoint3, 3>& a_points, bool a_clockwise) noexcept
			{
				const NiPoint3 toFirst = a_points[0] - a_points[1];
				const NiPoint3 toSecond = a_points[0] - a_points[2];
				const auto& a = a_clockwise ? toSecond : toFirst;
				const auto& b = a_clockwise ? toFirst : toSecond;
				return Unit(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x);
			}

			const engine::LandRecord& _land;
			std::int32_t _cellY;
			float _baseX;
			float _baseY;
		};

		struct QuadTextures
		{
			const LandTexture* base = nullptr;
			std::array<const LandTexture*, engine::kLandQuadLayers> layers{};
			std::array<engine::LandLayerWeights, engine::kLandQuadVertices> weights{};
		};

		float LayerSum(const engine::LandLayerWeights& a_weights) noexcept
		{
			float sum = 0.0f;
			for (const auto weight : a_weights)
				sum += static_cast<float>(weight) * kByteScale;
			return sum;
		}

		float BaseOpacity(const engine::LandLayerWeights& a_weights) noexcept
		{
			if (REX::FModule::IsRuntimeOG())
				return 1.0f - LayerSum(a_weights);
			// NG and AE sum the bytes first, which rounds once.
			float sum = 0.0f;
			for (const auto weight : a_weights)
				sum += static_cast<float>(weight);
			return 1.0f - sum * kByteScale;
		}

		// Drops faint and unknown layers, then makes the widest texture the base.
		void RebuildLayers(QuadTextures& a_quad)
		{
			constexpr float kVertexShare = 0.0034602077f;
			constexpr float kMinShare = 0.001f;
			// A texture with grass loses to any without.
			const auto penalty = [](const LandTexture* a_texture) { return a_texture && a_texture->startsWithGrass ? 1000.0f : 0.0f; };

			std::size_t count = 0;
			for (std::size_t layer = 0; layer < a_quad.layers.size(); ++layer) {
				float sum = 0.0f;
				for (const auto& weights : a_quad.weights)
					sum += static_cast<float>(weights[layer]) * kByteScale;
				if (!a_quad.layers[layer] || sum * kVertexShare < kMinShare)
					continue;
				a_quad.layers[count] = a_quad.layers[layer];
				for (auto& weights : a_quad.weights)
					weights[count] = weights[layer];
				++count;
			}
			for (auto layer = count; layer < a_quad.layers.size(); ++layer) {
				a_quad.layers[layer] = nullptr;
				for (auto& weights : a_quad.weights)
					weights[layer] = 0;
			}

			std::array<float, engine::kLandQuadLayers + 1> sums{};
			for (const auto& weights : a_quad.weights) {
				float total = 0.0f;
				for (std::size_t layer = 0; layer < count; ++layer) {
					const float weight = static_cast<float>(weights[layer]) * kByteScale;
					total += weight;
					sums[layer] += weight;
				}
				if (total < 1.0f)
					sums[count] += 1.0f - total;
			}

			float best = sums[count] * kVertexShare >= kMinShare ? sums[count] - penalty(a_quad.base) : -2000.0f;
			std::optional<std::size_t> widest;
			for (std::size_t layer = 0; layer < count; ++layer) {
				const float score = sums[layer] - penalty(a_quad.layers[layer]);
				if (score > best) {
					best = score;
					widest = layer;
				}
			}
			if (!widest)
				return;
			std::swap(a_quad.base, a_quad.layers[*widest]);
			for (auto& weights : a_quad.weights)
				weights[*widest] = engine::ToLandWeight(1.0f - LayerSum(weights));
		}

		std::array<QuadTextures, 4> ResolveTextures(const GrassForms& a_forms, const engine::LandRecord& a_land)
		{
			bool rebuild = a_land.brokenLayers;
			const auto resolve = [&](const std::optional<RE::TESFormID>& a_form) -> const LandTexture* {
				if (!a_form)
					return nullptr;
				const auto found = a_forms.textures.find(*a_form);
				if (found != a_forms.textures.end())
					return &found->second;
				rebuild = true;
				return nullptr;
			};
			std::array<QuadTextures, 4> quads;
			for (std::size_t i = 0; i < quads.size(); ++i) {
				const auto& source = a_land.quads[i];
				auto& quad = quads[i];
				// Only a layer may name the default texture by form 0.
				if (source.base == RE::TESFormID{ 0 })
					rebuild = true;
				else
					quad.base = resolve(source.base);
				std::ranges::transform(source.layers, quad.layers.begin(), resolve);
				quad.weights = source.weights;
			}
			if (rebuild)
				std::ranges::for_each(quads, RebuildLayers);
			return quads;
		}

		struct PatchType
		{
			const GrassType* grass = nullptr;
			std::array<float, 9> density{};
		};

		// A patch's grass types, each with its density at 3x3 land vertices.
		class PatchTypes
		{
		public:
			PatchTypes(const GrassForms& a_forms, const QuadTextures& a_quad, std::size_t a_vertex)
			{
				float threshold = std::max(a_forms.textureThreshold, 0.0f);
				if (threshold > 1.0f)
					threshold = 0.9f;
				const std::array<const engine::LandLayerWeights*, 9> weights{
					&a_quad.weights[a_vertex - 18], &a_quad.weights[a_vertex - 17], &a_quad.weights[a_vertex - 16],
					&a_quad.weights[a_vertex - 1], &a_quad.weights[a_vertex], &a_quad.weights[a_vertex + 1],
					&a_quad.weights[a_vertex + 16], &a_quad.weights[a_vertex + 17], &a_quad.weights[a_vertex + 18]
				};
				std::array<bool, 9> covered{};
				if (a_quad.base) {
					std::ranges::transform(weights, covered.begin(), [&](const auto* a_weights) { return BaseOpacity(*a_weights) > threshold; });
					Add(a_forms, *a_quad.base, covered, threshold);
				}
				constexpr std::uint8_t kMinLayerWeight = 25;
				const auto thresholdWeight = static_cast<std::uint32_t>(static_cast<std::int64_t>(threshold * 255.0f));
				for (std::size_t layer = 0; layer < a_quad.layers.size(); ++layer) {
					if (!a_quad.layers[layer] || std::ranges::none_of(weights, [&](const auto* a_weights) { return (*a_weights)[layer] > kMinLayerWeight; }))
						continue;
					std::ranges::transform(weights, covered.begin(), [&](const auto* a_weights) { return (*a_weights)[layer] > thresholdWeight; });
					Add(a_forms, *a_quad.layers[layer], covered, threshold);
				}
			}

			[[nodiscard]] std::span<const PatchType> Get() const noexcept { return std::span{ _types }.first(_count); }

		private:
			void Add(const GrassForms& a_forms, const LandTexture& a_texture, const std::array<bool, 9>& a_covered, float a_threshold)
			{
				std::int32_t added = 0;
				for (const auto& grass : a_texture.grass) {
					// The engine tests before it adds, so one type more fits.
					if (_count >= _types.size() || added > a_forms.maxTypesPerTexture)
						return;
					++added;
					auto& type = _types[_count++];
					type.grass = &grass;
					const float density = static_cast<float>(grass.density) * 0.01f;
					float sum = 0.0f;
					for (std::size_t i = 0; i < a_covered.size(); ++i) {
						type.density[i] = a_covered[i] ? density : 0.0f;
						sum += type.density[i];
					}
					if (sum * 0.11111111f < a_threshold)
						type.density = {};
				}
			}

			std::array<PatchType, kMaxPatchTypes> _types{};
			std::size_t _count = 0;
		};

		bool RejectedByWater(const GrassType& a_grass, float a_height, float a_water) noexcept
		{
			using State = RE::TESGrass::GRASS_WATER_STATE;
			const float distance = a_grass.waterDistance;
			switch (static_cast<State>(a_grass.waterState)) {
			case State::kAboveOnlyAtleast:
				return a_height < a_water - distance;
			case State::kAboveOnlyAtmost:
				return a_height < a_water || a_height > distance + a_water;
			case State::kBelowOnlyAtleast:
				return a_height > a_water - distance;
			case State::kBelowOnlyAtmost:
				return a_height > a_water || a_height < a_water - distance;
			case State::kBothAtlest:
				return a_height < distance + a_water && a_height > a_water - distance;
			case State::kBothAtmost:
				return a_height > distance + a_water || a_height < a_water - distance;
			default:
				return false;
			}
		}

		float SlopeCosine(std::uint8_t a_degrees) noexcept
		{
			const auto degrees = static_cast<float>(a_degrees);
			// OG converts through radians, which moves 45 and 90 by one entry.
			const float index = REX::FModule::IsRuntimeOG() ?
			                        (degrees * 0.017453292f) * (512.0f / 6.2831855f) :
			                        degrees * 1.4222221f;
			return RE::NiMath::GetCosTable()[static_cast<std::uint32_t>(static_cast<std::int32_t>(index)) & kTableMask];
		}

		struct Patch
		{
			RE::TESFormID world;
			std::int32_t cellX;
			std::int32_t cellY;
			std::uint32_t quad;
			NiPoint3 corner;
			float halfSize;
			float waterHeight;
		};

		std::uint32_t CandidatesPerSide(const GrassForms& a_forms, const GrassType& a_grass, float a_size) noexcept
		{
			const auto fit = [&](float a_spacing) {
				const float count = a_size / a_spacing;
				return a_spacing > 0.0f ? static_cast<std::uint32_t>(static_cast<std::int64_t>(count)) : 0u;
			};
			return std::min(fit(a_grass.positionRange), fit(a_forms.minGrassSize));
		}

		void PlacePatch(const GrassForms& a_forms, const Patch& a_patch, const PatchType& a_type, const LandSurface& a_surface,
			std::vector<GrassRecord>& a_records)
		{
			const auto& grass = *a_type.grass;
			const float size = a_patch.halfSize + a_patch.halfSize;
			const auto count = CandidatesPerSide(a_forms, grass, size);
			if (count == 0)
				return;
			const float inverse = 1.0f / static_cast<float>(count);
			const float half = (inverse * size) * 0.5f;
			const float maxNormal = SlopeCosine(grass.minSlope);
			const float minNormal = SlopeCosine(grass.maxSlope);
			const float originX = static_cast<float>(a_patch.cellX / kBlockCells * kBlockCells) * engine::kCellSize;
			const float originY = static_cast<float>(a_patch.cellY / kBlockCells * kBlockCells) * engine::kCellSize;

			DensityRandom random{ a_patch.world, a_patch.cellX, a_patch.cellY, a_patch.quad, a_patch.corner, grass.form };
			// Every patch and type of a cell walks the table from here.
			auto seed = static_cast<std::uint32_t>(a_patch.cellX) * static_cast<std::uint32_t>(a_patch.cellY);
			const auto table = RE::BSRandom::GetFloat0To1Table();
			const auto draw = [&] { return table[seed++ & kTableMask]; };

			const auto first = a_records.size();
			float stepX = 0.5f;
			for (std::uint32_t i = 0; i < count; ++i, stepX += 1.0f) {
				const float centerX = (half + half) * stepX + a_patch.corner.x;
				const float u = (inverse + inverse) * stepX;
				const auto column = static_cast<std::int32_t>(u);
				const float right = u - static_cast<float>(column);
				const float left = 1.0f - right;
				float stepY = 0.5f;
				for (std::uint32_t j = 0; j < count; ++j, stepY += 1.0f) {
					const float centerY = (half + half) * stepY + a_patch.corner.y;
					const float v = (inverse + inverse) * stepY;
					const auto row = static_cast<std::int32_t>(v);
					const float top = v - static_cast<float>(row);
					const float* density = &a_type.density[static_cast<std::size_t>(column + 3 * row)];
					const auto chance = static_cast<std::int32_t>(
						((left * density[3] + right * density[4]) * top + (right * density[1] + left * density[0]) * (1.0f - top)) * 32768.0f);
					if (chance == 0 || random.Next() >= chance)
						continue;

					// Half floats store the position, so the lookup uses their rounding.
					GrassRecord record{};
					record[0] = ToHalf((((draw() * 2.0f - 1.0f) * half) + centerX) - originX);
					record[1] = ToHalf((((draw() * 2.0f - 1.0f) * half) + centerY) - originY);
					const auto point = a_surface.Sample(originX + FromHalf(record[0]), originY + FromHalf(record[1]));
					if (!point || RejectedByWater(grass, point->height, a_patch.waterHeight))
						continue;
					const auto& normal = point->normal;
					if (normal.z < minNormal || normal.z > maxNormal)
						continue;

					float brightness = point->brightness;
					brightness *= ((grass.colorRange * 0.5f) * (draw() - 0.5f)) + (1.0f - grass.colorRange);
					brightness = brightness >= 1.0f ? 0.99f : std::max(brightness, 0.0f);

					const float sine = draw() * 2.0f - 1.0f;
					const float cosine = std::sqrt(1.0f - sine * sine);
					std::array<NiPoint3, 3> rows{ NiPoint3{ sine, cosine, 0.0f }, NiPoint3{ -cosine, sine, 0.0f }, NiPoint3{ 0.0f, 0.0f, 1.0f } };
					if (grass.fitToSlope) {
						const float x = std::abs(normal.x), y = std::abs(normal.y), z = std::abs(normal.z);
						const auto tangent = x <= y && x <= z ? Unit(0.0f, -normal.z, normal.y) :
						                     y <= x && y <= z ? Unit(-normal.z, 0.0f, normal.x) :
						                                        Unit(-normal.y, normal.x, 0.0f);
						const NiPoint3 side{
							tangent.y * normal.z - tangent.z * normal.y,
							tangent.z * normal.x - tangent.x * normal.z,
							tangent.x * normal.y - tangent.y * normal.x
						};
						for (auto& axis : rows) {
							const auto turn = [&](float a_tangent, float a_side, float a_normal) {
								return (axis.y * a_tangent + axis.x * a_side) + axis.z * a_normal;
							};
							axis = { turn(tangent.x, side.x, normal.x), turn(tangent.y, side.y, normal.y), turn(tangent.z, side.z, normal.z) };
						}
					}

					record[2] = ToHalf(point->height);
					record[3] = ToHalf(brightness);
					record[4] = ToHalf(rows[0].x);
					record[5] = ToHalf(rows[1].x);
					record[6] = ToHalf(rows[2].x);
					record[7] = ToHalf(rows[1].z);
					record[8] = ToHalf(rows[0].y);
					record[9] = ToHalf(rows[1].y);
					record[10] = ToHalf(rows[2].y);
					record[11] = ToHalf(rows[2].z);
					record[12] = ToHalf(rows[0].z);
					record[13] = ToHalf((draw() * 2.0f - 1.0f) * grass.heightRange);
					a_records.push_back(record);
				}
			}
			if (a_records.size() * sizeof(GrassRecord) >= kBuildBufferBytes)
				a_records.resize(first);
		}

		// One batch for each type, so a cell makes few groups.
		std::vector<GrassBatch> MergeQuads(std::vector<GrassBatch>&& a_batches)
		{
			std::vector<GrassBatch> merged;
			for (auto& batch : a_batches) {
				if (batch.records.empty())
					continue;
				if (const auto same = std::ranges::find(merged, batch.grass, &GrassBatch::grass); same != merged.end())
					same->records.insert(same->records.end(), batch.records.begin(), batch.records.end());
				else
					merged.push_back(std::move(batch));
			}
			return merged;
		}

		void SetBounds(GrassBatch& a_batch)
		{
			constexpr float kBoundPadding = 30.0f;
			std::array<float, 3> low{ FLT_MAX, FLT_MAX, FLT_MAX };
			std::array<float, 3> high{ -FLT_MAX, -FLT_MAX, -FLT_MAX };
			for (const auto& record : a_batch.records) {
				for (std::size_t axis = 0; axis < low.size(); ++axis) {
					const float value = FromHalf(record[axis]);
					low[axis] = std::min(low[axis], value);
					high[axis] = std::max(high[axis], value);
				}
			}
			const NiPoint3 minimum{ low[0] - kBoundPadding, low[1] - kBoundPadding, low[2] };
			const NiPoint3 maximum{ high[0] + kBoundPadding, high[1] + kBoundPadding, high[2] };
			a_batch.boundCenter = (minimum + maximum) * 0.5f;
			a_batch.boundExtent = (maximum - minimum) * 0.5f;
		}

		LandTexture CopyTexture(RE::TESLandTexture& a_texture)
		{
			LandTexture result;
			bool first = true;
			for (auto* grass : a_texture.textureGrassList) {
				if (std::exchange(first, false))
					result.startsWithGrass = grass != nullptr;
				if (!grass)
					continue;
				const auto& data = grass->data;
				using Flags = RE::TESGrass::GRASS_DATA::Flags;
				result.grass.push_back({ .form = grass->GetFormID(),
					.density = static_cast<std::uint8_t>(data.density),
					.minSlope = static_cast<std::uint8_t>(data.minSlopeDegrees),
					.maxSlope = static_cast<std::uint8_t>(data.maxSlopeDegrees),
					.fitToSlope = (data.flags & std::to_underlying(Flags::kFitToSlope)) != 0,
					.waterState = static_cast<std::uint32_t>(data.underwater.underlying()),
					.waterDistance = static_cast<float>(data.distanceFromWaterLevel),
					.positionRange = data.positionRange,
					.heightRange = data.heightRange,
					.colorRange = data.colorRange });
			}
			return result;
		}
	}

	DensityRandom::DensityRandom(RE::TESFormID a_world, std::int32_t a_cellX, std::int32_t a_cellY, std::uint32_t a_quad,
		const RE::NiPoint3& a_corner, RE::TESFormID a_grass) noexcept
	{
		const auto pack = [](auto a_high, auto a_low) {
			return (static_cast<std::uint64_t>(static_cast<std::uint32_t>(a_high)) << 32) | static_cast<std::uint32_t>(a_low);
		};
		// Patch corners are whole numbers.
		_state = Mix(pack(a_world, a_grass));
		_state = Mix(_state ^ pack(a_cellX, a_cellY));
		_state = Mix(_state ^ pack(static_cast<std::int32_t>(a_corner.x), static_cast<std::int32_t>(a_corner.y)));
		_state = Mix(_state ^ a_quad);
	}

	std::int32_t DensityRandom::Next() noexcept
	{
		_state += 0x9E3779B97F4A7C15ull;
		return static_cast<std::int32_t>(((Mix(_state) >> 32) * 0x7FFF) >> 32);
	}

	GrassForms CopyGrassForms()
	{
		GrassForms forms;
		auto* data = RE::TESDataHandler::GetSingleton();
		const auto* manager = RE::BGSGrassManager::GetSingleton();
		const auto* minSize = RE::GetINISetting("iMinGrassSize:Grass");
		const auto* maxTypes = RE::GetINISetting("iMaxGrassTypesPerTexure:Grass");
		const auto* threshold = RE::GetINISetting("fTexturePctThreshold:Grass");
		if (!data || !manager || !minSize || !maxTypes || !threshold)
			return forms;
		forms.minGrassSize = static_cast<float>(minSize->GetInt());
		forms.maxTypesPerTexture = maxTypes->GetInt();
		forms.textureThreshold = threshold->GetFloat();
		forms.patchStep = manager->patchStep;
		forms.patchHalfSize = static_cast<float>(manager->patchHalfSize);
		for (auto* texture : data->GetFormArray<RE::TESLandTexture>()) {
			if (texture)
				forms.textures.emplace(texture->GetFormID(), CopyTexture(*texture));
		}
		// A data reset leaves no form.
		if (forms.textures.empty())
			return forms;
		// The engine builds the default texture without grass.
		forms.textures.emplace(0, LandTexture{});
		for (const auto* grass : data->GetFormArray<RE::TESGrass>()) {
			if (const auto* model = grass ? grass->GetModel() : nullptr; model && *model)
				forms.models.emplace(grass->GetFormID(), model);
		}
		return forms;
	}

	std::unordered_map<RE::TESFormID, GrassWorld> OpenGrassWorlds()
	{
		std::unordered_map<RE::TESFormID, GrassWorld> worlds;
		auto* data = RE::TESDataHandler::GetSingleton();
		if (!data)
			return worlds;
		for (const auto* world : data->GetFormArray<RE::TESWorldSpace>()) {
			if (!world)
				continue;
			const auto* land = world;
			while (const auto* parent = land->GetParentWorld(RE::TESWorldSpace::PARENT_USE_FLAG::kLand))
				land = parent;
			worlds.emplace(world->GetFormID(), GrassWorld{
												   .cells = engine::OpenWorldFiles(*world),
												   .land = engine::OpenWorldFiles(*land),
												   .waterHeight = land->defaultWaterHeight,
												   .landHeight = land->defaultLandHeight,
												   .noLand = world->flags.all(RE::TESWorldSpace::FLAG::kNoLand) });
		}
		return worlds;
	}

	std::vector<GrassBatch> PlaceCellGrass(const GrassForms& a_forms, const GrassWorld& a_world,
		engine::CellReader& a_reader, std::int32_t a_cellX, std::int32_t a_cellY)
	{
		std::vector<GrassBatch> batches;
		if (a_world.noLand || a_forms.patchStep == 0)
			return batches;
		const auto cell = a_reader.ReadCell(a_world.cells, a_cellX, a_cellY);
		if (!cell)
			return batches;
		// The engine hides parent land in a cell that has no references.
		if (a_world.land.world != a_world.cells.world && !a_reader.HasReferences(a_world.cells, a_cellX, a_cellY))
			return batches;
		const auto land = std::make_unique<engine::LandRecord>();
		if (!a_reader.ReadLand(a_world.land, a_cellX, a_cellY, a_world.landHeight, *land))
			return batches;

		constexpr float kUnsetWaterHeight = 2147483648.0f;
		const float waterHeight = !cell->hasWater                       ? -FLT_MAX :
		                          cell->waterHeight < kUnsetWaterHeight ? cell->waterHeight :
		                                                                  a_world.waterHeight;
		const auto textures = std::make_unique<std::array<QuadTextures, 4>>(ResolveTextures(a_forms, *land));
		const LandSurface surface{ *land, a_cellX, a_cellY };
		for (std::uint32_t quad = 0; quad < textures->size(); ++quad) {
			if (cell->hiddenQuads & (1u << quad))
				continue;
			const auto firstBatch = batches.size();
			const auto quadX = a_cellX * kCellUnits + static_cast<std::int32_t>(quad % 2) * kQuadUnits;
			const auto quadY = a_cellY * kCellUnits + static_cast<std::int32_t>(quad / 2) * kQuadUnits;
			for (auto x = a_forms.patchStep; x < engine::kLandQuadSide - 1; x += 2 * a_forms.patchStep) {
				for (auto y = a_forms.patchStep; y < engine::kLandQuadSide - 1; y += 2 * a_forms.patchStep) {
					const Patch patch{
						.world = a_world.cells.world,
						.cellX = a_cellX,
						.cellY = a_cellY,
						.quad = quad,
						.corner = { static_cast<float>(quadX + static_cast<std::int32_t>(x) * kVertexUnits) - a_forms.patchHalfSize,
							static_cast<float>(quadY + static_cast<std::int32_t>(y) * kVertexUnits) - a_forms.patchHalfSize, 0.0f },
						.halfSize = a_forms.patchHalfSize,
						.waterHeight = waterHeight
					};
					const PatchTypes types{ a_forms, (*textures)[quad], x + engine::kLandQuadSide * y };
					for (const auto& type : types.Get()) {
						auto batch = std::find_if(batches.begin() + static_cast<std::ptrdiff_t>(firstBatch), batches.end(),
							[&](const GrassBatch& a_batch) { return a_batch.grass == type.grass->form; });
						if (batch == batches.end())
							batch = batches.insert(batch, { .grass = type.grass->form });
						PlacePatch(a_forms, patch, type, surface, batch->records);
					}
				}
			}
		}
		batches = MergeQuads(std::move(batches));
		std::ranges::for_each(batches, SetBounds);
		return batches;
	}
}
