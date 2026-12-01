#pragma once

#include "Render/Occlusion/PrecipitationOcclusion.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <optional>
#include <vector>

struct ID3D11Buffer;
struct ID3D11DepthStencilView;

namespace RE
{
	class BSGeometry;
	class BSLightingShaderProperty;
}

namespace cs::engine
{
	// Opaque static occluders draw in a few batched calls.
	enum class BatchClass : std::uint8_t
	{
		kPlain,
		kMergeInstanced,
		kCount
	};

	// Why an accepted occluder stays on the engine path.
	enum class BatchFallback : std::uint8_t
	{
		kAlphaTest,
		kAlphaMask,
		kTreeAnim,
		// Any other technique bit the batch does not reproduce.
		kTechniqueOther,
		kVatsTarget,
		// Merge technique on a geometry that is not a merge-instanced shape.
		kMergeShape,
		// Plain or LOD technique on a geometry type the batch does not read.
		kGeometryType,
		kNoIndices,
		// Animated properties get no engine draw either.
		kAnimated,
		// The engine animates a node above it without a scene event.
		kMoving,
		kRendererData,
		kBufferNotReady,
		kStructuredNotReady,
		kHeapView,
		// The instance pool is full.
		kPoolFull,
		kCount
	};

	struct BatchStats
	{
		// Scene leaves the engine draws, by reason, as of the last sync.
		std::array<std::atomic<std::uint32_t>, static_cast<std::size_t>(BatchFallback::kCount)> fallback{};
		std::atomic<std::uint64_t> draws{ 0 };
		std::atomic<std::uint64_t> validations{ 0 };
		std::atomic<std::uint64_t> validationFailures{ 0 };
		// Last validation: differing texels and the largest D16 step difference.
		std::atomic<std::uint32_t> mismatchedTexels{ 0 };
		std::atomic<std::uint32_t> maxDelta{ 0 };
		std::atomic<std::uint32_t> poolRecords{ 0 };
	};

	[[nodiscard]] BatchStats& GetBatchStats() noexcept;

	// Mirrors OccluderBatchVS.hlsl Record.
	struct BatchRecord
	{
		float world[4][4];
		std::uint32_t vertexOffset;
		std::uint32_t indexOffset;
		std::uint32_t slotOffset;
		// Heap indices (vertex, index << 4, slot << 8) and the half-position bit 12.
		std::uint32_t heaps;
		std::uint32_t stride;
		std::uint32_t indexCount;
		std::uint32_t trianglesPerSlot;
		std::uint32_t instanceBase;
	};
	static_assert(sizeof(BatchRecord) == 96);

	// Whether an accepted occluder batches, and the record that draws it.
	struct BatchOutcome
	{
		// The reason it stays on the engine path; empty when it batches.
		std::optional<BatchFallback> fallback;
		BatchClass batchClass = BatchClass::kPlain;
		bool twoSided = false;
		BatchRecord record{};
		// Merge shapes: the engine's instance buffer, mirrored into the pool.
		ID3D11Buffer* instances = nullptr;
	};

	// Pure of capture state; a_technique is the stock occlusion technique.
	[[nodiscard]] BatchOutcome ClassifyBatchable(
		const RE::BSLightingShaderProperty& a_property,
		RE::BSGeometry& a_geometry,
		std::uint32_t a_technique);

	// Render thread: pins merge instances; the first pool record, or none.
	[[nodiscard]] std::optional<std::uint32_t> AcquireBatchInstances(ID3D11Buffer* a_source);
	void ReleaseBatchInstances(ID3D11Buffer* a_source);

	// Validation captures draw only the classes in a_mask, a bit per BatchClass.
	void BeginValidationCapture(std::uint32_t a_mask) noexcept;
	void EndValidationCapture() noexcept;
	[[nodiscard]] std::uint32_t BatchClassMask() noexcept;
	[[nodiscard]] bool ValidatingBatch() noexcept;

	// Device ready: the cull and draw resources; none on failure.
	void CreateOccluderBatchResources();
	[[nodiscard]] bool OccluderBatchReady() noexcept;

	// Draw groups: batch class by single or two sided.
	inline constexpr std::uint32_t kBatchGroupCount = static_cast<std::uint32_t>(BatchClass::kCount) * 2;
	// Triangles per instance; each chunk draws 64 triangles of one record.
	inline constexpr std::uint32_t kBatchChunkIndices = 192;

	[[nodiscard]] constexpr std::uint32_t BatchGroup(BatchClass a_class, bool a_twoSided) noexcept
	{
		return static_cast<std::uint32_t>(a_class) * 2 + (a_twoSided ? 1 : 0);
	}

	class OccluderRecordTable;
	struct OrthoFrustum;

	// After the engine pass: culls and draws a_records above a_bottom.
	void DrawOccluderBatch(
		ID3D11DepthStencilView* a_target,
		std::uint32_t a_extent,
		const OrthoFrustum& a_frustum,
		float a_bottom,
		OccluderRecordTable& a_records);

	// Records the last draw's cull kept, by class.
	struct BatchRecorded
	{
		std::uint32_t plain = 0;
		std::uint32_t mergeInstanced = 0;
	};
	// Blocks on the GPU; validation only.
	[[nodiscard]] BatchRecorded ReadBatchRecorded();

	// Validation: what a capture hands the engine to draw, every property type.
	void BeginReachedCapture();
	[[nodiscard]] std::vector<RE::NiPointer<RE::BSGeometry>> EndReachedCapture();
	void NoteReached(RE::BSGeometry& a_geometry);

	// Two scratch D16 maps for validation: the engine's draw and the batched draw.
	struct BatchValidationTargets
	{
		OcclusionCaptureTarget engine;
		OcclusionCaptureTarget batch;
	};

	[[nodiscard]] bool AcquireValidationTargets(BatchValidationTargets& a_targets);

	struct BatchValidationResult
	{
		bool ok = false;
		std::uint32_t mismatchedTexels = 0;
		std::uint32_t maxDelta = 0;
		// Texels where the batch is nearer than the engine, and the reverse.
		std::uint32_t batchNearer = 0;
		std::uint32_t engineNearer = 0;
		// Texel bounds of the mismatch: x0, y0, x1, y1.
		std::array<std::uint32_t, 4> bounds{};
	};

	// Blocks on the GPU; development only.
	[[nodiscard]] BatchValidationResult CompareValidationTargets(std::uint32_t a_extent);
}
