#include "Render/Occlusion/OccluderScene.h"

#include "Log.h"
#include "Render/FrameProfiler.h"
#include "Render/Occlusion/OccluderBatch.h"
#include "Render/Occlusion/OccluderClassify.h"
#include "Render/Occlusion/OccluderRecordTable.h"
#include "Render/Occlusion/OccluderWalk.h"

#include <algorithm>
#include <array>
#include <cfloat>
#include <functional>
#include <mutex>
#include <optional>
#include <span>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cs::engine
{
	namespace
	{
		auto* L = cs::log::Get("cs.feature.skylighting.scene");

		constexpr std::size_t kQueueLimit = 1u << 20;
		constexpr std::size_t kMismatchLog = 8;
		constexpr std::uint32_t kNoSlot = ~0u;
		constexpr std::uint32_t kUnlisted = ~0u;
		constexpr std::uint64_t kNeverSynced = ~0ull;

		struct OccluderSceneStats
		{
			// Queue overflows, each answered by a rebuild.
			std::atomic<std::uint64_t> overflows{ 0 };
			// As of the last sync.
			std::atomic<std::uint32_t> leaves{ 0 };
			std::atomic<std::uint32_t> records{ 0 };
			std::atomic<std::uint32_t> fallback{ 0 };
			std::atomic<std::uint32_t> engineOnly{ 0 };
			std::atomic<std::uint32_t> pending{ 0 };
			std::atomic<std::uint32_t> refs{ 0 };
			std::atomic<std::uint32_t> cells{ 0 };
			// Releases the engine garbage could not take yet; retried each sync.
			std::atomic<std::uint32_t> releaseRetries{ 0 };
			// Last set check; see CheckOccluderScene.
			std::atomic<std::uint32_t> setExtra{ 0 };
			std::atomic<std::uint32_t> setMissing{ 0 };
			std::atomic<std::uint32_t> setExtraTransient{ 0 };
			std::atomic<std::uint32_t> setMissingTransient{ 0 };
			std::atomic<std::uint32_t> setFedMissing{ 0 };
			// Reached geometry outside every held cell: the stock feed's.
			std::atomic<std::uint32_t> setOutside{ 0 };
		};
		OccluderSceneStats g_stats;
		std::atomic<bool> g_hooked{ false };
		std::atomic<bool> g_sinked{ false };
		// Events queue only while the scene runs; a sync turns it on.
		std::atomic<bool> g_enabled{ false };
		// Starts set: the first sync walks whatever attached before it.
		std::atomic<bool> g_rebuild{ true };
		// Render thread: what each consumer asks for; empty while it is out.
		std::array<std::optional<OccluderPolicy>, static_cast<std::size_t>(OccluderConsumer::kCount)> g_requests;

		enum class Event : std::uint8_t
		{
			// CellAttachDetachEvent: PostAttach walks the cell, PreDetach drops it.
			kCell,
			// A reference 3D was parented, unparented or cleared.
			kRef,
			// SetLocationOnReference or SetAngleOnReference.
			kMove
		};

		struct QueuedEvent
		{
			Event event = Event::kCell;
			bool attach = false;
			RE::TESFormID form = 0;
			std::uint64_t frame = 0;
		};

		std::mutex g_queueMutex;
		std::vector<QueuedEvent> g_queue;

		// Sinks run on worker and main threads; they only queue.
		void Enqueue(Event a_event, bool a_attach, RE::TESFormID a_form)
		{
			if (!a_form || !g_enabled.load(std::memory_order_relaxed))
				return;
			const std::scoped_lock lock{ g_queueMutex };
			if (g_queue.size() >= kQueueLimit) {
				// A rebuild covers every queued change.
				g_queue.clear();
				g_rebuild.store(true, std::memory_order_relaxed);
				g_stats.overflows.fetch_add(1, std::memory_order_relaxed);
				return;
			}
			g_queue.push_back({ a_event, a_attach, a_form, cs::render::profiling::FrameSequence() });
		}

		// The classifier would reject every leaf; skip the walk.
		void EnqueueRef(Event a_event, bool a_attach, const RE::TESObjectREFR* a_ref)
		{
			if (a_ref && !NeverOccludes(*a_ref))
				Enqueue(a_event, a_attach, a_ref->GetFormID());
		}

		class CellSink final : public RE::BSTEventSink<RE::CellAttachDetachEvent>
		{
		public:
			RE::BSEventNotifyControl ProcessEvent(const RE::CellAttachDetachEvent& a_event, RE::BSTEventSource<RE::CellAttachDetachEvent>*) override
			{
				using Type = RE::CellAttachDetachEvent::EVENT_TYPE;
				const auto form = a_event.cell ? a_event.cell->GetFormID() : 0;
				const auto type = a_event.type.get();
				// Precombined art has no reference events; the cell walk covers it.
				if (type == Type::kPostAttach || type == Type::kPreDetach)
					Enqueue(Event::kCell, type == Type::kPostAttach, form);
				return RE::BSEventNotifyControl::kContinue;
			}
		};

		// Only a clear matters; a set 3D is not parented yet.
		struct Set3DVerySimple_Hook
		{
			static void thunk(RE::TESObjectREFR* a_ref, RE::NiAVObject* a_3D)
			{
				func(a_ref, a_3D);
				if (!a_3D)
					EnqueueRef(Event::kRef, false, a_ref);
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};

		// Parents a reference 3D under a cell node, or unparents it for a null node.
		struct PerformCellNodeAttach_Hook
		{
			static std::int64_t thunk(RE::TESObjectCELL* a_cell, RE::TESObjectREFR* a_ref, RE::NiNode* a_parent, bool a_multibound)
			{
				const auto result = func(a_cell, a_ref, a_parent, a_multibound);
				EnqueueRef(Event::kRef, a_parent != nullptr, a_ref);
				return result;
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};

		// setpos, workshop and havok moves land here; the 3D follows later.
		template <class Tag>
		struct SetTransform_Hook
		{
			static void thunk(RE::TESObjectREFR* a_ref, const RE::NiPoint3& a_value)
			{
				func(a_ref, a_value);
				// Moves before the 3D exists change nothing the scene holds.
				if (a_ref && a_ref->Get3D())
					EnqueueRef(Event::kMove, true, a_ref);
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};
		struct LocationTag;
		struct AngleTag;

		enum class List : std::uint8_t
		{
			// Leaves the engine draws: everything that is not a resident record.
			kFed,
			// Leaves that may turn batchable once the engine finishes uploading them.
			kPending,
			kCount
		};

		struct Leaf
		{
			RE::NiPointer<RE::BSGeometry> geometry;
			OccluderVerdictKind kind = OccluderVerdictKind::kReject;
			// The resident record carries its pool instance base.
			BatchOutcome outcome;
			RE::NiBound bound{};
			std::uint32_t slot = kNoSlot;
			// The resident record's draw group.
			std::uint32_t group = 0;
			// The instance buffer pinned in the pool for a resident merge record.
			ID3D11Buffer* pinned = nullptr;
			std::array<std::uint32_t, static_cast<std::size_t>(List::kCount)> listed{ kUnlisted, kUnlisted };
			// The owning reference; 0 for cell art such as precombined meshes.
			RE::TESFormID ref = 0;
			RE::TESFormID cell = 0;
			std::uint64_t stamp = 0;
		};

		[[nodiscard]] bool Resident(const Leaf& a_leaf) noexcept
		{
			return a_leaf.slot != kNoSlot;
		}

		// Whether a_policy alone would hold the leaf; only lighting has a radius cut.
		[[nodiscard]] bool HeldUnder(const Leaf& a_leaf, const OccluderPolicy& a_policy) noexcept
		{
			return a_leaf.kind == OccluderVerdictKind::kEngineOnly || a_leaf.bound.fRadius > a_policy.minOccluderRadius;
		}

		[[nodiscard]] bool NeedsPoll(const Leaf& a_leaf) noexcept
		{
			const auto reason = a_leaf.outcome.fallback;
			return a_leaf.kind == OccluderVerdictKind::kFallback &&
			       (reason == BatchFallback::kBufferNotReady || reason == BatchFallback::kStructuredNotReady || reason == BatchFallback::kTextureNotReady);
		}

		[[nodiscard]] OccluderVerdict ClassifyLeaf(RE::BSGeometry& a_geometry, const OccluderPolicy& a_policy)
		{
			return ClassifyOccluder(walk::ShaderOf(a_geometry), a_geometry, a_policy, ClassifyStage::kFull);
		}

		// Alpha records draw per key; each group's bound grows until it empties.
		class AlphaGroups
		{
		public:
			// A group id for the key; none once the cull's group field is full.
			[[nodiscard]] std::optional<std::uint32_t> Acquire(const BatchAlphaKey& a_key, const RE::NiBound& a_bound)
			{
				auto found = _ids.find(a_key);
				if (found == _ids.end()) {
					std::uint32_t id;
					if (!_free.empty()) {
						id = _free.back();
						_free.pop_back();
					} else if (kOpaqueGroupCount + _groups.size() < kMaxBatchGroups) {
						id = kOpaqueGroupCount + static_cast<std::uint32_t>(_groups.size());
						_groups.emplace_back();
					} else {
						return std::nullopt;
					}
					found = _ids.emplace(a_key, id).first;
					_groups[id - kOpaqueGroupCount] = { .key = a_key };
				}
				auto& group = _groups[found->second - kOpaqueGroupCount];
				++group.refs;
				Grow(group, a_bound);
				return found->second;
			}

			void Grow(std::uint32_t a_id, const RE::NiBound& a_bound) { Grow(_groups[a_id - kOpaqueGroupCount], a_bound); }

			void Release(std::uint32_t a_id)
			{
				auto& group = _groups[a_id - kOpaqueGroupCount];
				if (--group.refs)
					return;
				_ids.erase(group.key);
				group = {};
				_free.push_back(a_id);
			}

			// The groups with records, each with the sphere around its box.
			[[nodiscard]] std::span<const BatchAlphaGroup> Active()
			{
				_active.clear();
				for (std::size_t i = 0; i < _groups.size(); ++i) {
					const auto& group = _groups[i];
					if (!group.refs)
						continue;
					const RE::NiPoint3 low{ group.low[0], group.low[1], group.low[2] };
					const RE::NiPoint3 high{ group.high[0], group.high[1], group.high[2] };
					RE::NiBound bound{};
					bound.center = (low + high) * 0.5f;
					bound.fRadius = (high - low).Length() * 0.5f;
					_active.push_back({ .id = kOpaqueGroupCount + static_cast<std::uint32_t>(i), .key = group.key, .bound = bound });
				}
				return _active;
			}

		private:
			struct KeyHash
			{
				[[nodiscard]] std::size_t operator()(const BatchAlphaKey& a_key) const noexcept
				{
					const auto bits = static_cast<std::size_t>(std::to_underlying(a_key.address)) << 2 | static_cast<std::size_t>(a_key.twoSided) << 1 | static_cast<std::size_t>(a_key.merge);
					return std::hash<const void*>{}(a_key.texture) ^ bits;
				}
			};

			struct Group
			{
				BatchAlphaKey key;
				std::uint32_t refs = 0;
				float low[3]{ FLT_MAX, FLT_MAX, FLT_MAX };
				float high[3]{ -FLT_MAX, -FLT_MAX, -FLT_MAX };
			};

			static void Grow(Group& a_group, const RE::NiBound& a_bound) noexcept
			{
				const float center[3]{ a_bound.center.x, a_bound.center.y, a_bound.center.z };
				for (std::size_t axis = 0; axis < 3; ++axis) {
					a_group.low[axis] = std::min(a_group.low[axis], center[axis] - a_bound.fRadius);
					a_group.high[axis] = std::max(a_group.high[axis], center[axis] + a_bound.fRadius);
				}
			}

			std::unordered_map<BatchAlphaKey, std::uint32_t, KeyHash> _ids;
			std::vector<Group> _groups;
			std::vector<std::uint32_t> _free;
			std::vector<BatchAlphaGroup> _active;
		};

		using LeafMap = std::unordered_map<const RE::BSGeometry*, Leaf>;
		using OwnerIndex = std::unordered_map<RE::TESFormID, std::vector<const RE::BSGeometry*>>;

		class Scene
		{
		public:
			void Sync(const OccluderPolicy& a_policy)
			{
				const auto frame = cs::render::profiling::FrameSequence();
				const bool policyChanged = _policy != a_policy;
				if (frame == _frame && !policyChanged)
					return;
				const ScopedCaptureTimer timer{ GetCaptureTimings().sync };
				_policy = a_policy;
				_frame = frame;
				RetryReleases();

				std::vector<QueuedEvent> events = std::exchange(_deferred, {});
				{
					const std::scoped_lock lock{ g_queueMutex };
					events.insert(events.end(), g_queue.begin(), g_queue.end());
					g_queue.clear();
				}
				if (g_rebuild.exchange(false, std::memory_order_relaxed) || policyChanged) {
					Rebuild();
					// Moves whose 3D has not followed yet still need their walk.
					std::erase_if(events, [&](const QueuedEvent& a_event) { return a_event.event != Event::kMove || a_event.frame < _frame; });
				}
				if (!events.empty())
					Apply(events);
				PollPending();
				UpdateCoverage();
				Publish();
			}

			void Clear()
			{
				for (auto it = _leaves.begin(); it != _leaves.end();)
					it = Drop(it);
				_byRef.clear();
				_byCell.clear();
				_cellRoots.clear();
				_cellAncestors.clear();
				_coverageDirty = false;
				_deferred.clear();
				_suspects.clear();
				_frame = kNeverSynced;
				RetryReleases();
				Publish();
			}

			void RetryReleases()
			{
				std::erase_if(_releases, [](RE::NiPointer<RE::NiRefObject>& a_object) { return Dispose(a_object); });
			}

			[[nodiscard]] OccluderSceneCoverage CoverageOf(const RE::NiAVObject& a_node) const
			{
				if (_cellRoots.contains(&a_node))
					return OccluderSceneCoverage::kCell;
				return _cellAncestors.contains(&a_node) ? OccluderSceneCoverage::kPartial : OccluderSceneCoverage::kNone;
			}

			void Feed(const OrthoFrustum& a_frustum, const OccluderPolicy& a_policy, const std::function<void(RE::BSGeometry&)>& a_feed) const
			{
				// The pass hook would reject leaves below the grid only after the cull.
				for (const auto* leaf : _lists[static_cast<std::size_t>(List::kFed)]) {
					const auto& bound = leaf->geometry->worldBound;
					if (HeldUnder(*leaf, a_policy) && !a_policy.BelowGrid(bound) && !BoundOutside(a_frustum, bound))
						a_feed(*leaf->geometry);
				}
			}

			void Draw(const OccluderDraw& a_draw)
			{
				const auto groups = _alphaGroups.Active();
				GetBatchStats().alphaGroups.store(static_cast<std::uint32_t>(groups.size()), std::memory_order_relaxed);
				DrawOccluderBatch(a_draw, _table, groups);
			}

			[[nodiscard]] std::uint64_t Revision() const noexcept { return _revision; }

			// A mismatch persists over checks whose frustum held it, not consecutive ones.
			void Check(
				std::span<const RE::NiPointer<RE::BSGeometry>> a_reached,
				std::span<const RE::NiPointer<RE::BSGeometry>> a_fed,
				const OrthoFrustum& a_frustum,
				const OccluderPolicy& a_policy)
			{
				std::unordered_set<const RE::BSGeometry*> reached;
				for (const auto& geometry : a_reached)
					reached.insert(geometry.get());
				std::unordered_set<const RE::BSGeometry*> fed;
				for (const auto& geometry : a_fed)
					fed.insert(geometry.get());
				const auto inside = [&](const RE::NiBound& a_bound) {
					// A negative radius keeps only spheres well inside every plane.
					return !SphereOutside(a_frustum, { a_bound.center.x, a_bound.center.y, a_bound.center.z }, -(a_bound.fRadius + 1.0f));
				};
				const auto held = [&](const RE::BSGeometry* a_geometry) {
					const auto leaf = _leaves.find(a_geometry);
					return leaf != _leaves.end() && HeldUnder(leaf->second, a_policy);
				};
				SuspectMap found;
				const auto note = [&](const RE::BSGeometry* a_geometry, const RE::NiBound& a_bound, bool a_missing) {
					const auto seen = _suspects.find(a_geometry);
					found.emplace(a_geometry, Suspect{ a_bound, seen == _suspects.end() ? 0u : seen->second.checks + 1, a_missing });
				};

				std::uint32_t fedMissing = 0;
				for (const auto& [geometry, leaf] : _leaves) {
					if (!HeldUnder(leaf, a_policy))
						continue;
					const bool drawn = reached.contains(geometry);
					if (drawn && !Resident(leaf) && !fed.contains(geometry) && fedMissing++ < kMismatchLog)
						L->warn("occluder scene fed missing: '{}' ref={:08X} cell={:08X}", geometry->name.c_str(), leaf.ref, leaf.cell);
					const auto& bound = leaf.bound;
					if (!drawn && !a_policy.BelowGrid(bound) && inside(bound))
						note(geometry, bound, false);
				}
				std::uint32_t outside = 0;
				for (const auto& geometry : a_reached) {
					if (held(geometry.get()))
						continue;
					if (!CellRootAbove(*geometry))
						++outside;
					else
						note(geometry.get(), geometry->worldBound, true);
				}

				std::array<std::uint32_t, 4> counts{};
				std::uint32_t logged = 0;
				for (const auto& [geometry, suspect] : found) {
					const bool persistent = suspect.checks > 0;
					++counts[(suspect.missing ? 2 : 0) + (persistent ? 1 : 0)];
					if (suspect.checks == 1 && logged++ < kMismatchLog)
						LogMismatch(*geometry, suspect);
				}
				// An unseen suspect stays until a check containing its bound clears it.
				for (const auto& [geometry, suspect] : _suspects) {
					const bool resolved = suspect.missing == held(geometry);
					if (!found.contains(geometry) && !resolved && !inside(suspect.bound))
						found.emplace(geometry, suspect);
				}
				_suspects = std::move(found);

				const auto [extraTransient, extra, missingTransient, missing] = counts;
				g_stats.setExtra.store(extra, std::memory_order_relaxed);
				g_stats.setMissing.store(missing, std::memory_order_relaxed);
				g_stats.setExtraTransient.store(extraTransient, std::memory_order_relaxed);
				g_stats.setMissingTransient.store(missingTransient, std::memory_order_relaxed);
				g_stats.setFedMissing.store(fedMissing, std::memory_order_relaxed);
				g_stats.setOutside.store(outside, std::memory_order_relaxed);
				L->log(extra || missing || fedMissing ? spdlog::level::warn : spdlog::level::info,
					"occluder scene set check (depth-writing geometry, every property type): extra={} missing={} transient_extra={} transient_missing={} fed_missing={} outside_cells={} reached={} fed={}",
					extra, missing, extraTransient, missingTransient, fedMissing, outside, a_reached.size(), a_fed.size());
			}

		private:
			// A mismatched geometry, a key only; its bound says when a check can clear it.
			struct Suspect
			{
				RE::NiBound bound;
				std::uint32_t checks = 0;
				bool missing = false;
			};
			using SuspectMap = std::unordered_map<const RE::BSGeometry*, Suspect>;

			struct Owner
			{
				RE::TESFormID ref = 0;
				RE::TESFormID cell = 0;
			};

			[[nodiscard]] const RE::NiAVObject* CellRootAbove(const RE::NiAVObject& a_object) const
			{
				for (const auto* node = a_object.parent; node; node = node->parent) {
					if (_cellRoots.contains(node))
						return node;
				}
				return nullptr;
			}

			void Apply(std::vector<QueuedEvent>& a_events)
			{
				// The last event per subtree decides: walk it again or drop it.
				std::unordered_map<RE::TESFormID, QueuedEvent> refs;
				std::unordered_map<RE::TESFormID, QueuedEvent> cells;
				for (const auto& event : a_events) {
					// A move lands before the 3D follows it; refresh on the next frame.
					if (event.event == Event::kMove && event.frame >= _frame) {
						_deferred.push_back(event);
						continue;
					}
					auto& slot = (event.event == Event::kCell ? cells : refs)[event.form];
					// A move never undoes a drop or a pending parent walk.
					if (event.event == Event::kMove && slot.form)
						continue;
					slot = event;
				}
				for (const auto& [form, event] : cells)
					RefreshCell(form, event.attach);
				for (const auto& [form, event] : refs)
					RefreshRef(form, event.attach);
			}

			// A runtime cell re-attaches per hop without a detach; always re-walk.
			void RefreshCell(RE::TESFormID a_cell, bool a_attach)
			{
				const auto stamp = ++_stamp;
				std::erase_if(_cellRoots, [&](const auto& a_entry) { return a_entry.second == a_cell; });
				_coverageDirty = true;
				if (a_attach)
					WalkCell(a_cell);
				Sweep(_byCell, a_cell, stamp, &Leaf::cell);
			}

			void RefreshRef(RE::TESFormID a_ref, bool a_attach)
			{
				const auto stamp = ++_stamp;
				if (a_attach)
					WalkRef(a_ref);
				Sweep(_byRef, a_ref, stamp, &Leaf::ref);
			}

			// Walks every attached cell, then drops whatever that walk did not reach.
			void Rebuild()
			{
				const auto stamp = ++_stamp;
				_cellRoots.clear();
				_coverageDirty = true;
				const auto* tes = RE::TES::GetSingleton();
				if (const auto* grid = tes ? tes->gridCells : nullptr) {
					for (std::uint32_t x = 0; x < grid->dimension; ++x) {
						for (std::uint32_t y = 0; y < grid->dimension; ++y) {
							if (const auto* cell = grid->GetCell(x, y); cell && cell->IsAttached())
								WalkCell(cell->GetFormID());
						}
					}
				}
				for (auto it = _leaves.begin(); it != _leaves.end();) {
					if (it->second.stamp == stamp) {
						++it;
						continue;
					}
					it = Drop(it);
				}
				std::erase_if(_byRef, [&](auto& a_entry) { return !Compact(a_entry.second, a_entry.first, &Leaf::ref); });
				std::erase_if(_byCell, [&](auto& a_entry) { return !Compact(a_entry.second, a_entry.first, &Leaf::cell); });
				L->info("occluder scene rebuilt: cells={} leaves={} records={}", _cellRoots.size(), _leaves.size(), _table.Used());
			}

			// Drops an owner's leaves the last walk did not stamp; compacts its index.
			void Sweep(OwnerIndex& a_index, RE::TESFormID a_owner, std::uint64_t a_stamp, RE::TESFormID Leaf::* a_field)
			{
				const auto found = a_index.find(a_owner);
				if (found == a_index.end())
					return;
				for (const auto* geometry : found->second) {
					const auto leaf = _leaves.find(geometry);
					if (leaf != _leaves.end() && leaf->second.*a_field == a_owner && leaf->second.stamp != a_stamp)
						Drop(leaf);
				}
				if (!Compact(found->second, a_owner, a_field))
					a_index.erase(found);
			}

			// Keeps the entries a_owner still owns, once each; false when none remain.
			[[nodiscard]] bool Compact(std::vector<const RE::BSGeometry*>& a_entries, RE::TESFormID a_owner, RE::TESFormID Leaf::* a_field) const
			{
				std::erase_if(a_entries, [&](const RE::BSGeometry* a_geometry) {
					const auto leaf = _leaves.find(a_geometry);
					return leaf == _leaves.end() || leaf->second.*a_field != a_owner;
				});
				std::ranges::sort(a_entries);
				a_entries.erase(std::ranges::unique(a_entries).begin(), a_entries.end());
				return !a_entries.empty();
			}

			void WalkCell(RE::TESFormID a_form)
			{
				auto* cell = RE::TESForm::GetFormByID<RE::TESObjectCELL>(a_form);
				auto* root = cell ? cell->Get3D() : nullptr;
				if (!root)
					return;
				_cellRoots[root] = a_form;
				const auto visit = [&](RE::BSGeometry& a_geometry, const RE::NiAVObject* a_refRoot) {
					const auto* ref = a_refRoot ? OwnerOf(*a_refRoot) : nullptr;
					Hold(a_geometry, { .ref = ref ? ref->GetFormID() : 0, .cell = a_form });
				};
				for (const auto& child : root->children) {
					if (child)
						walk::ExpandEntry(*child, nullptr, visit);
				}
			}

			void WalkRef(RE::TESFormID a_form)
			{
				auto* ref = RE::TESForm::GetFormByID<RE::TESObjectREFR>(a_form);
				RE::NiPointer<RE::NiAVObject> object{ ref ? ref->Get3D() : nullptr };
				// A reference outside every held cell arrives with its cell's walk.
				const auto* root = object ? CellRootAbove(*object) : nullptr;
				if (!root)
					return;
				const Owner owner{ .ref = a_form, .cell = _cellRoots.at(root) };
				walk::ExpandBelow(*object, root, [&](RE::BSGeometry& a_geometry, const RE::NiAVObject*) { Hold(a_geometry, owner); });
			}

			void Hold(RE::BSGeometry& a_geometry, const Owner& a_owner)
			{
				const auto verdict = ClassifyLeaf(a_geometry, _policy);
				// A rejected leaf goes unstamped, so the sweep drops a held one.
				if (verdict.kind == OccluderVerdictKind::kReject)
					return;
				auto [entry, added] = _leaves.try_emplace(&a_geometry);
				auto& leaf = entry->second;
				if (added) {
					leaf.geometry.reset(&a_geometry);
					++_revision;
				}
				if (a_owner.ref && (added || leaf.ref != a_owner.ref))
					_byRef[a_owner.ref].push_back(&a_geometry);
				if (added || leaf.cell != a_owner.cell)
					_byCell[a_owner.cell].push_back(&a_geometry);
				leaf.ref = a_owner.ref;
				leaf.cell = a_owner.cell;
				leaf.stamp = _stamp;
				Settle(leaf, verdict);
			}

			// Moves a leaf to its verdict; a record keeps its slot while it can.
			void Settle(Leaf& a_leaf, const OccluderVerdict& a_verdict)
			{
				const auto bound = std::exchange(a_leaf.bound, a_leaf.geometry->worldBound);
				const auto& outcome = a_verdict.batch;
				const bool keep = Resident(a_leaf) && a_verdict.kind == OccluderVerdictKind::kRecord && outcome.instances == a_leaf.outcome.instances &&
				                  outcome.batchClass == a_leaf.outcome.batchClass && outcome.twoSided == a_leaf.outcome.twoSided &&
				                  (!outcome.alpha || outcome.alpha->key == a_leaf.outcome.alpha->key);
				if (keep) {
					const auto previous = std::exchange(a_leaf.outcome, outcome);
					a_leaf.outcome.record.instanceBase = previous.record.instanceBase;
					// Re-walks settle every leaf again; most records come back the same.
					if (a_leaf.outcome.record == previous.record && a_leaf.outcome.alpha == previous.alpha &&
						a_leaf.bound.center == bound.center && a_leaf.bound.fRadius == bound.fRadius)
						return;
					++_revision;
					if (a_leaf.outcome.alpha)
						_alphaGroups.Grow(a_leaf.group, a_leaf.bound);
					_table.Write(a_leaf.slot, a_leaf.outcome.record, AlphaRecordOf(a_leaf), a_leaf.bound);
				} else {
					const bool wasResident = Resident(a_leaf);
					Uninstall(a_leaf);
					Count(a_leaf, -1);
					a_leaf.kind = a_verdict.kind;
					a_leaf.outcome = outcome;
					if (a_leaf.kind == OccluderVerdictKind::kRecord && !Install(a_leaf)) {
						a_leaf.kind = OccluderVerdictKind::kFallback;
						a_leaf.outcome.fallback = BatchFallback::kPoolFull;
					}
					Count(a_leaf, 1);
					if (wasResident || Resident(a_leaf))
						++_revision;
				}
				Link(a_leaf, List::kFed, !Resident(a_leaf));
				Link(a_leaf, List::kPending, NeedsPoll(a_leaf));
			}

			[[nodiscard]] bool Install(Leaf& a_leaf)
			{
				if (auto* instances = a_leaf.outcome.instances) {
					const auto first = AcquireBatchInstances(instances);
					if (!first)
						return false;
					a_leaf.outcome.record.instanceBase = *first;
					a_leaf.pinned = instances;
				}
				if (a_leaf.outcome.alpha) {
					const auto group = _alphaGroups.Acquire(a_leaf.outcome.alpha->key, a_leaf.bound);
					if (!group) {
						if (a_leaf.pinned)
							ReleaseBatchInstances(std::exchange(a_leaf.pinned, nullptr));
						return false;
					}
					a_leaf.group = *group;
				} else {
					a_leaf.group = OpaqueGroup(a_leaf.outcome.batchClass, a_leaf.outcome.twoSided);
				}
				a_leaf.slot = _table.Allocate(a_leaf.outcome.record, AlphaRecordOf(a_leaf), a_leaf.bound, a_leaf.group);
				return true;
			}

			[[nodiscard]] static const BatchAlphaRecord* AlphaRecordOf(const Leaf& a_leaf) noexcept
			{
				return a_leaf.outcome.alpha ? &a_leaf.outcome.alpha->record : nullptr;
			}

			void Uninstall(Leaf& a_leaf)
			{
				if (!Resident(a_leaf))
					return;
				_table.Release(std::exchange(a_leaf.slot, kNoSlot));
				if (a_leaf.group >= kOpaqueGroupCount)
					_alphaGroups.Release(a_leaf.group);
				if (a_leaf.pinned)
					ReleaseBatchInstances(std::exchange(a_leaf.pinned, nullptr));
			}

			// Held leaves by kind and engine-drawn ones by reason; rejects are unheld.
			void Count(const Leaf& a_leaf, int a_delta) noexcept
			{
				if (a_leaf.kind == OccluderVerdictKind::kReject)
					return;
				_kinds[static_cast<std::size_t>(a_leaf.kind)] += a_delta;
				if (a_leaf.kind == OccluderVerdictKind::kFallback)
					_fallbacks[static_cast<std::size_t>(*a_leaf.outcome.fallback)] += a_delta;
			}

			// Swap-removes keep each list dense; every leaf knows its position.
			void Link(Leaf& a_leaf, List a_list, bool a_listed)
			{
				auto& items = _lists[static_cast<std::size_t>(a_list)];
				auto& position = a_leaf.listed[static_cast<std::size_t>(a_list)];
				if (a_listed == (position != kUnlisted))
					return;
				if (a_listed) {
					position = static_cast<std::uint32_t>(items.size());
					items.push_back(&a_leaf);
					return;
				}
				if (position != items.size() - 1) {
					items[position] = items.back();
					items[position]->listed[static_cast<std::size_t>(a_list)] = position;
				}
				items.pop_back();
				position = kUnlisted;
			}

			LeafMap::iterator Drop(LeafMap::iterator a_leaf)
			{
				auto& leaf = a_leaf->second;
				++_revision;
				Uninstall(leaf);
				Link(leaf, List::kFed, false);
				Link(leaf, List::kPending, false);
				Count(leaf, -1);
				Release(std::move(leaf.geometry));
				return _leaves.erase(a_leaf);
			}

			// The engine's garbage worker runs the destructor; inline costs ~5 us each.
			void Release(RE::NiPointer<RE::BSGeometry> a_geometry)
			{
				RE::NiPointer<RE::NiRefObject> object{ a_geometry.get() };
				a_geometry.reset();
				if (!Dispose(object))
					_releases.push_back(std::move(object));
			}

			// True once letting go of a_object cannot destroy it on this thread.
			[[nodiscard]] static bool Dispose(RE::NiPointer<RE::NiRefObject>& a_object)
			{
				using Add_t = bool (*)(RE::NiPointer<RE::NiRefObject>&);
				static const REL::Relocation<Add_t> add{ RE::ID::NiObjectGarbage::Add };
				// The garbage refuses while it drains; other holders keep it alive.
				return add(a_object) || a_object->refCount > 2;
			}

			void PollPending()
			{
				if (_lists[static_cast<std::size_t>(List::kPending)].empty())
					return;
				const auto polled = _lists[static_cast<std::size_t>(List::kPending)];
				for (auto* leaf : polled) {
					const auto verdict = ClassifyLeaf(*leaf->geometry, _policy);
					if (verdict.kind == OccluderVerdictKind::kReject)
						Drop(_leaves.find(leaf->geometry.get()));
					else
						Settle(*leaf, verdict);
				}
			}

			// Nodes above held cell roots: containers shared with the stock feed.
			void UpdateCoverage()
			{
				if (!std::exchange(_coverageDirty, false))
					return;
				_cellAncestors.clear();
				for (const auto& [root, cell] : _cellRoots) {
					for (const auto* node = root->parent; node && _cellAncestors.insert(node).second; node = node->parent) {}
				}
			}

			void Publish() const
			{
				const auto kind = [&](OccluderVerdictKind a_kind) { return _kinds[static_cast<std::size_t>(a_kind)]; };
				g_stats.leaves.store(static_cast<std::uint32_t>(_leaves.size()), std::memory_order_relaxed);
				g_stats.records.store(_table.Used(), std::memory_order_relaxed);
				g_stats.fallback.store(kind(OccluderVerdictKind::kFallback), std::memory_order_relaxed);
				g_stats.engineOnly.store(kind(OccluderVerdictKind::kEngineOnly), std::memory_order_relaxed);
				g_stats.pending.store(static_cast<std::uint32_t>(_lists[static_cast<std::size_t>(List::kPending)].size()), std::memory_order_relaxed);
				g_stats.refs.store(static_cast<std::uint32_t>(_byRef.size()), std::memory_order_relaxed);
				g_stats.cells.store(static_cast<std::uint32_t>(_cellRoots.size()), std::memory_order_relaxed);
				g_stats.releaseRetries.store(static_cast<std::uint32_t>(_releases.size()), std::memory_order_relaxed);
				auto& fallback = GetBatchStats().fallback;
				for (std::size_t i = 0; i < fallback.size(); ++i)
					fallback[i].store(_fallbacks[i], std::memory_order_relaxed);
			}

			void LogMismatch(const RE::BSGeometry& a_geometry, const Suspect& a_suspect) const
			{
				auto& geometry = const_cast<RE::BSGeometry&>(a_geometry);
				const auto leaf = _leaves.find(&geometry);
				const auto* ref = OwnerOf(geometry);
				// For a leaf the scene never held: where its own walk would stop now.
				const auto* cellRoot = CellRootAbove(geometry);
				bool reached = false;
				if (cellRoot)
					walk::ExpandBelow(geometry, cellRoot, [&](RE::BSGeometry&, const RE::NiAVObject*) { reached = true; });
				const auto verdict = ClassifyLeaf(geometry, _policy);
				L->warn("occluder scene {}: '{}' ref={:08X} held_ref={:08X} held_cell={:08X} checks={} attached={} in_cell={} walk_reaches={} registrable={} verdict={} reject={} renderer_data={}",
					a_suspect.missing ? "missing" : "extra", geometry.name.c_str(), ref ? ref->GetFormID() : 0,
					leaf != _leaves.end() ? leaf->second.ref : 0, leaf != _leaves.end() ? leaf->second.cell : 0, a_suspect.checks, geometry.parent != nullptr,
					cellRoot != nullptr, reached, walk::gate::Registrable(geometry), std::to_underlying(verdict.kind), std::to_underlying(verdict.reject), geometry.rendererData != nullptr);
			}

			LeafMap _leaves;
			// Indexes for drops; entries are checked against the leaf's owner.
			OwnerIndex _byRef;
			OwnerIndex _byCell;
			// Cell roots; they bound a reference walk.
			std::unordered_map<const RE::NiAVObject*, RE::TESFormID> _cellRoots;
			std::unordered_set<const RE::NiAVObject*> _cellAncestors;
			bool _coverageDirty = true;
			std::array<std::vector<Leaf*>, static_cast<std::size_t>(List::kCount)> _lists;
			std::array<std::uint32_t, static_cast<std::size_t>(OccluderVerdictKind::kEngineOnly) + 1> _kinds{};
			std::array<std::uint32_t, static_cast<std::size_t>(BatchFallback::kCount)> _fallbacks{};
			std::vector<RE::NiPointer<RE::NiRefObject>> _releases;
			std::vector<QueuedEvent> _deferred;
			SuspectMap _suspects;
			OccluderRecordTable _table;
			AlphaGroups _alphaGroups;
			OccluderPolicy _policy;
			std::uint64_t _frame = kNeverSynced;
			std::uint64_t _stamp = 0;
			std::uint64_t _revision = 0;
		};

		// Never destroyed: releasing held objects at exit would touch a dead engine.
		Scene& GetScene()
		{
			static auto* scene = new Scene;
			return *scene;
		}

		// The policy that holds every consumer's leaves; none without a consumer.
		[[nodiscard]] std::optional<OccluderPolicy> LoosestPolicy() noexcept
		{
			std::optional<OccluderPolicy> loosest;
			for (const auto& request : g_requests) {
				if (!request)
					continue;
				// The grid moves between draws, so its cut applies at draw and feed.
				if (!loosest)
					loosest = { .minOccluderRadius = request->minOccluderRadius, .belowGridMargin = request->belowGridMargin };
				loosest->minOccluderRadius = std::min(loosest->minOccluderRadius, request->minOccluderRadius);
				loosest->belowGridMargin = std::max(loosest->belowGridMargin, request->belowGridMargin);
			}
			return loosest;
		}
	}

	std::vector<HookInstall> InstallOccluderSceneHooks()
	{
		static const auto installed = [] {
			std::vector<HookInstall> installs{
				InstallDetourHook<Set3DVerySimple_Hook>(RE::ID::TESObjectREFR::Set3DVerySimple, "TESObjectREFR::Set3DVerySimple"),
				InstallDetourHook<PerformCellNodeAttach_Hook>(RE::ID::TESObjectCELL::PerformCellNodeAttach, "TESObjectCELL::PerformCellNodeAttach"),
				InstallDetourHook<SetTransform_Hook<LocationTag>>(RE::ID::TESObjectREFR::SetLocationOnReference, "TESObjectREFR::SetLocationOnReference"),
				InstallDetourHook<SetTransform_Hook<AngleTag>>(RE::ID::TESObjectREFR::SetAngleOnReference, "TESObjectREFR::SetAngleOnReference")
			};
			for (auto& install : installs)
				install.required = false;
			g_hooked.store(std::ranges::all_of(installs, &HookInstall::installed), std::memory_order_release);
			return installs;
		}();
		return installed;
	}

	void RegisterOccluderSceneSinks()
	{
		static std::once_flag once;
		std::call_once(once, [] {
			static CellSink sink;
			auto& source = RE::CellAttachDetachEventSource::CellAttachDetachEventSourceSingleton::GetSingleton().source;
			source.RegisterSink(&sink);
			g_sinked.store(true, std::memory_order_release);
			L->info("occluder scene sink CellAttachDetachEvent: registered");
		});
	}

	bool OccluderSceneActive() noexcept
	{
		return g_enabled.load(std::memory_order_acquire);
	}

	void RequestOccluderScene(OccluderConsumer a_consumer, const OccluderPolicy& a_policy)
	{
		g_requests[static_cast<std::size_t>(a_consumer)] = a_policy;
		if (!g_hooked.load(std::memory_order_acquire) || !g_sinked.load(std::memory_order_acquire) || !OccluderBatchReady())
			return;
		g_enabled.store(true, std::memory_order_release);
		GetScene().Sync(*LoosestPolicy());
	}

	void DropOccluderScene(OccluderConsumer a_consumer)
	{
		g_requests[static_cast<std::size_t>(a_consumer)].reset();
		if (LoosestPolicy())
			return;
		if (!g_enabled.exchange(false, std::memory_order_acq_rel)) {
			GetScene().RetryReleases();
			return;
		}
		{
			const std::scoped_lock lock{ g_queueMutex };
			g_queue.clear();
		}
		g_rebuild.store(true, std::memory_order_relaxed);
		GetScene().Clear();
	}

	std::uint64_t OccluderSceneRevision() noexcept
	{
		return GetScene().Revision();
	}

	void RequestOccluderSceneRebuild() noexcept
	{
		g_rebuild.store(true, std::memory_order_relaxed);
	}

	void FeedOccluderScene(const OrthoFrustum& a_frustum, const OccluderPolicy& a_policy, const std::function<void(RE::BSGeometry&)>& a_feed)
	{
		GetScene().Feed(a_frustum, a_policy, a_feed);
	}

	OccluderSceneCoverage OccluderSceneCoverageOf(const RE::NiAVObject& a_node)
	{
		return GetScene().CoverageOf(a_node);
	}

	void DrawOccluderScene(const OccluderDraw& a_draw)
	{
		GetScene().Draw(a_draw);
	}

	void CheckOccluderScene(
		std::span<const RE::NiPointer<RE::BSGeometry>> a_reached,
		std::span<const RE::NiPointer<RE::BSGeometry>> a_fed,
		const OrthoFrustum& a_frustum,
		const OccluderPolicy& a_policy)
	{
		GetScene().Check(a_reached, a_fed, a_frustum, a_policy);
	}

	void CollectOccluderSceneTelemetry(telemetry::Sink& a_sink)
	{
		const auto count = [](const auto& a_value) { return static_cast<std::uint64_t>(a_value.load(std::memory_order_relaxed)); };
		a_sink
			.Field("scene_leaves", count(g_stats.leaves))
			.Field("scene_records", count(g_stats.records))
			.Field("scene_fallback", count(g_stats.fallback))
			.Field("scene_engine_only", count(g_stats.engineOnly))
			.Field("scene_pending", count(g_stats.pending))
			.Field("scene_refs", count(g_stats.refs))
			.Field("scene_cells", count(g_stats.cells))
			.Field("scene_release_retries", count(g_stats.releaseRetries))
			.Field("scene_overflows", count(g_stats.overflows))
			.Field("set_extra", count(g_stats.setExtra))
			.Field("set_missing", count(g_stats.setMissing))
			.Field("set_extra_transient", count(g_stats.setExtraTransient))
			.Field("set_missing_transient", count(g_stats.setMissingTransient))
			.Field("set_fed_missing", count(g_stats.setFedMissing))
			.Field("set_outside_cells", count(g_stats.setOutside));
	}
}
