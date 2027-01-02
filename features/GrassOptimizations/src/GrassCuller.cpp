#include "GrassCuller.h"

#include "FarGrass.h"
#include "RE/B/BSLightingShaderMaterialBase.h"
#include "RE/B/BSShaderProperty.h"
#include "RE/N/NiAlphaProperty.h"
#include "RE/S/Setting.h"
#include "Render/Annotation.h"
#include "Render/ComputePasses.h"
#include "Render/Engine.h"
#include "Render/EngineHeaps.h"
#include "Render/RenderExtents.h"
#include "Render/RendererContext.h"
#include "Render/ScopedContextState.h"
#include "TopDownMap.h"
#include "Utils/CSUtil.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <limits>
#include <span>

namespace cs::features::grass_optimizations
{
	namespace
	{
		using RE::BSGraphics::ShaderFlags;

		constexpr std::uint32_t kRecordStride = 32;
		constexpr std::uint32_t kChunkInstances = 64;
		// Mirrors CullCS.hlsl kDispatchWidth.
		constexpr std::uint32_t kDispatchWidth = 1024;
		constexpr std::uint32_t kDrawWords = 5;
		// The whole mesh's draw, then the far clump's.
		constexpr std::uint32_t kArgsWords = 2 * kDrawWords;
		constexpr std::uint32_t kArgsStride = kArgsWords * sizeof(std::uint32_t);
		// Upstream's allowance for wind and collision around each instance.
		constexpr float kDeformPadding = 128.0f;
		// The random scale term reaches 1, so an instance can double in size.
		constexpr float kMaxInstanceScale = 2.0f;

		// Mirrors CullCS.hlsl Cull.
		struct CullConstants
		{
			DirectX::XMFLOAT4 cameraViewProj[4];
			std::array<DirectX::XMFLOAT4, 6> frustumPlanes;

			DirectX::XMFLOAT3 eyeOffset;
			float maxDistance;

			float fadeStart;
			float fadeRange;
			float invisibleFadeCull;
			// Pixels a unit covers at clip W 1.
			float pixelScale;

			DirectX::XMFLOAT2 hiZSize;
			float hiZMipCount;
			float projectionWLength;

			float occlusionDepthBias;
			float occlusionTightness;
			float ndcDepthAtInfinity;
			float ndcDepthNumerator;

			std::uint32_t hiZEnabled;
			float deformPadding;
			// Byte offset of the clipped count in the argument buffer.
			std::uint32_t clippedAddress;
			float farClumpPixelSize;

			DirectX::XMFLOAT2 objectMapOffset;
			float objectMapTexelsPerUnit;
			float objectClearance;

			DirectX::XMFLOAT2 terrainMapOffset;
			float terrainMapTexelsPerUnit;
			// Camera-relative height of depth 0.
			float terrainMapTop;

			DirectX::XMFLOAT2 loadedCenter;
			float loadedHalfSize;
			float edgeFadeFraction;

			float minDensity;
			float fullDetailPixelSize;
			float meshCostBias;
			float costBiasStartDistance;
		};
		static_assert(sizeof(CullConstants) == 304);

		[[nodiscard]] float Length3(const DirectX::XMFLOAT4& a_row) noexcept
		{
			return std::sqrt(a_row.x * a_row.x + a_row.y * a_row.y + a_row.z * a_row.z);
		}

		// FO4: matrices are row vector, so a clip component is a column.
		[[nodiscard]] std::array<DirectX::XMFLOAT4, 4> ClipRows(const DirectX::XMFLOAT4X4& a_matrix) noexcept
		{
			std::array<DirectX::XMFLOAT4, 4> rows;
			for (std::size_t i = 0; i < rows.size(); ++i)
				rows[i] = { a_matrix.m[0][i], a_matrix.m[1][i], a_matrix.m[2][i], a_matrix.m[3][i] };
			return rows;
		}

