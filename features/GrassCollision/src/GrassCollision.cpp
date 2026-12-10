#include "GrassCollision.h"

#include <d3d11.h>

#include <algorithm>
#include <array>
#include <cfloat>
#include <cmath>

#include "Menu/SettingsEdit.h"
#include "Render/Annotation.h"
#include "Render/Engine.h"
#include "Render/EngineCallSite.h"
#include "Render/FeatureShaderBindings.h"
#include "Render/FrameBindings.h"
#include "Render/FrameBuffer.h"
#include "Render/FrameProfiler.h"
#include "Render/FrameState.h"
#include "Render/RendererContext.h"
#include "Render/SharedDataLayout.h"
#include "Render/SubstrateSlots.h"
#include "Telemetry/Telemetry.h"
#include "Utils/CSUtil.h"

namespace cs::features
{
	namespace
	{
		constexpr std::uint32_t MAX_BOUNDING_BOXES = 64;
		constexpr std::uint32_t MAX_COLLISIONS_PER_BOUNDING_BOX = 64;
		constexpr std::uint32_t MAX_COLLISIONS = MAX_BOUNDING_BOXES * MAX_COLLISIONS_PER_BOUNDING_BOX;
		constexpr float MAX_ACTOR_DISTANCE = 2048.0f;
		constexpr float MAX_ACTOR_SQ_DISTANCE = MAX_ACTOR_DISTANCE * MAX_ACTOR_DISTANCE;
		constexpr float MIN_COLLISION_RADIUS_DISTANCE_SCALE = 0.001f;
		constexpr std::uint32_t kTextureSize = 512;
		constexpr float kWorldSize = 4096.0f;

		struct GrassCollisionActorCandidate
		{
			RE::NiPointer<RE::Actor> actor;
			float sqDistance;
		};

		// FO4: hknp has no box or cylinder type; boxes are convex polytopes.
		float ExtractShapeBound(const RE::hknpShape& a_shape, const RE::hkAabb& a_aabb)
		{
			const float hx = 0.5f * (a_aabb.max.x - a_aabb.min.x) * RE::HK_TO_BS_SCALE;
			const float hy = 0.5f * (a_aabb.max.y - a_aabb.min.y) * RE::HK_TO_BS_SCALE;
			const float hz = 0.5f * (a_aabb.max.z - a_aabb.min.z) * RE::HK_TO_BS_SCALE;
			if (a_shape.GetType() == RE::hknpShapeType::Enum::kSphere)
				return hx;
			return std::max(hx, std::max(hy, hz));
		}

		bool GetBodyCenterOfMass(RE::bhkNPCollisionObject& a_object, RE::NiPoint3& a_center)
		{
			const auto* system = a_object.system.get();
			const auto* instance = system ? system->systemInstance.get() : nullptr;
			RE::hkRefPtr<RE::hknpWorld> world;
			if (instance)
				world = instance->m_world;
			auto* physicsWorld = fallout_cast<RE::hknpBSWorld*>(world.get());
			if (!physicsWorld)
				return false;

			RE::BSAutoReadLock guard{ physicsWorld->m_worldLock };
			const auto* body = a_object.GetBody();
			if (!body || !body->m_flags.any(RE::hknpCollisionFlags::kIsDynamic))
				return false;
			const auto& motions = physicsWorld->m_motionManager.m_motions;
			const auto motion = static_cast<std::int32_t>(body->m_motionId.m_value);
			if (motion <= 0 || motion >= motions.size())
				return false;
			const auto& center = motions[motion].m_centerOfMassAndMassFactor;
			a_center = RE::NiPoint3(center.x, center.y, center.z) * RE::HK_TO_BS_SCALE;
			return true;
		}

