#include "DistantLandBorders.h"

#include "RE/B/BSShaderResourceManager.h"
#include "RE/B/BSTriShape.h"
#include "RE/N/NiBinaryStream.h"
#include "RE/N/NiStream.h"
#include "World/LoadedCells.h"

#include <DirectXPackedVector.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <ranges>
#include <unordered_map>
#include <vector>

namespace cs::features::shader_fixes
{
	namespace
	{
		using DirectX::PackedVector::HALF;
		using DirectX::PackedVector::XMConvertFloatToHalf;
		using DirectX::PackedVector::XMConvertHalfToFloat;

		// Loaded land only ever borders the finest chunks, 4 x 4 cells each.
		constexpr float kChunkCells = 4.0f;
		constexpr float kCellSpan = engine::kCellSize / kChunkCells;

		// Position, an unused lane, then UV.
		using Vertex = std::array<HALF, 6>;
		constexpr std::uint64_t kVertexDesc = 0x300000000203;

		struct Mesh
		{
			std::vector<Vertex> vertices;
			std::vector<std::uint16_t> indices;
		};

		struct Polygon
		{
			std::array<std::uint16_t, 4> corners;
			std::size_t count = 0;

			void Add(std::uint16_t a_corner) { corners[count++] = a_corner; }

			void AppendTo(std::vector<std::uint16_t>& a_indices) const
			{
				for (std::size_t i = 2; i < count; ++i)
					a_indices.append_range(std::array{ corners[0], corners[i - 1], corners[i] });
			}
		};

		void SplitAt(Mesh& a_mesh, std::size_t a_axis, float a_line)
		{
			// Going from below to above gives neighboring chunks the same new vertex.
			std::unordered_map<std::uint32_t, std::uint16_t> cuts;
			const auto cut = [&](std::uint16_t a_below, std::uint16_t a_above) {
				const auto [it, added] = cuts.try_emplace((std::uint32_t{ a_below } << 16) | a_above, static_cast<std::uint16_t>(a_mesh.vertices.size()));
				if (added) {
					const Vertex below = a_mesh.vertices[a_below];
					const Vertex above = a_mesh.vertices[a_above];
					const float start = XMConvertHalfToFloat(below[a_axis]);
					const float weight = (a_line - start) / (XMConvertHalfToFloat(above[a_axis]) - start);
					auto& vertex = a_mesh.vertices.emplace_back();
					for (std::size_t i = 0; i < vertex.size(); ++i)
						vertex[i] = XMConvertFloatToHalf(std::lerp(XMConvertHalfToFloat(below[i]), XMConvertHalfToFloat(above[i]), weight));
					vertex[a_axis] = XMConvertFloatToHalf(a_line);
				}
				return it->second;
			};

			std::vector<std::uint16_t> indices;
			indices.reserve(a_mesh.indices.size());
			for (const auto triangle : a_mesh.indices | std::views::chunk(3)) {
				std::array<float, 3> side;
				for (std::size_t i = 0; i < 3; ++i)
					side[i] = XMConvertHalfToFloat(a_mesh.vertices[triangle[i]][a_axis]) - a_line;
				const auto [low, high] = std::ranges::minmax(side);
				if (low >= 0.0f || high <= 0.0f) {
					indices.append_range(triangle);
					continue;
				}
				Polygon below;
				Polygon above;
				for (std::size_t i = 0; i < 3; ++i) {
					const std::size_t next = (i + 1) % 3;
					if (side[i] <= 0.0f)
						below.Add(triangle[i]);
					if (side[i] >= 0.0f)
						above.Add(triangle[i]);
					if (side[i] * side[next] < 0.0f) {
						const auto corner = side[i] < 0.0f ? cut(triangle[i], triangle[next]) : cut(triangle[next], triangle[i]);
						below.Add(corner);
						above.Add(corner);
					}
				}
				below.AppendTo(indices);
				above.AppendTo(indices);
			}
			a_mesh.indices = std::move(indices);
		}

		void SplitAtCellBorders(Mesh& a_mesh)
		{
			for (std::size_t axis = 0; axis < 2; ++axis) {
				for (float line = kCellSpan; line < kChunkCells * kCellSpan; line += kCellSpan) {
					// Each triangle adds at most two vertices; a partial pass would leave cracks.
					if (a_mesh.vertices.size() + a_mesh.indices.size() / 3 * 2 > std::numeric_limits<std::uint16_t>::max())
						return;
					SplitAt(a_mesh, axis, line);
				}
			}
		}

		thread_local RE::BSTriShape* t_shape = nullptr;

		struct BSTriShape_LoadBinary
		{
			static void thunk(RE::BSTriShape* a_shape, RE::NiStream& a_stream)
			{
				t_shape = a_shape;
				func(a_shape, a_stream);
				t_shape = nullptr;
			}
			static inline REL::Relocation<decltype(thunk)> func;
			static constexpr std::size_t size = 0x1B;
		};

		// The engine drops distant vertices in loaded cells; crossing triangles sag.
		struct BSShaderResourceManager_CreateTriShape
		{
			static void* thunk(RE::BSShaderResourceManager* a_manager, RE::NiStream* a_stream, std::uint64_t a_vertexDesc,
				std::uint32_t a_vertexCount, std::uint32_t a_indexCount, char** a_dynamicData)
			{
				if (!t_shape || a_vertexDesc != kVertexDesc || t_shape->local.scale != kChunkCells || t_shape->name != "Land")
					return func(a_manager, a_stream, a_vertexDesc, a_vertexCount, a_indexCount, a_dynamicData);

				Mesh mesh{ .vertices = std::vector<Vertex>(a_vertexCount), .indices = std::vector<std::uint16_t>(a_indexCount) };
				a_stream->istr->binary_read(mesh.vertices.data(), mesh.vertices.size() * sizeof(Vertex));
				a_stream->istr->binary_read(mesh.indices.data(), mesh.indices.size() * sizeof(std::uint16_t));
				SplitAtCellBorders(mesh);

				t_shape->numVertices = static_cast<std::uint16_t>(mesh.vertices.size());
				t_shape->numTriangles = static_cast<std::uint32_t>(mesh.indices.size() / 3);
				auto vertexBytes = static_cast<std::uint32_t>(mesh.vertices.size() * sizeof(Vertex));
				auto* vertices = a_manager->CreateVertexBuffer(&vertexBytes, mesh.vertices.data(), sizeof(Vertex), 0);
				auto* result = a_manager->CreateTriShapeRendererData(vertices, a_vertexDesc, mesh.indices.data(), static_cast<std::uint32_t>(mesh.indices.size()));
				// The shape holds its own reference.
				a_manager->DecRefVertexBuffer(vertices);
				return result;
			}
			static inline REL::Relocation<decltype(thunk)> func;
			static constexpr std::size_t size = 0x03;
		};
	}

	void InstallDistantLandBorders()
	{
		stl::write_vfunc<RE::BSTriShape, BSTriShape_LoadBinary>();
		stl::write_vfunc<RE::BSShaderResourceManager, BSShaderResourceManager_CreateTriShape>();
	}
}
