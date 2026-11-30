#pragma once

#include "Render/Occlusion/PrecipitationOcclusion.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <optional>

struct ID3D11Buffer;
struct ID3D11DepthStencilView;

namespace RE
{
	class BSGeometry;
	class BSLightingShaderProperty;
}

namespace cs::engine
{
	// Opaque static occluders are drawn in a few batched calls.
	enum class BatchClass : std::uint8_t
	{
		kPlain,
		kMergeInstanced,
		kCount
	};

	// Why an accepted occluder stays on the engine path.
	enum class BatchFallback : std::uint8_t
	{
		// The technique-level reasons are contiguous; see TechniqueFallbacks.
		kAlphaTest,
		kAlphaMask,
		kTreeAnim,
		// Any other technique bit the batch does not reproduce.
		kTechniqueOther,
		kVatsTarget,
		// Validation bisecting disabled this batch class.
		kClassDisabled,
		// Merge technique on a geometry that is not a merge-instanced shape.
		kMergeShape,
		// Plain or LOD technique on a geometry type the batch does not read.
		kGeometryType,
		kNoIndices,
		// Animated properties get no engine draw either.
		kAnimated,
		kRendererData,
		kBufferNotReady,
		kStructuredNotReady,
		kHeapView,
		kPoolFull,
		kArenaFull,
		kCount
	};

	struct BatchStats
	{
		std::array<std::atomic<std::uint64_t>, static_cast<std::size_t>(BatchClass::kCount)> batched{};
		std::array<std::atomic<std::uint64_t>, static_cast<std::size_t>(BatchFallback::kCount)> fallback{};
		std::atomic<std::uint64_t> draws{ 0 };
		std::atomic<std::uint64_t> validations{ 0 };
		std::atomic<std::uint64_t> validationFailures{ 0 };
		// Last validation: differing texels and the largest D16 step difference.
		std::atomic<std::uint32_t> mismatchedTexels{ 0 };
		std::atomic<std::uint32_t> maxDelta{ 0 };
		std::atomic<std::uint32_t> poolRecords{ 0 };
	};

	[[nodiscard]] BatchStats& GetBatchStats() noexcept;

	// Sum of the technique-level reasons: what the single technique counter was.
	[[nodiscard]] inline std::uint64_t TechniqueFallbacks(const BatchStats& a_stats) noexcept
	{
		std::uint64_t total = 0;
		for (auto reason = static_cast<std::size_t>(BatchFallback::kAlphaTest);
			reason <= static_cast<std::size_t>(BatchFallback::kNoIndices); ++reason)
			total += a_stats.fallback[reason].load(std::memory_order_relaxed);
		return total;
	}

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

	// Pure of capture state; any thread. a_technique is the stock occlusion technique.
	[[nodiscard]] BatchOutcome ClassifyBatchable(
		const RE::BSLightingShaderProperty& a_property,
		RE::BSGeometry& a_geometry,
		std::uint32_t a_technique);

	enum class BatchDecision : std::uint8_t
	{
		// Build the engine pass as usual.
		kStock,
		// Recorded for the batch; the thunk returns no pass.
		kRecorded
	};

	// Slot-44 thunk, any thread: records a batchable outcome for the capture's draw.
	[[nodiscard]] BatchDecision RecordOccluder(OccluderBatchMode a_mode, BatchOutcome& a_outcome);

	// Validation captures batch only the classes in a_mask, a bit per BatchClass.
	void BeginValidationCapture(std::uint32_t a_mask) noexcept;
	void EndValidationCapture() noexcept;

	// Render thread, before a capture: false if this runtime cannot batch.
	[[nodiscard]] bool PrepareOccluderBatch();

	// Render thread, after the engine's pass, while the camera is still bound.
	void DrawOccluderBatch(ID3D11DepthStencilView* a_target, std::uint32_t a_extent);

	// Records of the last capture by class, for validation logs.
	struct BatchRecorded
	{
		std::uint32_t plain = 0;
		std::uint32_t mergeInstanced = 0;
	};
	[[nodiscard]] BatchRecorded GetBatchRecorded() noexcept;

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
