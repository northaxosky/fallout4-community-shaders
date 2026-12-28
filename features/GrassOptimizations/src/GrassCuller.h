#pragma once

#include "FarClumps.h"
#include "GrassOptimizationsSettings.h"
#include "ObjectMap.h"
#include "RE/B/BGSGrassManager.h"
#include "RE/B/BSMultiStreamInstanceTriShape.h"
#include "RE/N/NiNode.h"
#include "Render/FrameBuffer.h"
#include "Render/HiZPyramid.h"
#include "TerrainMap.h"
#include "Utils/CSBuffer.h"

#include <d3d11_1.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include <winrt/base.h>

namespace cs::features::grass_optimizations
{
	// Every attached grass shape; each is one grass type in one cell block.
	template <class Fn>
	void ForEachGrassShape(RE::BGSGrassManager& a_manager, Fn&& a_fn)
	{
		auto* root = a_manager.grassNode.get();
		if (!root)
			return;
		auto& children = root->GetChildren();
		for (std::uint16_t i = 0; i < children.end_index(); ++i) {
			auto* geometry = children[i] ? children[i]->IsGeometry() : nullptr;
			if (geometry && geometry->type == std::to_underlying(RE::BSGeometry::Type::kMultiStreamInstanceTriShape))
				a_fn(static_cast<RE::BSMultiStreamInstanceTriShape&>(*geometry));
		}
	}

	enum class Fallback : std::uint8_t
	{
		kMeshPending,       // the mesh is still uploading
		kLayout,            // the instance stride is not 32 bytes
		kInstancesPending,  // the group is still uploading
		kNotInHeap,         // the group has its own buffer
		kNoHeapView,        // the heap gave no raw view
		kCount
	};
	inline constexpr std::array<std::string_view, std::to_underlying(Fallback::kCount)> kFallbackNames{
		"mesh_pending", "layout", "instances_pending", "not_in_heap", "no_heap_view"
	};

	// Written on the render thread, read by telemetry and the menu.
	struct Stats
	{
		std::atomic<std::uint32_t> shapes{ 0 };
		std::atomic<std::uint32_t> groups{ 0 };
		std::atomic<std::uint32_t> visibleGroups{ 0 };
		std::atomic<std::uint32_t> instances{ 0 };
		std::atomic<std::uint32_t> submitted{ 0 };
		std::array<std::atomic<std::uint32_t>, std::to_underlying(Fallback::kCount)> fallbacks{};
		// These counts come from the same earlier frame.
		std::atomic<std::uint32_t> readbackSubmitted{ 0 };
		std::atomic<std::uint32_t> readbackSurviving{ 0 };
		// Survivors that used the simpler clump.
		std::atomic<std::uint32_t> readbackFarClumps{ 0 };
		// Rejected by the object map.
		std::atomic<std::uint32_t> readbackClipped{ 0 };
	};

	// Grass fades out between these distances from the camera.
	struct Fade
	{
		float start;
		float end;
	};

	enum class GroupDraw : std::uint8_t
	{
		kEngine,    // the engine's own draw
		kSkip,      // culled, or covered by its shape's indirect draw
		kIndirect,  // draws the whole shape
	};

	class GrassCuller
	{
	public:
		// Throws when a shader or buffer cannot be created.
		void Create(ID3D11Device* a_device);
		// Before shutdown: ends the background work.
		void Stop() noexcept { _farClumps.Stop(); }

		// No a_fade: the engine's own. False leaves grass to the engine.
		[[nodiscard]] bool Cull(
			RE::BGSGrassManager& a_manager,
			const engine::WorldCameraRecord& a_camera,
			const Settings& a_settings,
			const std::optional<Fade>& a_fade,
			const std::optional<ObjectMap::View>& a_objects,
			const std::optional<TerrainMap::View>& a_terrain);

		[[nodiscard]] GroupDraw Find(const RE::BSGraphics::VertexBuffer* a_stream) const noexcept;
		// Draws the survivors of the shape this stream leads.
		void Draw(const RE::BSGraphics::VertexBuffer* a_stream) const;

