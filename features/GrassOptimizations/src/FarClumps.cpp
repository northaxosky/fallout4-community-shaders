#include "FarClumps.h"

#include "FarGrass.h"
#include "Features/GrassOptimizations/GrassClump.h"
#include "GrassWorker.h"
#include "Log.h"
#include "RE/B/BSLightingShaderMaterialBase.h"
#include "RE/B/BSLightingShaderProperty.h"
#include "RE/T/TESGrass.h"
#include "Render/Annotation.h"
#include "Render/EngineHeaps.h"

#include <DirectXPackedVector.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <exception>
#include <format>
#include <mutex>
#include <optional>
#include <ranges>
#include <span>
#include <string_view>
#include <utility>

namespace cs::features::grass_optimizations
{
	namespace
	{
		using RE::BSGraphics::Vertex;

		auto* L = log::Get("cs.feature.grassoptimizations.farclumps");

		// Large enough to tell a blade from the gap beside it.
		constexpr std::uint32_t kMaxTextureSize = 256;
		// Three halves, one pad half, then the texture coordinates.
		constexpr std::uint32_t kHalfPositionBytes = 8;
		// What the engine adds to a mesh's descriptor when it makes it grass.
		constexpr std::uint64_t kInstancedDesc = 0x8000000000000080;
		// The vertex attributes, without the precision and instance bits.
		constexpr std::uint64_t kAttributes = 0x1FFull << 44;

		using Half2 = std::array<std::uint16_t, 2>;
		using Half3 = std::array<std::uint16_t, 3>;

		template <class T>
		[[nodiscard]] T Load(std::span<const std::byte> a_bytes, std::size_t a_offset) noexcept
		{
			T value;
			std::memcpy(&value, a_bytes.data() + a_offset, sizeof(value));
			return value;
		}

		[[nodiscard]] winrt::com_ptr<ID3D11Buffer> CopyOut(ID3D11Device* a_device, ID3D11DeviceContext* a_context, const RE::BSGraphics::Buffer& a_source, std::uint32_t a_bytes)
		{
			const CD3D11_BUFFER_DESC desc{ a_bytes, 0, D3D11_USAGE_STAGING, D3D11_CPU_ACCESS_READ };
			winrt::com_ptr<ID3D11Buffer> staging;
			if (FAILED(a_device->CreateBuffer(&desc, nullptr, staging.put())))
				return nullptr;
			const D3D11_BOX box{ a_source.dataOffset, 0, 0, a_source.dataOffset + a_bytes, 1, 1 };
			a_context->CopySubresourceRegion(staging.get(), 0, 0, 0, 0, reinterpret_cast<ID3D11Buffer*>(a_source.buffer), 0, &box);
			return staging;
		}

		// Copies the first mip that fits; a_desc describes the copy.
		[[nodiscard]] winrt::com_ptr<ID3D11Texture2D> CopyOut(ID3D11Device* a_device, ID3D11DeviceContext* a_context, ID3D11ShaderResourceView* a_view, D3D11_TEXTURE2D_DESC& a_desc)
		{
			D3D11_SHADER_RESOURCE_VIEW_DESC view{};
			a_view->GetDesc(&view);
			if (view.ViewDimension != D3D11_SRV_DIMENSION_TEXTURE2D)
				return nullptr;
			winrt::com_ptr<ID3D11Resource> resource;
			a_view->GetResource(resource.put());
			const auto texture = resource.try_as<ID3D11Texture2D>();
			texture->GetDesc(&a_desc);
			const auto levels = a_desc.MipLevels;
			auto mip = view.Texture2D.MostDetailedMip;
			while (mip + 1 < levels && std::max(a_desc.Width, a_desc.Height) >> mip > kMaxTextureSize)
				++mip;
			a_desc.Width = std::max(a_desc.Width >> mip, 1u);
			a_desc.Height = std::max(a_desc.Height >> mip, 1u);
			a_desc.MipLevels = 1;
			a_desc.ArraySize = 1;
			a_desc.Format = view.Format;
			a_desc.Usage = D3D11_USAGE_STAGING;
			a_desc.BindFlags = 0;
			a_desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
			a_desc.MiscFlags = 0;
			winrt::com_ptr<ID3D11Texture2D> staging;
			if (FAILED(a_device->CreateTexture2D(&a_desc, nullptr, staging.put())))
				return nullptr;
			a_context->CopySubresourceRegion(staging.get(), 0, 0, 0, 0, texture.get(), mip, nullptr);
			return staging;
		}