		// Inward unit planes of the clip volume the hardware clips against.
		[[nodiscard]] std::array<DirectX::XMFLOAT4, 6> FrustumPlanes(const std::array<DirectX::XMFLOAT4, 4>& a_rows) noexcept
		{
			const auto& [x, y, z, w] = a_rows;
			const auto plane = [](const DirectX::XMFLOAT4& a_base, const DirectX::XMFLOAT4& a_row, float a_sign) {
				DirectX::XMFLOAT4 out{ a_base.x + a_sign * a_row.x, a_base.y + a_sign * a_row.y, a_base.z + a_sign * a_row.z, a_base.w + a_sign * a_row.w };
				const float inverse = 1.0f / std::max(Length3(out), std::numeric_limits<float>::min());
				return DirectX::XMFLOAT4{ out.x * inverse, out.y * inverse, out.z * inverse, out.w * inverse };
			};
			return { plane(w, x, 1.0f), plane(w, x, -1.0f), plane(w, y, 1.0f), plane(w, y, -1.0f), plane({}, z, 1.0f), plane(w, z, -1.0f) };
		}

		[[nodiscard]] bool OutsideFrustum(const RE::BSMultiBoundAABB& a_box, const DirectX::XMFLOAT4& a_posAdjust, float a_padding, const std::array<DirectX::XMFLOAT4, 6>& a_planes) noexcept
		{
			const float x = a_box.center.x - a_posAdjust.x;
			const float y = a_box.center.y - a_posAdjust.y;
			const float z = a_box.center.z - a_posAdjust.z;
			return std::ranges::any_of(a_planes, [&](const DirectX::XMFLOAT4& a_plane) {
				const float reach = std::abs(a_plane.x) * a_box.halfExtents.x + std::abs(a_plane.y) * a_box.halfExtents.y + std::abs(a_plane.z) * a_box.halfExtents.z;
				return a_plane.x * x + a_plane.y * y + a_plane.z * z + a_plane.w < -(reach + a_padding);
			});
		}

		// Upstream's cost scale: eight triangles cost one.
		[[nodiscard]] float MeshCost(std::uint32_t a_triangles) noexcept
		{
			return std::sqrt(std::max(1.0f, static_cast<float>(a_triangles) / 8.0f));
		}

		// 0 without an alpha test.
		[[nodiscard]] float AlphaTestRef(const RE::BSGeometry& a_shape) noexcept
		{
			const auto* alpha = a_shape.GetAlphaProperty();
			return alpha && alpha->GetAlphaTesting() ? static_cast<std::uint8_t>(alpha->alphaTestRef) / 255.0f : 0.0f;
		}

		[[nodiscard]] CullConstants BuildConstants(
			const RE::BGSGrassManager& a_manager,
			const engine::WorldCameraRecord& a_camera,
			const std::array<DirectX::XMFLOAT4, 4>& a_rows,
			const std::array<DirectX::XMFLOAT4, 6>& a_planes,
			const Settings& a_settings,
			const std::optional<Fade>& a_fade)
		{
			CullConstants constants{};
			std::ranges::copy(a_rows, constants.cameraViewProj);
			constants.frustumPlanes = a_planes;
			const auto eye = engine::CameraWorldOrigin(a_camera);
			constants.eyeOffset = { eye.x - a_camera.PosAdjust.x, eye.y - a_camera.PosAdjust.y, eye.z - a_camera.PosAdjust.z };

			// The engine clamps the fade end to the loaded grid at grassRadius.
			static const auto* startSetting = RE::GetINISetting("fGrassStartFadeDistance:Grass");
			const float engineEnd = a_manager.grassRadius;
			const auto fade = a_fade.value_or(Fade{ startSetting ? std::min(engineEnd, startSetting->GetFloat()) : engineEnd, engineEnd });
			constants.fadeStart = fade.start;
			constants.fadeRange = std::max(fade.end - fade.start, 1e-4f);
			constants.maxDistance = a_settings.RenderDistanceOverride > 0.0f ? std::min(fade.end, a_settings.RenderDistanceOverride) : fade.end;
			constants.edgeFadeFraction = a_settings.EnableEdgeFade ? a_settings.EdgeFadeFraction : 0.0f;
			constants.invisibleFadeCull = a_settings.InvisibleFadeCull;
			// Output pixels, so an upscaler preset does not change the density.
			constants.pixelScale = Length3(a_rows[1]) * 0.5f * static_cast<float>(render::GetRenderResolution().output.height);
			constants.minDensity = a_settings.MinDensity;
			constants.fullDetailPixelSize = a_settings.FullDetailPixelSize;
			constants.meshCostBias = a_settings.MeshCostBias;
			constants.costBiasStartDistance = a_settings.CostBiasStartDistance;
			constants.farClumpPixelSize = a_settings.FarClumpPixelSize;

			const auto& z = a_rows[2];
			const auto& w = a_rows[3];
			const float wLength = Length3(w);
			constants.projectionWLength = wLength;
			constants.occlusionDepthBias = a_settings.OcclusionDepthBias;
			constants.occlusionTightness = a_settings.OcclusionTightness;
			constants.ndcDepthAtInfinity = (z.x * w.x + z.y * w.y + z.z * w.z) / (wLength * wLength);
			constants.ndcDepthNumerator = z.w - constants.ndcDepthAtInfinity * w.w;
			constants.deformPadding = kDeformPadding;
			return constants;
		}
	}