		bool GetShapeBound(RE::bhkNPCollisionObject* a_object, RE::NiPoint3& a_center, float& a_radius)
		{
			const auto* shape = a_object ? a_object->GetShape() : nullptr;
			// Upstream ignores list shapes; compound and mesh shapes are their hknp kin.
			if (!shape || shape->m_flags.any(RE::hknpShape::FlagsEnum::kIsCompositeShape, RE::hknpShape::FlagsEnum::kIsHeightFieldShape))
				return false;

			const RE::hkTransformf identity{
				RE::hkRotationf{ RE::hkVector4f{ 1.0f, 0.0f, 0.0f, 0.0f }, RE::hkVector4f{ 0.0f, 1.0f, 0.0f, 0.0f }, RE::hkVector4f{ 0.0f, 0.0f, 1.0f, 0.0f } },
				RE::hkVector4f{}
			};
			RE::hkAabb aabb{};
			shape->CalcAabb(identity, aabb);
			a_radius = ExtractShapeBound(*shape, aabb);

			if (GetBodyCenterOfMass(*a_object, a_center))
				return true;
			// FO4: a body outside the world places the local AABB centre by its node.
			const auto* node = a_object->sceneObject;
			if (!node)
				return false;
			const RE::NiPoint3 local{
				0.5f * (aabb.min.x + aabb.max.x) * RE::HK_TO_BS_SCALE,
				0.5f * (aabb.min.y + aabb.max.y) * RE::HK_TO_BS_SCALE,
				0.5f * (aabb.min.z + aabb.max.z) * RE::HK_TO_BS_SCALE
			};
			a_center = node->world * local;
			return true;
		}

		struct OnIdle_UpdateVegetationCollisions
		{
			static void thunk(RE::Main* a_main)
			{
				// The stock four-collider fill keeps running for the engine path.
				func(a_main);
				GrassCollision::GetSingleton()->QueueCollisions();
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};
	}

	GrassCollision* GrassCollision::GetSingleton()
	{
		static GrassCollision instance;
		return &instance;
	}

	void GrassCollision::Load()
	{
		constexpr cs::engine::CallSiteAnchor kGatherSite{
			.name = "Main::OnIdle -> OnIdle_UpdateVegetationCollisions",
			.function = RE::ID::Main::OnIdle,
			.offset = { 0x7DC, 0xDCC, 0xDD1 },
			.target = RE::ID::Main::OnIdle_UpdateVegetationCollisions
		};
		const auto site = cs::engine::ResolveCallSite(kGatherSite);
		if (!site) {
			FailLoad("Grass Collision gather hook unavailable: " + site.error());
			return;
		}
		if (!cs::engine::RegisterFeatureShaderBindings(*this)) {
			FailLoad("Grass Collision shader contribution registration failed.");
			return;
		}
		stl::write_thunk_call<OnIdle_UpdateVegetationCollisions>(*site);
		_gatherHooked = true;
	}

	void GrassCollision::OnD3D11Ready(IDXGIAdapter*, ID3D11Device* a_device)
	{
		if (!a_device)
			return;
		_perFrame = std::make_unique<buffer::ConstantBuffer>(buffer::ConstantBufferDesc<PerFrame>());
		_perFrame->SetName("GrassCollision::PerFrame");

		const D3D11_TEXTURE2D_DESC texDesc{
			.Width = kTextureSize,
			.Height = kTextureSize,
			.MipLevels = 1,
			.ArraySize = 1,
			.Format = DXGI_FORMAT_R16G16B16A16_FLOAT,
			.SampleDesc = { .Count = 1 },
			.Usage = D3D11_USAGE_DEFAULT,
			.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS
		};
		const D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc{
			.Format = texDesc.Format,
			.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D,
			.Texture2D = { .MostDetailedMip = 0, .MipLevels = 1 }
		};
		const D3D11_UNORDERED_ACCESS_VIEW_DESC uavDesc{
			.Format = texDesc.Format,
			.ViewDimension = D3D11_UAV_DIMENSION_TEXTURE2D,
			.Texture2D = { .MipSlice = 0 }
		};
		_collisionTexture = std::make_unique<buffer::Texture2D>(texDesc);
		_collisionTexture->CreateSRV(srvDesc);
		_collisionTexture->CreateUAV(uavDesc);
		_collisionTexture->SetName("GrassCollision::Collision", "GrassCollision::Collision.SRV", "GrassCollision::Collision.UAV");

		_collisionBoundingBoxes = std::make_unique<buffer::StructuredBuffer>(
			buffer::StructuredBufferDesc<BoundingBoxPacked>(MAX_BOUNDING_BOXES, false, true), MAX_BOUNDING_BOXES);
		_collisionBoundingBoxes->CreateSRV();
		_collisionBoundingBoxes->SetName("GrassCollision::BoundingBoxes");

		_collisionInstances = std::make_unique<buffer::StructuredBuffer>(
			buffer::StructuredBufferDesc<float4>(MAX_COLLISIONS, false, true), MAX_COLLISIONS);
		_collisionInstances->CreateSRV();
		_collisionInstances->SetName("GrassCollision::Instances");

		_collisionUpdateCS = util::RequireComputeShader("GrassCollision/CollisionUpdate.CS", L"Data\\Shaders\\GrassCollision\\CollisionUpdateCS.hlsl");
		_resourcesReady.store(true, std::memory_order_release);
	}