		template <class T>
		[[nodiscard]] std::vector<T> ReadBuffer(ID3D11DeviceContext* a_context, ID3D11Buffer* a_staging, std::size_t a_count)
		{
			D3D11_MAPPED_SUBRESOURCE mapped{};
			if (FAILED(a_context->Map(a_staging, 0, D3D11_MAP_READ, 0, &mapped)))
				return {};
			const auto* first = static_cast<const T*>(mapped.pData);
			std::vector<T> out(first, first + a_count);
			a_context->Unmap(a_staging, 0);
			return out;
		}

		template <class T>
		[[nodiscard]] winrt::com_ptr<ID3D11Buffer> Upload(ID3D11Device* a_device, const std::vector<T>& a_data, UINT a_bind, std::string_view a_name)
		{
			const CD3D11_BUFFER_DESC desc{ static_cast<UINT>(a_data.size() * sizeof(T)), a_bind, D3D11_USAGE_IMMUTABLE };
			const D3D11_SUBRESOURCE_DATA data{ a_data.data(), 0, 0 };
			winrt::com_ptr<ID3D11Buffer> out;
			if (SUCCEEDED(a_device->CreateBuffer(&desc, &data, out.put())))
				render::annotation::SetName(out.get(), a_name);
			return out;
		}

		[[nodiscard]] GrassClump::Texture Decode(const DirectX::ScratchImage& a_source, const FarClumps::Sampling& a_sampling)
		{
			const auto& image = *a_source.GetImage(0, 0, 0);
			// The stored bytes, so sRGB formats decode without a conversion.
			auto stored = image;
			stored.format = DirectX::MakeLinear(image.format);
			DirectX::ScratchImage converted;
			const auto* decoded = &stored;
			if (stored.format != DXGI_FORMAT_R8G8B8A8_UNORM) {
				const auto result = DirectX::IsCompressed(stored.format) ?
				                        DirectX::Decompress(stored, DXGI_FORMAT_R8G8B8A8_UNORM, converted) :
				                        DirectX::Convert(stored, DXGI_FORMAT_R8G8B8A8_UNORM, DirectX::TEX_FILTER_DEFAULT, DirectX::TEX_THRESHOLD_DEFAULT, converted);
				if (FAILED(result))
					return {};
				decoded = converted.GetImage(0, 0, 0);
			}
			GrassClump::Texture out{ .width = static_cast<std::uint32_t>(decoded->width), .height = static_cast<std::uint32_t>(decoded->height), .texels = {}, .alphaRef = a_sampling.alphaRef, .wrap = a_sampling.wrap };
			for (std::size_t y = 0; y < decoded->height; ++y) {
				const auto* row = decoded->pixels + y * decoded->rowPitch;
				out.texels.insert(out.texels.end(), row, row + decoded->width * 4);
			}
			return out;
		}

		// Engine grass type IDs by shape; empty while the engine holds the map.
		[[nodiscard]] std::optional<std::unordered_map<const RE::BSMultiStreamInstanceTriShape*, std::uint32_t>> ReadGrassTypes(RE::BGSGrassManager& a_manager)
		{
			// Waiting could last as long as a model load.
			const std::unique_lock lock{ a_manager.grassTypeLock, std::try_to_lock };
			if (!lock)
				return std::nullopt;
			std::unordered_map<const RE::BSMultiStreamInstanceTriShape*, std::uint32_t> types;
			for (const auto& [key, type] : a_manager.grassTypes)
				types.emplace(type->shape, static_cast<std::uint32_t>(key));
			return types;
		}