	void GrassCuller::RawBuffer::Reserve(ID3D11Device* a_device, std::uint32_t a_bytes, UINT a_bind, UINT a_misc, std::string_view a_name)
	{
		if (capacity >= a_bytes)
			return;
		const auto bytes = std::max(std::bit_ceil(a_bytes), 4096u);
		D3D11_BUFFER_DESC desc{};
		desc.ByteWidth = bytes;
		desc.Usage = D3D11_USAGE_DEFAULT;
		desc.BindFlags = D3D11_BIND_UNORDERED_ACCESS | a_bind;
		desc.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS | a_misc;
		winrt::com_ptr<ID3D11Buffer> created;
		DX::ThrowIfFailed(a_device->CreateBuffer(&desc, nullptr, created.put()));
		const D3D11_UNORDERED_ACCESS_VIEW_DESC uav{
			.Format = DXGI_FORMAT_R32_TYPELESS,
			.ViewDimension = D3D11_UAV_DIMENSION_BUFFER,
			.Buffer = { .FirstElement = 0, .NumElements = bytes / 4, .Flags = D3D11_BUFFER_UAV_FLAG_RAW }
		};
		winrt::com_ptr<ID3D11UnorderedAccessView> createdView;
		DX::ThrowIfFailed(a_device->CreateUnorderedAccessView(created.get(), &uav, createdView.put()));
		render::annotation::SetName(created.get(), a_name);
		buffer = std::move(created);
		view = std::move(createdView);
		capacity = bytes;
	}

	template <class T>
	void GrassCuller::UploadBuffer::Upload(const std::vector<T>& a_data, std::string_view a_name)
	{
		const auto count = static_cast<std::uint32_t>(a_data.size());
		if (capacity < count) {
			const auto elements = std::max(std::bit_ceil(count), 64u);
			auto created = std::make_unique<cs::buffer::StructuredBuffer>(cs::buffer::StructuredBufferDesc<T>(elements, false, true), elements);
			created->CreateSRV();
			created->SetName(a_name);
			buffer = std::move(created);
			capacity = elements;
		}
		buffer->Update(a_data.data(), a_data.size() * sizeof(T));
	}

	void GrassCuller::Create(ID3D11Device* a_device)
	{
		_cull = util::RequireComputeShader("GrassOptimizations/Cull.CS", L"Data\\Shaders\\FO4\\GrassOptimizations\\CullCS.hlsl");
		_hiZ.Create(a_device, "GrassOptimizations");
		_state = render::CreateContextState(a_device);
		_constants = std::make_unique<buffer::ConstantBuffer>(buffer::ConstantBufferDesc<CullConstants>());
		_constants->SetName("GrassOptimizations::Cull.CB");
		_farClumps.Create(a_device);
		_device.copy_from(a_device);
	}

