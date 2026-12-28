#pragma once

#include "Render/Occlusion/OrthoFrustum.h"
#include "Render/Occlusion/PrecipitationOcclusion.h"

#include <DirectXMath.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

struct ID3D11Buffer;
struct ID3D11DepthStencilView;
struct ID3D11PixelShader;
struct ID3D11RasterizerState;
struct ID3D11RenderTargetView;
struct ID3D11ShaderResourceView;

namespace RE
{
	class BSGeometry;
	class BSLightingShaderProperty;
}

namespace cs::engine
{
	// Static occluders draw in a few batched calls; alpha-tested ones per texture.
	enum class BatchClass : std::uint8_t
	{
		kPlain,
		kMergeInstanced,
		// Loaded-cell terrain on the plain vertex path.
		kLandscape,
		// Alpha-tested, plain or merge-instanced; every opaque class precedes it.
		kAlpha,
		kCount
	};

	[[nodiscard]] constexpr std::uint32_t BatchClassBit(BatchClass a_class) noexcept
	{
		return 1u << static_cast<std::uint32_t>(a_class);
	}
	inline constexpr std::uint32_t kAllBatchClasses = BatchClassBit(BatchClass::kCount) - 1;

	// Why an accepted occluder stays on the engine path.
	enum class BatchFallback : std::uint8_t
	{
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
		// Alpha test: the diffuse texture has no view yet.
		kTextureNotReady,
		// Alpha test: the material's two UV transforms differ, so it animates.
		kUvAnimated,
		// Alpha test: no texture coordinates to sample with.
		kNoTexCoord,
		kHeapView,
		// The instance pool or the alpha group ids are full.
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
		// Alpha texture groups with records, and those the last capture drew.
		std::atomic<std::uint32_t> alphaGroups{ 0 };
		std::atomic<std::uint32_t> alphaGroupsDrawn{ 0 };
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

		[[nodiscard]] bool operator==(const BatchRecord&) const noexcept = default;
	};
	static_assert(sizeof(BatchRecord) == 96);

	// Mirrors OccluderBatchVS.hlsl AlphaRecord: the Utility alpha-test inputs.
	struct BatchAlphaRecord
	{
		// The material UV transform as TexCoordOffset: offset xy, scale zw.
		float uvTransform[4];
		float alphaRef;
		// Bit 0: vertex-colour alpha joins the test.
		std::uint32_t flags;
		// Byte offsets of the UV and colour attributes in a vertex.
		std::uint32_t uvOffset;
		std::uint32_t colorOffset;

		[[nodiscard]] bool operator==(const BatchAlphaRecord&) const noexcept = default;
	};
	static_assert(sizeof(BatchAlphaRecord) == 32);

	inline constexpr std::uint32_t kAlphaVertexColor = 1;

	// What one alpha draw shares: texture, address mode, sidedness, vertex path.
	struct BatchAlphaKey
	{
		// The material's diffuse texture; its view and MinLOD are read at draw time.
		const RE::BSGraphics::Texture* texture = nullptr;
		RE::BSGraphics::TextureAddressMode address = RE::BSGraphics::TextureAddressMode::kWrap_S_Wrap_T;
		bool twoSided = false;
		bool merge = false;

		[[nodiscard]] bool operator==(const BatchAlphaKey&) const noexcept = default;
	};

	struct BatchAlphaState
	{
		BatchAlphaKey key;
		BatchAlphaRecord record{};

		[[nodiscard]] bool operator==(const BatchAlphaState&) const noexcept = default;
	};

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
		// Alpha-tested records only.
		std::optional<BatchAlphaState> alpha;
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

	// Device ready: the shared cull and draw resources, created once.
	void CreateOccluderBatchResources();
	[[nodiscard]] bool OccluderBatchReady() noexcept;

	// Opaque draw groups: each class, single or two sided; alpha follows.
	inline constexpr std::uint32_t kOpaqueGroupCount = static_cast<std::uint32_t>(BatchClass::kAlpha) * 2;
	// Groups the cull's packed entry can name.
	inline constexpr std::uint32_t kMaxBatchGroups = 1u << 12;
	// Triangles per instance; each chunk draws 64 triangles of one record.
	inline constexpr std::uint32_t kBatchChunkIndices = 192;

	[[nodiscard]] constexpr std::uint32_t OpaqueGroup(BatchClass a_class, bool a_twoSided) noexcept
	{
		return static_cast<std::uint32_t>(a_class) * 2 + (a_twoSided ? 1 : 0);
	}

	struct BatchAlphaGroup
	{
		std::uint32_t id = 0;
		BatchAlphaKey key;
		// Encloses every record the group held since it last emptied.
		RE::NiBound bound{};
	};

	// A draw's own camera: clip = viewProj * (world - posAdjust), column vectors.
	struct OccluderCamera
	{
		DirectX::XMFLOAT4X4 viewProj{};
		DirectX::XMFLOAT3 posAdjust{};
	};

	// One draw of the held records; the caller clears the targets.
	struct OccluderDraw
	{
		OrthoFrustum frustum;
		// Empty reads the engine's bound per-frame camera, set during a capture.
		std::optional<OccluderCamera> camera;
		// The radius and grid cuts of this draw.
		OccluderPolicy policy;
		// A bit per BatchClass.
		std::uint32_t classes = kAllBatchClasses;
		ID3D11DepthStencilView* depth = nullptr;
		// The square viewport's side.
		std::uint32_t extent = kOcclusionMapSize;
		ID3D11RenderTargetView* color = nullptr;
		// Opaque classes only; alpha-tested records keep their own shader.
		ID3D11PixelShader* pixelShader = nullptr;
		// Two-sided records; null uses pixelShader.
		ID3D11PixelShader* twoSidedPixelShader = nullptr;
		// Bound from t0; the draw replaces the caller's context state.
		std::span<ID3D11ShaderResourceView* const> pixelViews;
		// Null culls by each record's two-sided flag.
		ID3D11RasterizerState* rasterizer = nullptr;
	};

	class OccluderRecordTable;

	// Render thread: culls a_records on the GPU and draws the survivors.
	void DrawOccluderBatch(
		const OccluderDraw& a_draw,
		OccluderRecordTable& a_records,
		std::span<const BatchAlphaGroup> a_alphaGroups);

	// Records the last draw's cull kept, by class.
	struct BatchRecorded
	{
		std::uint32_t plain = 0;
		std::uint32_t mergeInstanced = 0;
		std::uint32_t landscape = 0;
		std::uint32_t alpha = 0;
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