		[[nodiscard]] std::string FileStem(std::string_view a_path)
		{
			a_path.remove_prefix(a_path.find_last_of("\\/") + 1);
			return std::string{ a_path.substr(0, a_path.rfind('.')) };
		}

		// Exporters leave rounding errors, so an exact match is too strict.
		[[nodiscard]] bool IsIdentity(const RE::NiTransform& a_transform) noexcept
		{
			constexpr std::array points{ RE::NiPoint3{ 0.0f, 0.0f, 0.0f }, RE::NiPoint3{ 1.0f, 0.0f, 0.0f }, RE::NiPoint3{ 0.0f, 1.0f, 0.0f }, RE::NiPoint3{ 0.0f, 0.0f, 1.0f } };
			return std::ranges::all_of(points, [&](const RE::NiPoint3& a_point) { return (a_transform * a_point).GetSquaredDistance(a_point) < 1e-6f; });
		}

		// Upstream's FindLODShape: false with a second mesh or a transform.
		[[nodiscard]] bool FindShape(RE::NiAVObject* a_object, RE::BSTriShape*& a_shape)
		{
			if (!a_object)
				return true;
			if (!IsIdentity(a_object->local))
				return false;
			if (auto* shape = a_object->IsTriShape()) {
				if (a_shape)
					return false;
				a_shape = shape;
			} else if (auto* node = a_object->IsNode()) {
				auto& children = node->GetChildren();
				for (std::uint16_t i = 0; i < children.end_index(); ++i) {
					if (!FindShape(children[i].get(), a_shape))
						return false;
				}
			}
			return true;
		}

		// Why the grass's draw cannot use this model; empty when it can.
		[[nodiscard]] std::string_view FindFault(RE::NiNode* a_root, RE::BSTriShape*& a_shape, const RE::BSGraphics::VertexDesc& a_grass, const RE::NiTexture* a_diffuse)
		{
			if (!FindShape(a_root, a_shape) || !a_shape)
				return "it needs exactly one mesh and no node or mesh transforms";
			const auto* mesh = static_cast<const RE::BSGraphics::TriShape*>(a_shape->rendererData);
			if (!mesh || !mesh->vertexBuffer || !mesh->indexBuffer || !a_shape->numTriangles)
				return "it has no triangles";
			if (a_grass.desc & ~mesh->vertexDesc.desc & kAttributes)
				return "it lacks a vertex attribute that the grass mesh has";
			// The draw keeps the grass's textures and alpha test.
			const auto* property = netimmerse_cast<RE::BSLightingShaderProperty*>(a_shape->properties[1].get());
			const auto* material = property ? static_cast<const RE::BSLightingShaderMaterialBase*>(property->material) : nullptr;
			if (!material || material->diffuseTexture.get() != a_diffuse)
				return "its diffuse texture is not the grass mesh's";
			return {};
		}
	}

	void FarClumps::Create(ID3D11Device* a_device)
	{
		_device.copy_from(a_device);
		_worker.Start([] {
			return [](const Job& a_job) {
				return std::visit([](const auto& a_work) {
					try {
						return Run(a_work);
					} catch (const std::exception& error) {
						L->error("Could not make a far grass mesh: {}", error.what());
						return Result{ .source = a_work.source, .model = {}, .vertices = {}, .indices = {}, .bound = {} };
					}
				},
					a_job);
			};
		});
	}

	void FarClumps::Stop() noexcept
	{
		_worker.Stop();
		// Main thread, like the engine's own release of a grass model.
		_entries.clear();
	}