	bool GrassCollision::ValidateInjectionPrerequisites(std::string& a_error)
	{
		if (!_resourcesReady.load(std::memory_order_acquire)) {
			a_error = "the contact field resources are unavailable";
			return false;
		}
		return RequireSharedData(a_error, "b7 carries no grass collision switch");
	}

	void GrassCollision::WriteSharedData(render::SharedFeatureDataCB&, render::FO4SharedDataCB& a_fo4)
	{
		if (_injectionsOperational.load(std::memory_order_acquire) && _settings.EnableGrassCollision)
			a_fo4.EnabledGrassCollision = 1u;
	}

	void GrassCollision::QueueCollisions()
	{
		if (!_settings.EnableGrassCollision || !IsEnabled() || !_injectionsOperational.load(std::memory_order_acquire))
			return;

		const auto* camera = RE::Main::WorldRootCamera();
		if (!camera)
			return;
		// FO4: the world root camera stands in for Util::GetEyePosition.
		const RE::NiPoint3 cameraPosition = camera->world.translate;

		std::vector<GrassCollisionActorCandidate> actorCandidates{};
		auto addActorCandidate = [&](RE::NiPointer<RE::Actor> a_actor) {
			if (a_actor && a_actor->Is3DLoaded()) {
				const float sqDistance = cameraPosition.GetSquaredDistance(a_actor->GetPosition());
				if (sqDistance <= MAX_ACTOR_SQ_DISTANCE)
					actorCandidates.push_back({ std::move(a_actor), sqDistance });
			}
		};

		if (const auto processLists = RE::ProcessLists::GetSingleton(); processLists) {
			for (auto& actorHandle : processLists->highActorHandles) {
				addActorCandidate(actorHandle.get());
			}
		}

		if (auto player = RE::PlayerCharacter::GetSingleton()) {
			addActorCandidate(RE::NiPointer<RE::Actor>{ player });
		}

		std::sort(actorCandidates.begin(), actorCandidates.end(), [](const GrassCollisionActorCandidate& a, const GrassCollisionActorCandidate& b) {
			return a.sqDistance < b.sqDistance;
		});

		CollisionQueue queue;
		auto& boundingBoxData = queue.boundingBoxes;
		boundingBoxData.reserve(MAX_BOUNDING_BOXES);

		auto& collisionsData = queue.collisions;
		collisionsData.reserve(MAX_COLLISIONS);

		std::uint32_t collisionIndexExtent = 0;

		for (const auto& actorCandidate : actorCandidates) {
			const auto& actor = actorCandidate.actor;
			if (actor && actor->Is3DLoaded()) {
				const RE::NiPointer<RE::NiAVObject> root{ actor->Get3D(false) };
				if (!root)
					continue;

				float distance = std::sqrt(actorCandidate.sqDistance);

				std::vector<float4> collisionShapes{};

				RE::BSVisit::TraverseScenegraphCollision(root.get(), [&](RE::bhkNPCollisionObject* a_object) {
					RE::NiPoint3 centerPos;
					float radius;
					if (GetShapeBound(a_object, centerPos, radius)) {
						if (radius < distance * MIN_COLLISION_RADIUS_DISTANCE_SCALE)
							return RE::BSVisitControl::kContinue;

						// FO4: kept world-absolute; the render thread subtracts its camera.
						collisionShapes.push_back({ centerPos.x, centerPos.y, centerPos.z, radius });
					}
					return RE::BSVisitControl::kContinue;
				});

				std::sort(collisionShapes.begin(), collisionShapes.end(), [](const float4& a, const float4& b) {
					return a.w > b.w;
				});

				BoundingBoxPacked boundingBox;
				boundingBox.MinExtent = { FLT_MAX, FLT_MAX };
				boundingBox.MaxExtent = { -FLT_MAX, -FLT_MAX };

				boundingBox.IndexStart = collisionIndexExtent;
				boundingBox.IndexEnd = collisionIndexExtent;

				std::uint32_t boundingBoxCollisions = 0;

				for (const auto& data : collisionShapes) {
					collisionsData.push_back(data);

					float2 pointMin(data.x - data.w, data.y - data.w);
					float2 pointMax(data.x + data.w, data.y + data.w);

					boundingBox.MinExtent.x = std::min(boundingBox.MinExtent.x, pointMin.x);
					boundingBox.MinExtent.y = std::min(boundingBox.MinExtent.y, pointMin.y);

					boundingBox.MaxExtent.x = std::max(boundingBox.MaxExtent.x, pointMax.x);
					boundingBox.MaxExtent.y = std::max(boundingBox.MaxExtent.y, pointMax.y);

					boundingBox.IndexEnd++;

					boundingBoxCollisions++;

					if (boundingBoxCollisions == MAX_COLLISIONS_PER_BOUNDING_BOX)
						break;
				}

				if (boundingBox.IndexStart != boundingBox.IndexEnd) {
					boundingBoxData.push_back(boundingBox);
					collisionIndexExtent = boundingBox.IndexEnd;
					if (boundingBoxData.size() == MAX_BOUNDING_BOXES)
						break;
				}
			}
		}

		_actors.store(static_cast<std::uint32_t>(boundingBoxData.size()), std::memory_order_relaxed);
		_spheres.store(static_cast<std::uint32_t>(collisionsData.size()), std::memory_order_relaxed);
		std::scoped_lock lock(_queueMutex);
		_queued = std::move(queue);
	}

