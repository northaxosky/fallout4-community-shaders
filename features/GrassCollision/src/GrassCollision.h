#pragma once

#include "Feature.h"
#include "FeatureCategories.h"
#include "Render/ShaderInjectionTargets.h"
#include "ShaderDefines.h"
#include "Utils/CSBuffer.h"

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <vector>

#include <winrt/base.h>

struct ID3D11ComputeShader;
struct ID3D11DeviceContext;

namespace cs::features
{
	class GrassCollision : public ShaderFeature<grass_collision_shader::kShaderDefines>
	{
	public:
		struct alignas(16) BoundingBoxPacked
		{
			float2 MinExtent = { 0, 0 };
			float2 MaxExtent = { 0, 0 };
			std::uint32_t IndexStart = 0;
			std::uint32_t IndexEnd = 0;
			float2 pad0;
		};
		STATIC_ASSERT_ALIGNAS_16(BoundingBoxPacked);

		struct alignas(16) PerFrame
		{
			float2 PosOffset;              // cell origin in camera model space
			DirectX::XMUINT2 ArrayOrigin;  // xy: array origin (clipmap wrapping)

			DirectX::XMINT2 ValidMargin;
			float TimeDelta;
			std::uint32_t BoundingBoxCount;

			float CameraHeightDelta;
			float PressTime;  // seconds to ease into a contact, 0 snaps
			float2 pad0;
		};
		STATIC_ASSERT_ALIGNAS_16(PerFrame);

		static GrassCollision* GetSingleton();

		std::string_view GetName() const override { return "GrassCollision"; }
		std::string_view GetDisplayName() const override { return "Grass Collision"; }
		std::string GetCategory() const override { return FeatureCategories::kLandscapeAndTextures; }
		std::string GetFeatureSummary() const override
		{
			return "Enables dynamic grass interactions where grass bends and moves in response to actors walking through it, creating more immersive environmental reactions.";
		}

		void Load() override;
		void OnD3D11Ready(IDXGIAdapter* a_adapter, ID3D11Device* a_device) override;
		void Prepass() override;
		// A disabled stretch leaves a stale field, camera height and queue.
		void OnEnabledChanged(bool a_enabled) noexcept override
		{
			if (a_enabled)
				_queuedReset.store(true, std::memory_order_release);
		}
		void WriteSharedData(render::SharedFeatureDataCB&, render::FO4SharedDataCB& a_fo4) override;

		bool ProducesTelemetry() const override { return true; }
		void CollectTelemetry(telemetry::Sink& a_sink) const override;
		std::span<const FeatureDebugView> GetDebugViews() const noexcept override;

		// Binds the contact field at t100 and its constants at b11 for one stage.
		void BindContactField(ID3D11DeviceContext* a_context, engine::ShaderStage a_stage) const;

		// Main thread: gathers nearby actor spheres for the next field update.
		void QueueCollisions();

	private:
		bool ValidateInjectionPrerequisites(std::string& a_error) override;
		GrassCollision() = default;

		void UpdateCollisionTexture(ID3D11DeviceContext* a_context);
		FeatureDebugTexture GetFieldDebugTexture() const;

		struct CollisionQueue
		{
			std::vector<BoundingBoxPacked> boundingBoxes;
			std::vector<float4> collisions;
		};

		std::unique_ptr<buffer::ConstantBuffer> _perFrame;
		std::unique_ptr<buffer::StructuredBuffer> _collisionBoundingBoxes;
		std::unique_ptr<buffer::StructuredBuffer> _collisionInstances;
		std::unique_ptr<buffer::Texture2D> _collisionTexture;
		winrt::com_ptr<ID3D11ComputeShader> _collisionUpdateCS;
		std::atomic_bool _resourcesReady{ false };
		std::atomic_bool _queuedReset{ false };

		// Main thread writes, render thread takes; world-absolute centers.
		std::mutex _queueMutex;
		CollisionQueue _queued;
		// Render thread only.
		CollisionQueue _upload;
		std::uint32_t _lastFrame = UINT32_MAX;
		float2 _prevCellID{ 0.0f, 0.0f };
		std::optional<float> _prevEyeZ;

		std::atomic<std::uint32_t> _actors{ 0 };
		std::atomic<std::uint32_t> _spheres{ 0 };
		std::atomic<std::uint64_t> _updates{ 0 };
		bool _gatherHooked = false;
	};
}