	void FarClumps::TakeResults()
	{
		for (auto& result : _worker.TakeResults()) {
			auto& entry = _entries.at(result.source);
			if (entry.state == State::kLoading) {
				entry.model = std::move(result.model);
				entry.state = entry.model.root ? State::kUploading : State::kNoModel;
				continue;
			}
			entry.state = State::kDone;
			if (result.indices.empty())
				continue;
			Mesh mesh{
				.vertices = Upload(_device.get(), result.vertices, D3D11_BIND_VERTEX_BUFFER, "GrassOptimizations::FarClump.Vertices"),
				.indices = Upload(_device.get(), result.indices, D3D11_BIND_INDEX_BUFFER, "GrassOptimizations::FarClump.Indices"),
				.indexCount = static_cast<std::uint32_t>(result.indices.size()),
				.vertexDesc = entry.vertexDesc.desc,
				.bound = result.bound
			};
			if (mesh.vertices && mesh.indices)
				entry.mesh = std::move(mesh);
		}
	}

	void FarClumps::RequestModels(RE::BGSGrassManager& a_manager, const FarGrass& a_farGrass)
	{
		const auto isNew = [](const auto& a_entry) { return a_entry.second.state == State::kNew; };
		if (std::ranges::none_of(_entries, isNew))
			return;
		const auto types = ReadGrassTypes(a_manager);
		if (!types)
			return;
		for (auto& [source, entry] : _entries | std::views::filter(isNew)) {
			const auto type = types->find(entry.shape);
			const auto* grass = type != types->end() ? RE::TESForm::GetFormByID<RE::TESGrass>(a_farGrass.FindForm(type->second)) : nullptr;
			entry.state = grass ? State::kLoading : State::kNoModel;
			if (grass)
				_worker.Push(ModelJob{ .source = source, .name = FileStem(grass->GetModel()), .vertexDesc = entry.vertexDesc, .diffuse = entry.diffuse });
		}
	}

	void FarClumps::FinishUpload(Entry& a_entry)
	{
		const auto& shape = *a_entry.model.shape;
		const auto& mesh = *static_cast<const RE::BSGraphics::TriShape*>(shape.rendererData);
		if (!engine::IsUploaded(mesh.vertexBuffer) || !engine::IsUploaded(mesh.indexBuffer))
			return;
		auto& out = a_entry.mesh;
		out.vertices.copy_from(reinterpret_cast<ID3D11Buffer*>(mesh.vertexBuffer->buffer));
		out.indices.copy_from(reinterpret_cast<ID3D11Buffer*>(mesh.indexBuffer->buffer));
		out.vertexOffset = mesh.vertexBuffer->dataOffset;
		out.indexOffset = mesh.indexBuffer->dataOffset;
		out.indexCount = shape.numTriangles * 3;
		out.vertexDesc = mesh.vertexDesc.desc | kInstancedDesc;
		const auto& bound = shape.modelBound;
		out.bound = { { bound.center.x, bound.center.y, bound.center.z }, bound.fRadius };
		a_entry.state = State::kDone;
	}

	void FarClumps::Update(ID3D11DeviceContext* a_context, RE::BGSGrassManager& a_manager, const FarGrass& a_farGrass)
	{
		TakeResults();
		RequestModels(a_manager, a_farGrass);

		std::uint32_t pending = 0;
		std::uint32_t simplified = 0;
		std::uint32_t handMade = 0;
		for (auto it = _entries.begin(); it != _entries.end();) {
			auto& [source, entry] = *it;
			if (entry.state == State::kReading && !FinishRead(a_context, source, entry)) {
				++pending;
				++it;
				continue;
			}
			if (entry.state == State::kUploading)
				FinishUpload(entry);
			// The last reference is this one, so the game dropped the mesh.
			const bool working = entry.state == State::kLoading || entry.state == State::kBuilding;
			if (!working && source->refCount == 1) {
				RE::BSGraphics::Renderer::GetSingleton()->DecRef(source);
				it = _entries.erase(it);
				continue;
			}
			pending += entry.state != State::kDone;
			if (entry.mesh.indexCount)
				++(entry.model.root ? handMade : simplified);
			++it;
		}
		_stats.pending.store(pending, std::memory_order_relaxed);
		_stats.simplified.store(simplified, std::memory_order_relaxed);
		_stats.handMade.store(handMade, std::memory_order_relaxed);
		_stats.whole.store(static_cast<std::uint32_t>(_entries.size()) - pending - simplified - handMade, std::memory_order_relaxed);
	}

