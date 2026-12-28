#pragma once

#include "ClumpSimplifier.h"
#include "RE/B/BSGraphics.h"
#include "Utils/WorkerQueue.h"

#include <DirectXTex.h>
#include <d3d11.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <vector>

#include <winrt/base.h>

namespace cs::features::grass_optimizations
{
	// A simpler clump for each grass mesh, seen far away. Render thread only.
	class FarClumps
	{
	public:
		struct Source
		{
			const RE::BSGraphics::TriShape& mesh;
			RE::BSGraphics::VertexDesc vertexDesc;
			std::uint32_t vertices;
			std::uint32_t triangles;
			ID3D11ShaderResourceView* diffuse;
			// 0 without an alpha test.
			float alphaRef;
		};

		// Keeps the source's vertex format.
		struct Mesh
		{
			winrt::com_ptr<ID3D11Buffer> vertices;
			winrt::com_ptr<ID3D11Buffer> indices;
			std::uint32_t indexCount = 0;
		};

		// Written on the render thread, read by telemetry.
		struct Stats
		{
			std::atomic<std::uint32_t> pending{ 0 };
			std::atomic<std::uint32_t> simplified{ 0 };
			// Meshes without a simpler version.
			std::atomic<std::uint32_t> whole{ 0 };
		};

		void Create(ID3D11Device* a_device);
		// Waits for the clump being built; no clump is built afterward.
		void Stop() noexcept { _worker.Stop(); }

		// Once a frame, before any Find: takes in finished work.
		void Update(ID3D11DeviceContext* a_context);
		// Null until the clump is built, and where the mesh stays whole.
		[[nodiscard]] const Mesh* Find(ID3D11DeviceContext* a_context, const Source& a_source);

		[[nodiscard]] const Stats& GetStats() const noexcept { return _stats; }

	private:
		enum class State : std::uint8_t
		{
			kReading,   // the GPU copies the source
			kBuilding,  // the worker has it
			kDone
		};

		struct Layout
		{
			std::uint32_t stride = 0;
			std::uint32_t uvOffset = 0;
		};

		struct Readback
		{
			winrt::com_ptr<ID3D11Buffer> vertices;
			winrt::com_ptr<ID3D11Buffer> indices;
			winrt::com_ptr<ID3D11Texture2D> texture;
			D3D11_TEXTURE2D_DESC textureDesc{};
			std::uint32_t vertexBytes = 0;
			std::uint32_t indexCount = 0;
			float alphaRef = 0.0f;
		};

		struct Entry
		{
			State state = State::kDone;
			Layout layout;
			Readback readback;
			Mesh mesh;
		};

		// The source as the engine stores it.
		struct Job
		{
			RE::BSGraphics::VertexBuffer* source = nullptr;
			Layout layout;
			std::vector<std::byte> vertices;
			std::vector<std::uint16_t> indices;
			DirectX::ScratchImage texture;
			float alphaRef = 0.0f;
		};

		// Empty buffers mean the mesh stays whole.
		struct Result
		{
			RE::BSGraphics::VertexBuffer* source = nullptr;
			std::vector<std::byte> vertices;
			std::vector<std::uint16_t> indices;
		};

		[[nodiscard]] bool BeginRead(ID3D11DeviceContext* a_context, const Source& a_source, Entry& a_entry) const;
		// False while the GPU still copies.
		[[nodiscard]] bool FinishRead(ID3D11DeviceContext* a_context, RE::BSGraphics::VertexBuffer* a_key, Entry& a_entry);
		[[nodiscard]] static Result Build(const Job& a_job);

		winrt::com_ptr<ID3D11Device> _device;
		// Holds a reference to each key, so no address is ever reused.
		std::unordered_map<RE::BSGraphics::VertexBuffer*, Entry> _entries;
		Stats _stats;
		util::WorkerQueue<Job, Result> _worker;
	};
}
