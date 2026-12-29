#include "FarClumps.h"

#include "Features/GrassOptimizations/GrassClump.h"
#include "Log.h"
#include "Render/Annotation.h"

#include <DirectXPackedVector.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <exception>
#include <span>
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

		[[nodiscard]] GrassClump::Texture Decode(const DirectX::ScratchImage& a_source, float a_alphaRef)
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
			GrassClump::Texture out{ .width = static_cast<std::uint32_t>(decoded->width), .height = static_cast<std::uint32_t>(decoded->height), .texels = {}, .alphaRef = a_alphaRef };
			for (std::size_t y = 0; y < decoded->height; ++y) {
				const auto* row = decoded->pixels + y * decoded->rowPitch;
				out.texels.insert(out.texels.end(), row, row + decoded->width * 4);
			}
			return out;
		}
	}

	void FarClumps::Create(ID3D11Device* a_device)
	{
		_device.copy_from(a_device);
		_worker.Start([] {
			return [](const Job& a_job) {
				try {
					return Build(a_job);
				} catch (const std::exception& error) {
					L->error("Could not simplify a grass mesh: {}", error.what());
					return Result{ .source = a_job.source, .vertices = {}, .indices = {} };
				}
			};
		});
	}

	void FarClumps::Update(ID3D11DeviceContext* a_context)
	{
		for (const auto& result : _worker.TakeResults()) {
			auto& entry = _entries.at(result.source);
			entry.state = State::kDone;
			if (result.indices.empty())
				continue;
			Mesh mesh{
				.vertices = Upload(_device.get(), result.vertices, D3D11_BIND_VERTEX_BUFFER, "GrassOptimizations::FarClump.Vertices"),
				.indices = Upload(_device.get(), result.indices, D3D11_BIND_INDEX_BUFFER, "GrassOptimizations::FarClump.Indices"),
				.indexCount = static_cast<std::uint32_t>(result.indices.size())
			};
			if (mesh.vertices && mesh.indices)
				entry.mesh = std::move(mesh);
		}

		std::uint32_t pending = 0;
		std::uint32_t simplified = 0;
		for (auto it = _entries.begin(); it != _entries.end();) {
			auto& [source, entry] = *it;
			if (entry.state == State::kReading && !FinishRead(a_context, source, entry)) {
				++pending;
				++it;
				continue;
			}
			// The last reference is this one, so the game dropped the mesh.
			if (entry.state == State::kDone && source->refCount == 1) {
				RE::BSGraphics::Renderer::GetSingleton()->DecRef(source);
				it = _entries.erase(it);
				continue;
			}
			pending += entry.state != State::kDone;
			simplified += entry.mesh.indexCount != 0;
			++it;
		}
		_stats.pending.store(pending, std::memory_order_relaxed);
		_stats.simplified.store(simplified, std::memory_order_relaxed);
		_stats.whole.store(static_cast<std::uint32_t>(_entries.size()) - pending - simplified, std::memory_order_relaxed);
	}

	const FarClumps::Mesh* FarClumps::Find(ID3D11DeviceContext* a_context, const Source& a_source)
	{
		auto* key = a_source.mesh.vertexBuffer;
		const auto [found, added] = _entries.try_emplace(key);
		auto& entry = found->second;
		if (added) {
			RE::BSGraphics::Renderer::GetSingleton()->IncRef(key);
			if (BeginRead(a_context, a_source, entry))
				entry.state = State::kReading;
			else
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
		readback.alphaRef = a_source.alphaRef;
		readback.vertices = CopyOut(_device.get(), a_context, *a_source.mesh.vertexBuffer, readback.vertexBytes);
		readback.indices = CopyOut(_device.get(), a_context, *a_source.mesh.indexBuffer, readback.indexCount * sizeof(std::uint16_t));
		// Last, so the buffers are ready once it is.
		readback.texture = CopyOut(_device.get(), a_context, a_source.diffuse, readback.textureDesc);
		return readback.vertices && readback.indices && readback.texture;
	}

	bool FarClumps::FinishRead(ID3D11DeviceContext* a_context, RE::BSGraphics::VertexBuffer* a_key, Entry& a_entry)
	{
		auto& readback = a_entry.readback;
		D3D11_MAPPED_SUBRESOURCE mapped{};
		const auto result = a_context->Map(readback.texture.get(), 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &mapped);
		if (result == DXGI_ERROR_WAS_STILL_DRAWING)
			return false;
		Job job{ .source = a_key, .layout = a_entry.layout, .vertices = {}, .indices = {}, .texture = {}, .alphaRef = readback.alphaRef };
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

	FarClumps::Result FarClumps::Build(const Job& a_job)
	{
		using namespace DirectX::PackedVector;
		const auto [stride, uvOffset] = a_job.layout;
		Result out{ .source = a_job.source, .vertices = {}, .indices = {} };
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
		const auto simple = GrassClump::Simplify(clump, Decode(a_job.texture, a_job.alphaRef));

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
		if (!out.indices.empty())
			L->debug("Simplified a grass mesh from {} to {} vertices", count, simple.vertices.size());
		return out;
	}
}