	const FarClumps::Mesh* FarClumps::Find(ID3D11DeviceContext* a_context, const Source& a_source)
	{
		auto* key = a_source.mesh.vertexBuffer;
		const auto [found, added] = _entries.try_emplace(key);
		auto& entry = found->second;
		if (added) {
			RE::BSGraphics::Renderer::GetSingleton()->IncRef(key);
			entry.shape = &a_source.shape;
			entry.diffuse = &a_source.diffuse;
			entry.vertexDesc = a_source.vertexDesc;
		} else if (entry.state == State::kNoModel) {
			const bool reading = BeginRead(a_context, a_source, entry);
			entry.state = reading ? State::kReading : State::kDone;
			if (!reading)
				entry.readback = {};
		}
		return entry.mesh.indexCount ? &entry.mesh : nullptr;
	}

	bool FarClumps::BeginRead(ID3D11DeviceContext* a_context, const Source& a_source, Entry& a_entry) const
	{
		auto desc = a_source.vertexDesc;
		a_entry.layout = { .stride = desc.GetSize(), .uvOffset = desc.GetAttributeOffset(Vertex::VA_TEXCOORD0) };
		if (!desc.HasFlag(Vertex::VF_UV) || a_entry.layout.uvOffset != kHalfPositionBytes || !a_source.vertices || !a_source.triangles)
			return false;
		auto& readback = a_entry.readback;
		readback.vertexBytes = a_source.vertices * a_entry.layout.stride;
		readback.indexCount = a_source.triangles * 3;
		readback.sampling = a_source.sampling;
		readback.vertices = CopyOut(_device.get(), a_context, *a_source.mesh.vertexBuffer, readback.vertexBytes);
		readback.indices = CopyOut(_device.get(), a_context, *a_source.mesh.indexBuffer, readback.indexCount * sizeof(std::uint16_t));
		// Last, so the buffers are ready once it is.
		readback.texture = CopyOut(_device.get(), a_context, reinterpret_cast<ID3D11ShaderResourceView*>(a_source.diffuse.rendererTexture->srView), readback.textureDesc);
		return readback.vertices && readback.indices && readback.texture;
	}

	bool FarClumps::FinishRead(ID3D11DeviceContext* a_context, RE::BSGraphics::VertexBuffer* a_key, Entry& a_entry)
	{
		auto& readback = a_entry.readback;
		D3D11_MAPPED_SUBRESOURCE mapped{};
		const auto result = a_context->Map(readback.texture.get(), 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &mapped);
		if (result == DXGI_ERROR_WAS_STILL_DRAWING)
			return false;
		ClumpJob job{ .source = a_key, .layout = a_entry.layout, .vertices = {}, .indices = {}, .texture = {}, .sampling = readback.sampling };
		bool read = false;
		if (SUCCEEDED(result)) {
			const auto& desc = readback.textureDesc;
			const DirectX::Image image{ desc.Width, desc.Height, desc.Format, mapped.RowPitch, mapped.DepthPitch, static_cast<std::uint8_t*>(mapped.pData) };
			read = SUCCEEDED(job.texture.InitializeFromImage(image));
			a_context->Unmap(readback.texture.get(), 0);
		}
		if (read) {
			job.vertices = ReadBuffer<std::byte>(a_context, readback.vertices.get(), readback.vertexBytes);
			job.indices = ReadBuffer<std::uint16_t>(a_context, readback.indices.get(), readback.indexCount);
		}
		readback = {};
		if (job.vertices.empty() || job.indices.empty()) {
			a_entry.state = State::kDone;
			return true;
		}
		a_entry.state = State::kBuilding;
		_worker.Push(std::move(job));
		return true;
	}