	bool GrassCuller::Cull(
		RE::BGSGrassManager& a_manager,
		const engine::WorldCameraRecord& a_camera,
		const Settings& a_settings,
		const FarGrass& a_farGrass,
		const std::optional<ObjectMap::View>& a_objects,
		const std::optional<TerrainMap::View>& a_terrain)
	{
		auto* context = engine::GetImmediateContext();
		if (!context || !_device)
			return false;
		PollReadback(context);
		_farClumps.Update(context, a_manager, a_farGrass);

		const auto rows = ClipRows(a_camera.ViewProjection);
		const auto planes = FrustumPlanes(rows);
		_useFarClumps = a_settings.FarClumpPixelSize > 0.0f;
		Gather(a_manager, a_camera, planes);
		if (_chunks.empty())
			return true;

		auto constants = BuildConstants(a_manager, a_camera, rows, planes, a_settings, a_farGrass.GetFade());
		// The clipped count follows the last shape's draw arguments.
		constants.clippedAddress = static_cast<std::uint32_t>(_shapes.size()) * kArgsStride;
		_argData.push_back(0);
		if (a_objects) {
			const float scale = a_objects->texelsPerUnit;
			constants.objectMapOffset = { (a_camera.PosAdjust.x - a_objects->origin.x) * scale, (a_camera.PosAdjust.y - a_objects->origin.y) * scale };
			constants.objectMapTexelsPerUnit = scale;
			constants.objectClearance = a_settings.ObjectClearance;
		}
		if (a_terrain) {
			const float scale = a_terrain->texelsPerUnit;
			const auto& eye = a_camera.PosAdjust;
			constants.terrainMapOffset = { (eye.x - a_terrain->origin.x) * scale, (eye.y - a_terrain->origin.y) * scale };
			constants.terrainMapTexelsPerUnit = scale;
			constants.terrainMapTop = kMapHeightRange * 0.5f - eye.z;
			constants.loadedCenter = { a_terrain->loaded.centerX - eye.x, a_terrain->loaded.centerY - eye.y };
			constants.loadedHalfSize = a_terrain->loaded.halfSize;
		}

		// The swap also detaches the depth view, so the pyramid can read it.
		const render::ScopedContextState state{ context, _state.get() };
		if (!state.IsActive())
			return false;
		auto* depth = engine::GetSceneDepthSRV();
		const auto rendered = render::GetRenderResolution().render;
		if (a_settings.EnableOcclusionCulling && depth && rendered.IsValid()) {
			_hiZ.Build(_device.get(), context, depth, rendered);
			constants.hiZEnabled = 1;
			constants.hiZSize = _hiZ.UVScale();
			constants.hiZMipCount = static_cast<float>(_hiZ.MipCount());
		}
		_constants->Update(constants);
		Dispatch(context, a_objects ? a_objects->distance : nullptr, a_terrain ? a_terrain->depth : nullptr);
		QueueReadback(context);
		return true;
	}

	void GrassCuller::Gather(RE::BGSGrassManager& a_manager, const engine::WorldCameraRecord& a_camera, const Planes& a_planes)
	{
		_groups.clear();
		_chunks.clear();
		_shapes.clear();
		_meshes.clear();
		_argData.clear();
		_submitted = 0;
		for (auto* counter : { &_stats.shapes, &_stats.groups, &_stats.visibleGroups, &_stats.instances })
			counter->store(0, std::memory_order_relaxed);
		for (auto& counter : _stats.fallbacks)
			counter.store(0, std::memory_order_relaxed);

		ForEachGrassShape(a_manager, [&](RE::BSMultiStreamInstanceTriShape& a_shape) {
			GatherShape(a_shape, a_camera, a_planes);
		});
		_stats.submitted.store(_submitted, std::memory_order_relaxed);
	}

