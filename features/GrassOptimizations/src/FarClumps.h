#pragma once

#include "RE/B/BGSGrassManager.h"
#include "RE/B/BSGraphics.h"
#include "RE/B/BSMultiStreamInstanceTriShape.h"
#include "RE/N/NiNode.h"
#include "RE/N/NiPointer.h"
#include "RE/N/NiTexture.h"
#include "Utils/WorkerQueue.h"

#include <DirectXCollision.h>
#include <DirectXTex.h>
#include <d3d11.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <variant>
#include <vector>

#include <winrt/base.h>

namespace cs::features::grass_optimizations
{
	class FarGrass;

	// The far clump for each grass mesh. Render thread only.
	class FarClumps
	{
	public:
		// How the grass draw samples its texture.
		struct Sampling
		{
			// 0 without an alpha test.
			float alphaRef = 0.0f;
			bool wrap = true;
		};

		struct Source
		{
			const RE::BSMultiStreamInstanceTriShape& shape;
			const RE::BSGraphics::TriShape& mesh;
			RE::BSGraphics::VertexDesc vertexDesc;
			std::uint32_t vertices;
			std::uint32_t triangles;
			const RE::NiTexture& diffuse;
			Sampling sampling;
		};

		struct Mesh
		{
			winrt::com_ptr<ID3D11Buffer> vertices;
			winrt::com_ptr<ID3D11Buffer> indices;
			std::uint32_t vertexOffset = 0;
			std::uint32_t indexOffset = 0;
			std::uint32_t indexCount = 0;
			std::uint64_t vertexDesc = 0;
			DirectX::BoundingSphere bound;
		};

		// Written on the render thread, read by telemetry.
		struct Stats
		{
			std::atomic<std::uint32_t> pending{ 0 };
			std::atomic<std::uint32_t> simplified{ 0 };
			std::atomic<std::uint32_t> handMade{ 0 };
			// Meshes without a simpler version.
			std::atomic<std::uint32_t> whole{ 0 };
		};

		void Create(ID3D11Device* a_device);
		// Waits for the clump being built, then drops them all.
		void Stop() noexcept;

		// Once a frame, before any Find: takes in finished work.
		void Update(ID3D11DeviceContext* a_context, RE::BGSGrassManager& a_manager, const FarGrass& a_farGrass);
		// Null until the clump is ready, and where the mesh stays whole.
		[[nodiscard]] const Mesh* Find(ID3D11DeviceContext* a_context, const Source& a_source);

		[[nodiscard]] const Stats& GetStats() const noexcept { return _stats; }

	private:
		enum class State : std::uint8_t
		{
			kNew,        // its grass form is not known yet
			kLoading,    // the worker looks for a hand-made model
			kUploading,  // the engine uploads that model
			kNoModel,    // the next Find starts a generated clump
			kReading,    // the GPU copies the source
			kBuilding,   // the worker has it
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
			Sampling sampling;
		};

		// The shape points into the root.
		struct Model
		{
			RE::NiPointer<RE::NiNode> root;
			const RE::BSTriShape* shape = nullptr;
		};

		struct Entry
		{
			State state = State::kNew;
			// Only compared, never read.
			const RE::BSMultiStreamInstanceTriShape* shape = nullptr;
			const RE::NiTexture* diffuse = nullptr;
			RE::BSGraphics::VertexDesc vertexDesc{};
			Model model;
			Layout layout;
			Readback readback;
			Mesh mesh;
		};

		struct ModelJob
		{
			RE::BSGraphics::VertexBuffer* source = nullptr;
			// File name of the grass model, without its extension.
			std::string name;
			RE::BSGraphics::VertexDesc vertexDesc{};
			// Only compared, never read.
			const RE::NiTexture* diffuse = nullptr;
		};

		// The source as the engine stores it.
		struct ClumpJob
		{
			RE::BSGraphics::VertexBuffer* source = nullptr;
			Layout layout;
			std::vector<std::byte> vertices;
			std::vector<std::uint16_t> indices;
			DirectX::ScratchImage texture;
			Sampling sampling;
		};

		using Job = std::variant<ModelJob, ClumpJob>;

		// Empty where a model job found none, or the mesh stays whole.
		struct Result
		{
			RE::BSGraphics::VertexBuffer* source = nullptr;
			Model model;
			std::vector<std::byte> vertices;
			std::vector<std::uint16_t> indices;
			DirectX::BoundingSphere bound;
		};

		void TakeResults();
		// Sends the new meshes' model names to the worker.
		void RequestModels(RE::BGSGrassManager& a_manager, const FarGrass& a_farGrass);
		static void FinishUpload(Entry& a_entry);
		[[nodiscard]] bool BeginRead(ID3D11DeviceContext* a_context, const Source& a_source, Entry& a_entry) const;
		// False while the GPU still copies.
		[[nodiscard]] bool FinishRead(ID3D11DeviceContext* a_context, RE::BSGraphics::VertexBuffer* a_key, Entry& a_entry);
		[[nodiscard]] static Result Run(const ModelJob& a_job);
		[[nodiscard]] static Result Run(const ClumpJob& a_job);

		winrt::com_ptr<ID3D11Device> _device;
		// Holds a reference to each key, so no address is ever reused.
		std::unordered_map<RE::BSGraphics::VertexBuffer*, Entry> _entries;
		Stats _stats;
		util::WorkerQueue<Job, Result> _worker;
	};
}