	FarClumps::Result FarClumps::Run(const ModelJob& a_job)
	{
		Result out{ .source = a_job.source, .model = {}, .vertices = {}, .indices = {}, .bound = {} };
		// FO4: one band draws far clumps, so either of upstream's tiers serves.
		for (const auto* tier : { "_LOD0", "_LOD1" }) {
			const auto path = std::format("LOD\\Grass\\{}{}.nif", a_job.name, tier);
			RE::NiPointer<RE::NiNode> root;
			if (RE::BSModelDB::Demand(path.c_str(), &root, GrassModelArgs()) != RE::BSResource::ErrorCode::kNone || !root)
				continue;
			RE::BSTriShape* shape = nullptr;
			const auto fault = FindFault(root.get(), shape, a_job.vertexDesc, a_job.diffuse);
			if (fault.empty()) {
				L->debug("Far grass uses {}", path);
				out.model = { std::move(root), shape };
				break;
			}
			L->warn("Far grass cannot use {}: {}", path, fault);
		}
		return out;
	}

	FarClumps::Result FarClumps::Run(const ClumpJob& a_job)
	{
		using namespace DirectX::PackedVector;
		const auto [stride, uvOffset] = a_job.layout;
		Result out{ .source = a_job.source, .model = {}, .vertices = {}, .indices = {}, .bound = {} };
		const auto count = static_cast<std::uint32_t>(a_job.vertices.size() / stride);
		if (std::ranges::any_of(a_job.indices, [&](std::uint16_t a_index) { return a_index >= count; }))
			return out;

		GrassClump::Mesh clump{ .vertices = {}, .indices = a_job.indices };
		clump.vertices.reserve(count);
		for (std::uint32_t i = 0; i < count; ++i) {
			const auto position = Load<Half3>(a_job.vertices, i * stride);
			const auto uv = Load<Half2>(a_job.vertices, i * stride + uvOffset);
			clump.vertices.push_back({ .position = { XMConvertHalfToFloat(position[0]), XMConvertHalfToFloat(position[1]), XMConvertHalfToFloat(position[2]) },
				.uv = { XMConvertHalfToFloat(uv[0]), XMConvertHalfToFloat(uv[1]) },
				.source = i });
		}
		const auto simple = GrassClump::Simplify(clump, Decode(a_job.texture, a_job.sampling));

		out.vertices.reserve(simple.vertices.size() * stride);
		for (const auto& vertex : simple.vertices) {
			const auto first = out.vertices.size();
			const auto source = a_job.vertices.begin() + static_cast<std::ptrdiff_t>(vertex.source) * stride;
			out.vertices.insert(out.vertices.end(), source, source + stride);
			const Half3 position{ XMConvertFloatToHalf(vertex.position.x), XMConvertFloatToHalf(vertex.position.y), XMConvertFloatToHalf(vertex.position.z) };
			const Half2 uv{ XMConvertFloatToHalf(vertex.uv.x), XMConvertFloatToHalf(vertex.uv.y) };
			std::memcpy(out.vertices.data() + first, position.data(), sizeof(position));
			std::memcpy(out.vertices.data() + first + uvOffset, uv.data(), sizeof(uv));
		}
		out.indices = simple.indices;
		if (!out.indices.empty()) {
			DirectX::BoundingSphere::CreateFromPoints(out.bound, simple.vertices.size(), &simple.vertices.front().position, sizeof(GrassClump::Vertex));
			L->debug("Simplified a grass mesh from {} to {} vertices", count, simple.vertices.size());
		}
		return out;
	}
}