	void GrassCuller::GatherShape(RE::BSMultiStreamInstanceTriShape& a_shape, const engine::WorldCameraRecord& a_camera, const Planes& a_planes)
	{
		_stats.shapes.fetch_add(1, std::memory_order_relaxed);
		auto* mesh = static_cast<RE::BSGraphics::TriShape*>(a_shape.rendererData);
		std::optional<Fallback> meshFallback;
		if (!mesh || !engine::IsUploaded(mesh->vertexBuffer) || !engine::IsUploaded(mesh->indexBuffer))
			meshFallback = Fallback::kMeshPending;
		else if (((a_shape.vertexDesc.desc >> 2) & 0x3C) != kRecordStride)
			meshFallback = Fallback::kLayout;

		const float alphaRef = AlphaTestRef(a_shape);
		const auto* farClump = _useFarClumps && !meshFallback ? FindFarClump(a_shape, *mesh, alphaRef) : nullptr;
		const auto& modelBound = a_shape.modelBound;
		// How far the clump reaches past the grass mesh's bound.
		float farReach = 0.0f;
		if (farClump) {
			const auto& center = farClump->bound.Center;
			const float radius = farClump->bound.Radius;
			farReach = std::max(modelBound.center.GetDistance({ center.x, center.y, center.z }) + radius - modelBound.fRadius, 0.0f);
		}
		const float reach = modelBound.center.Length() + modelBound.fRadius + farReach;
		const float padding = reach * kMaxInstanceScale + kDeformPadding;

		const auto shapeIndex = static_cast<std::uint32_t>(_shapes.size());
		const std::uint32_t outputBase = _submitted;
		auto& heaps = engine::GetEngineHeapViews();
		for (auto* group : a_shape.groups) {
			// The engine's draw loop skips the same groups.
			if (!group || !group->visible || !group->instanceData || !group->instanceCount)
				continue;
			const auto count = group->instanceCount;
			_stats.groups.fetch_add(1, std::memory_order_relaxed);
			_stats.instances.fetch_add(count, std::memory_order_relaxed);
			auto& entry = _groups[group->instanceData];
			entry = { GroupDraw::kSkip, shapeIndex };
			// The engine's own cull honors hidden, but the open gates skip it.
			if (group->hidden || OutsideFrustum(group->bound, a_camera.PosAdjust, padding, a_planes))
				continue;
			_stats.visibleGroups.fetch_add(1, std::memory_order_relaxed);

			const auto fallback = [&](Fallback a_reason) {
				entry.draw = GroupDraw::kEngine;
				_stats.fallbacks[std::to_underlying(a_reason)].fetch_add(1, std::memory_order_relaxed);
			};
			if (meshFallback) {
				fallback(*meshFallback);
				continue;
			}
			if (!engine::IsUploaded(group->instanceData)) {
				fallback(Fallback::kInstancesPending);
				continue;
			}
			if (!group->instanceData->heapAllocated) {
				fallback(Fallback::kNotInHeap);
				continue;
			}
			const int heap = heaps.Slot(*group->instanceData);
			if (heap < 0) {
				fallback(Fallback::kNoHeapView);
				continue;
			}

			for (std::uint32_t first = 0; first < count; first += kChunkInstances) {
				_chunks.push_back({ .heap = static_cast<std::uint32_t>(heap),
					.address = group->instanceData->dataOffset + first * kRecordStride,
					.count = std::min(count - first, kChunkInstances),
					.shape = shapeIndex });
			}
			// The first submitted group draws for the whole shape.
			if (_submitted == outputBase)
				entry.draw = GroupDraw::kIndirect;
			_submitted += count;
		}
		if (_submitted == outputBase)
			return;

		const auto* property = static_cast<const RE::BSShaderProperty*>(a_shape.properties[1].get());
		const bool fades = property && property->flags.any(RE::BSShaderProperty::EShaderPropertyFlag::kVertexColors);
		const auto& origin = a_shape.world.translate;
		const bool uniform = property && property->flags.any(RE::BSShaderProperty::EShaderPropertyFlag::kUniformScale);
		_shapes.push_back({ .origin = { origin.x - a_camera.PosAdjust.x, origin.y - a_camera.PosAdjust.y, origin.z - a_camera.PosAdjust.z },
			.uniformScale = uniform ? 1.0f : 0.0f,
			.boundCenter = { modelBound.center.x, modelBound.center.y, modelBound.center.z },
			.boundRadius = modelBound.fRadius,
			.outputBase = outputBase,
			.meshCost = MeshCost(a_shape.numTriangles),
			// Below this fade the pixel shader discards the whole clump.
			.alphaTestRef = fades ? alphaRef : 0.0f,
			.farReach = farClump ? farReach : -1.0f });
		_meshes.push_back({ mesh, a_shape.vertexDesc.desc, farClump });
		_argData.insert(_argData.end(), { a_shape.numTriangles * 3, 0u, 0u, 0u, outputBase });
		// Far survivors fill the shape's records from the end.
		_argData.insert(_argData.end(), { farClump ? farClump->indexCount : 0u, 0u, 0u, 0u, _submitted });
	}