	void GrassCollision::Prepass()
	{
		if (!IsEnabled() || !_resourcesReady.load(std::memory_order_acquire) || !_injectionsOperational.load(std::memory_order_acquire))
			return;
		auto* context = engine::GetImmediateContext();
		const auto frame = engine::GetFrameCount();
		const auto record = engine::GetCapturedWorldCameraRecord(frame);
		if (!context || !record)
			return;

		if (frame != _lastFrame) {
			_lastFrame = frame;
			{
				std::scoped_lock lock(_queueMutex);
				std::swap(_upload, _queued);
				_queued.boundingBoxes.clear();
				_queued.collisions.clear();
			}

			PerFrame perFrameData{};

			perFrameData.BoundingBoxCount = 0;

			// FO4: the field origin is PosAdjust, the offset DFPrepass subtracts.
			const auto& eyePosNI = record->PosAdjust;
			if (!_prevEyeZ)
				_prevEyeZ = eyePosNI.z;

			auto eyePos = float2{ eyePosNI.x, eyePosNI.y };

			float cellSize = kWorldSize / kTextureSize;

			auto cellID = eyePos / cellSize;
			cellID = { std::round(cellID.x), std::round(cellID.y) };
			auto cellOrigin = cellID * cellSize;

			float2 cellIDDiff = _prevCellID - cellID;
			_prevCellID = cellID;

			perFrameData.PosOffset = cellOrigin - eyePos;

			perFrameData.ArrayOrigin = {
				((int)cellID.x - kTextureSize / 2) % kTextureSize,
				((int)cellID.y - kTextureSize / 2) % kTextureSize
			};

			perFrameData.ValidMargin = { (int)cellIDDiff.x, (int)cellIDDiff.y };

			const auto* timer = RE::BSTimer::GetSingleton();
			perFrameData.TimeDelta = (timer ? timer->delta : 0.0f) * !render::GetFrameState().paused;

			perFrameData.CameraHeightDelta = *_prevEyeZ - eyePosNI.z;

			perFrameData.BoundingBoxCount = std::min((std::uint32_t)_upload.boundingBoxes.size(), MAX_BOUNDING_BOXES);

			// FO4: the gather ran a frame earlier; centres become camera-relative here.
			for (auto& collision : _upload.collisions) {
				collision.x -= eyePosNI.x;
				collision.y -= eyePosNI.y;
				collision.z -= eyePosNI.z;
			}
			for (auto& boundingBox : _upload.boundingBoxes) {
				boundingBox.MinExtent -= eyePos;
				boundingBox.MaxExtent -= eyePos;
			}

			if (!_upload.collisions.empty())
				_collisionInstances->Update(_upload.collisions.data(), sizeof(float4) * _upload.collisions.size());

			if (perFrameData.BoundingBoxCount > 0)
				_collisionBoundingBoxes->Update(_upload.boundingBoxes.data(), sizeof(BoundingBoxPacked) * perFrameData.BoundingBoxCount);

			_upload.boundingBoxes.clear();
			_upload.collisions.clear();

			_perFrame->Update(perFrameData);

			UpdateCollisionTexture(context);

			_prevEyeZ = eyePosNI.z;
			_updates.fetch_add(1, std::memory_order_relaxed);
		}

		BindContactField(context, engine::ShaderStage::kVertex);
	}