		[[nodiscard]] const Stats& GetStats() const noexcept { return _stats; }
		[[nodiscard]] const FarClumps::Stats& GetFarClumpStats() const noexcept { return _farClumps.GetStats(); }

	private:
		// Mirrors CullCS.hlsl Chunk.
		struct Chunk
		{
			std::uint32_t heap;
			std::uint32_t address;
			std::uint32_t count;
			std::uint32_t shape;
		};

		// Mirrors CullCS.hlsl Shape.
		struct ShapeRecord
		{
			float origin[3];
			float uniformScale;
			float boundCenter[3];
			float boundRadius;
			std::uint32_t outputBase;
			float meshCost;
			float alphaTestRef;
			// The second draw has a simpler clump.
			std::uint32_t hasFarClump;
		};

		struct Entry
		{
			GroupDraw draw = GroupDraw::kEngine;
			std::uint32_t shape = 0;
		};

		struct Mesh
		{
			RE::BSGraphics::TriShape* buffers;
			std::uint64_t vertexDesc;
			// Null where the whole mesh draws at any distance.
			const FarClumps::Mesh* farClump;
		};

		// A raw buffer the cull shader writes and the draw reads.
		struct RawBuffer
		{
			winrt::com_ptr<ID3D11Buffer> buffer;
			winrt::com_ptr<ID3D11UnorderedAccessView> view;
			std::uint32_t capacity = 0;

			void Reserve(ID3D11Device* a_device, std::uint32_t a_bytes, UINT a_bind, UINT a_misc, std::string_view a_name);
		};

		// A structured buffer rewritten every frame.
		struct UploadBuffer
		{
			std::unique_ptr<buffer::StructuredBuffer> buffer;
			std::uint32_t capacity = 0;

			template <class T>
			void Upload(const std::vector<T>& a_data, std::string_view a_name);
		};

		using Planes = std::array<DirectX::XMFLOAT4, 6>;

		void Gather(RE::BGSGrassManager& a_manager, const engine::WorldCameraRecord& a_camera, const Planes& a_planes);
		[[nodiscard]] const FarClumps::Mesh* FindFarClump(const RE::BSMultiStreamInstanceTriShape& a_shape, const RE::BSGraphics::TriShape& a_mesh, float a_alphaRef);
		void GatherShape(RE::BSMultiStreamInstanceTriShape& a_shape, const engine::WorldCameraRecord& a_camera, const Planes& a_planes);
		void Dispatch(ID3D11DeviceContext* a_context, ID3D11ShaderResourceView* a_objectMap, ID3D11ShaderResourceView* a_terrainMap);
		void PollReadback(ID3D11DeviceContext* a_context);
		void QueueReadback(ID3D11DeviceContext* a_context);

		winrt::com_ptr<ID3D11Device> _device;
		winrt::com_ptr<ID3DDeviceContextState> _state;
		winrt::com_ptr<ID3D11ComputeShader> _cull;
		std::unique_ptr<buffer::ConstantBuffer> _constants;
		render::HiZPyramid _hiZ;
		UploadBuffer _chunkBuffer;
		UploadBuffer _shapeBuffer;
		RawBuffer _args;
		RawBuffer _survivors;

		winrt::com_ptr<ID3D11Buffer> _readback;
		std::uint32_t _readbackCapacity = 0;
		std::uint32_t _readbackShapes = 0;
		std::uint32_t _readbackSubmitted = 0;

		// One frame's gather, by instance stream.
		std::unordered_map<const RE::BSGraphics::VertexBuffer*, Entry> _groups;
		std::vector<Chunk> _chunks;
		std::vector<ShapeRecord> _shapes;
		std::vector<Mesh> _meshes;
		std::vector<std::uint32_t> _argData;
		std::uint32_t _submitted = 0;
		FarClumps _farClumps;
		bool _useFarClumps = false;
		Stats _stats;
	};
}