	const FarClumps::Mesh* GrassCuller::FindFarClump(const RE::BSMultiStreamInstanceTriShape& a_shape, const RE::BSGraphics::TriShape& a_mesh, float a_alphaRef)
	{
		const auto* property = static_cast<const RE::BSShaderProperty*>(a_shape.properties[1].get());
		const auto* material = property ? static_cast<const RE::BSLightingShaderMaterialBase*>(property->material) : nullptr;
		const auto* diffuse = material && material->diffuseTexture ? material->diffuseTexture->rendererTexture : nullptr;
		if (!diffuse || !diffuse->srView)
			return nullptr;
		return _farClumps.Find(engine::GetImmediateContext(), { .shape = a_shape,
																  .mesh = a_mesh,
																  .vertexDesc = a_shape.vertexDesc,
																  .vertices = a_shape.numVertices,
																  .triangles = a_shape.numTriangles,
																  .diffuse = *material->diffuseTexture,
																  .sampling = { .alphaRef = a_alphaRef, .wrap = material->textureClampMode != RE::BSGraphics::TextureAddressMode::kClamp_S_Clamp_T } });
	}

	void GrassCuller::Dispatch(ID3D11DeviceContext* a_context, ID3D11ShaderResourceView* a_objectMap, ID3D11ShaderResourceView* a_terrainMap)
	{
		// Whole rows; the padding chunks hold no instances.
		const auto dispatchRows = (static_cast<std::uint32_t>(_chunks.size()) + kDispatchWidth - 1) / kDispatchWidth;
		_chunks.resize(static_cast<std::size_t>(dispatchRows) * kDispatchWidth);
		_chunkBuffer.Upload(_chunks, "GrassOptimizations::Chunks");
		_shapeBuffer.Upload(_shapes, "GrassOptimizations::Shapes");
		const auto argBytes = static_cast<std::uint32_t>(_argData.size() * sizeof(std::uint32_t));
		_args.Reserve(_device.get(), argBytes, 0, D3D11_RESOURCE_MISC_DRAWINDIRECT_ARGS, "GrassOptimizations::Args");
		_survivors.Reserve(_device.get(), _submitted * kRecordStride, D3D11_BIND_VERTEX_BUFFER, 0, "GrassOptimizations::Survivors");
		const D3D11_BOX box{ 0, 0, 0, argBytes, 1, 1 };
		a_context->UpdateSubresource(_args.buffer.get(), 0, &box, _argData.data(), 0, 0);

		// Heaps take t0 to t7, as EngineHeaps.hlsli declares.
		ID3D11ShaderResourceView* views[engine::kEngineHeapCount + 5]{};
		engine::GetEngineHeapViews().CopyRaw(std::span{ views }.first<engine::kEngineHeapCount>());
		views[8] = _hiZ.SRV();
		views[9] = _chunkBuffer.buffer->SRV();
		views[10] = _shapeBuffer.buffer->SRV();
		views[11] = a_objectMap;
		views[12] = a_terrainMap;
		auto* constants = _constants->CB();
		a_context->CSSetConstantBuffers(0, 1, &constants);
		render::ComputePasses passes{ a_context };
		passes.Run(_cull.get(), views, { _args.view.get(), _survivors.view.get() }, kDispatchWidth, dispatchRows, 1, "GrassOptimizations::Cull");
	}

	GroupDraw GrassCuller::Find(const RE::BSGraphics::VertexBuffer* a_stream) const noexcept
	{
		const auto found = _groups.find(a_stream);
		return found != _groups.end() ? found->second.draw : GroupDraw::kEngine;
	}