	void GrassCollision::UpdateCollisionTexture(ID3D11DeviceContext* a_context)
	{
		if (!_settings.EnableGrassCollision) {
			float clearColor[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
			render::annotation::ScopedEvent event("GrassCollision::Clear");
			a_context->ClearUnorderedAccessViewFloat(_collisionTexture->uav.get(), clearColor);
			return;
		}

		engine::ComputeOMScope scope(a_context, 2, 0, 1, 1);
		ID3D11Buffer* buffers[1] = { _perFrame->CB() };
		a_context->CSSetConstantBuffers(0, 1, buffers);

		ID3D11ShaderResourceView* srvs[] = {
			_collisionBoundingBoxes->SRV(),
			_collisionInstances->SRV(),
		};
		a_context->CSSetShaderResources(0, static_cast<UINT>(std::size(srvs)), srvs);

		ID3D11UnorderedAccessView* uavs[] = { _collisionTexture->uav.get() };
		a_context->CSSetUnorderedAccessViews(0, static_cast<UINT>(std::size(uavs)), uavs, nullptr);

		a_context->CSSetShader(_collisionUpdateCS.get(), nullptr, 0);
		render::annotation::ScopedEvent event("GrassCollision::CollisionUpdate");
		a_context->Dispatch(kTextureSize / 8, kTextureSize / 8, 1);
	}

	void GrassCollision::BindContactField(ID3D11DeviceContext* a_context, engine::ShaderStage a_stage) const
	{
		if (!a_context || !_resourcesReady.load(std::memory_order_acquire))
			return;
		ID3D11Buffer* const buffer = _perFrame->CB();
		engine::BindFrameConstantBuffers(a_context, a_stage, render::kGrassCollisionConstantsSlot, 1, &buffer);
		ID3D11ShaderResourceView* const srv = _collisionTexture->srv.get();
		engine::BindFrameShaderResources(a_context, a_stage, render::kGrassCollisionFieldSlot, 1, &srv);
	}

	std::span<const FeatureDebugView> GrassCollision::GetDebugViews() const noexcept
	{
		static constexpr std::array views{
			FeatureDebugView{
				.id = "contact_field",
				.label = "Contact field",
				.kind = FeatureDebugViewKind::kTexturePreview,
				.textureProvider = [](const Feature& a_feature) {
					return static_cast<const GrassCollision&>(a_feature).GetFieldDebugTexture();
				} }
		};
		return views;
	}

	FeatureDebugTexture GrassCollision::GetFieldDebugTexture() const
	{
		FeatureDebugTexture texture{ .unavailableText = "Contact field not allocated." };
		if (!GetDebugView() || !_resourcesReady.load(std::memory_order_acquire))
			return texture;
		texture.texture = _collisionTexture->srv.get();
		texture.width = kTextureSize;
		texture.height = kTextureSize;
		return texture;
	}

	void GrassCollision::CollectTelemetry(telemetry::Sink& a_sink) const
	{
		a_sink.Field("gather_hook", _gatherHooked)
			.Field("resources_ready", _resourcesReady.load(std::memory_order_relaxed))
			.Field("operational", _injectionsOperational.load(std::memory_order_relaxed))
			.Field("actors", static_cast<std::int64_t>(_actors.load(std::memory_order_relaxed)))
			.Field("spheres", static_cast<std::int64_t>(_spheres.load(std::memory_order_relaxed)))
			.Field("updates", _updates.load(std::memory_order_relaxed));
		render::profiling::CollectPassTimings(a_sink, *this);
	}

	void GrassCollision::DrawSettings()
	{
		settings::SettingsEdit edit{ *this };
		const auto field = edit.Bind(_live);
		field(&Settings::EnableGrassCollision);
	}

	namespace
	{
		cs::AutoRegister<GrassCollision> _autoRegister;
	}
}