	void GrassCuller::Draw(const RE::BSGraphics::VertexBuffer* a_stream) const
	{
		const auto shape = _groups.at(a_stream).shape;
		const auto& mesh = _meshes[shape];
		auto* context = engine::GetImmediateContext();
		auto& shadow = engine::GetActiveContext()->shadowState;
		constexpr auto kTriangleList = REX::W32::D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
		if (shadow.primitiveTopology != kTriangleList) {
			shadow.primitiveTopology = kTriangleList;
			shadow.stateUpdateFlags |= std::to_underlying(ShaderFlags::DIRTY_PRIMITIVE_TOPOLOGY);
		}
		const auto draw = [&](std::uint64_t a_vertexDesc, ID3D11Buffer* a_vertices, UINT a_vertexOffset, ID3D11Buffer* a_indices, UINT a_indexOffset, UINT a_args) {
			// The state writes DrawInstancedTriShape makes before its flush.
			if (shadow.vertexDesc != a_vertexDesc) {
				shadow.vertexDesc = a_vertexDesc;
				shadow.stateUpdateFlags |= std::to_underlying(ShaderFlags::DIRTY_INPUT_LAYOUT);
			}
			RE::BSGraphics::SetDirtyStates(false, false);
			ID3D11Buffer* buffers[]{ a_vertices, _survivors.buffer.get() };
			const UINT strides[]{ static_cast<UINT>(a_vertexDesc * 4) & 0x3C, kRecordStride };
			const UINT offsets[]{ a_vertexOffset, 0 };
			context->IASetIndexBuffer(a_indices, DXGI_FORMAT_R16_UINT, a_indexOffset);
			context->IASetVertexBuffers(0, 2, buffers, strides, offsets);
			context->DrawIndexedInstancedIndirect(_args.buffer.get(), a_args);
		};
		const auto& vertices = *mesh.buffers->vertexBuffer;
		const auto& indices = *mesh.buffers->indexBuffer;
		const UINT args = shape * kArgsStride;
		draw(mesh.vertexDesc, reinterpret_cast<ID3D11Buffer*>(vertices.buffer), vertices.dataOffset,
			reinterpret_cast<ID3D11Buffer*>(indices.buffer), indices.dataOffset, args);
		if (const auto* clump = mesh.farClump)
			draw(clump->vertexDesc, clump->vertices.get(), clump->vertexOffset, clump->indices.get(), clump->indexOffset, args + kDrawWords * sizeof(std::uint32_t));
	}

	void GrassCuller::QueueReadback(ID3D11DeviceContext* a_context)
	{
		if (_readbackShapes)
			return;
		if (_readbackCapacity < _args.capacity) {
			D3D11_BUFFER_DESC desc{};
			desc.ByteWidth = _args.capacity;
			desc.Usage = D3D11_USAGE_STAGING;
			desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
			_readback = nullptr;
			DX::ThrowIfFailed(_device->CreateBuffer(&desc, nullptr, _readback.put()));
			render::annotation::SetName(_readback.get(), "GrassOptimizations::Readback");
			_readbackCapacity = _args.capacity;
		}
		_readbackShapes = static_cast<std::uint32_t>(_shapes.size());
		_readbackSubmitted = _submitted;
		const D3D11_BOX box{ 0, 0, 0, static_cast<UINT>(_argData.size() * sizeof(std::uint32_t)), 1, 1 };
		a_context->CopySubresourceRegion(_readback.get(), 0, 0, 0, 0, _args.buffer.get(), 0, &box);
	}

	void GrassCuller::PollReadback(ID3D11DeviceContext* a_context)
	{
		if (!_readbackShapes)
			return;
		D3D11_MAPPED_SUBRESOURCE mapped{};
		const auto result = a_context->Map(_readback.get(), 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &mapped);
		if (result == DXGI_ERROR_WAS_STILL_DRAWING)
			return;
		if (SUCCEEDED(result)) {
			const std::span words{ static_cast<const std::uint32_t*>(mapped.pData), _readbackShapes * kArgsWords + 1 };
			std::uint32_t surviving = 0;
			std::uint32_t farClumps = 0;
			for (std::size_t i = 1; i < words.size() - 1; i += kArgsWords) {
				surviving += words[i] + words[i + kDrawWords];
				farClumps += words[i + kDrawWords];
			}
			const auto clipped = words.back();
			a_context->Unmap(_readback.get(), 0);
			_stats.readbackSubmitted.store(_readbackSubmitted, std::memory_order_relaxed);
			_stats.readbackSurviving.store(surviving, std::memory_order_relaxed);
			_stats.readbackFarClumps.store(farClumps, std::memory_order_relaxed);
			_stats.readbackClipped.store(clipped, std::memory_order_relaxed);
		}
		_readbackShapes = 0;
	}
}
