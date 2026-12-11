#include "TextureSetHooks.h"

#include "Format/PbrJson.h"
#include "MaterialLoadHooks.h"
#include "MaterialRegistry.h"
#include "Render/HookRegistry.h"
#include "World/EditorIDs.h"

#include "RE/B/BGSTextureSet.h"
#include "RE/B/BSResource.h"
#include "RE/B/BSResource_Stream.h"

#include <array>
#include <atomic>
#include <format>
#include <mutex>
#include <optional>
#include <shared_mutex>
#include <string>
#include <unordered_map>

namespace cs::features::true_pbr
{
	namespace
	{
		using Slot = RE::BSShaderProperty::TextureTypeEnum;
		using RE::BSResource::ErrorCode;

		std::atomic<std::size_t> g_probed{ 0 };
		std::atomic<std::size_t> g_associated{ 0 };
		std::atomic<std::size_t> g_cleared{ 0 };

		struct DecalKeyHash
		{
			std::size_t operator()(const DecalTextureKey& a_key) const noexcept
			{
				std::size_t hash = 0;
				for (const auto* id : { &a_key.base, &a_key.normal, &a_key.rmaos }) {
					for (const auto part : { id->file, id->ext, id->dir })
						hash = hash * 31 + part;
				}
				return hash;
			}
		};

		// Written at data load; read by decal construction and the render thread.
		class DecalRecords
		{
		public:
			void Set(const DecalTextureKey& a_key, const MaterialRecord* a_record)
			{
				const std::unique_lock lock(_lock);
				_records[a_key] = a_record;
			}

			const MaterialRecord* Find(const DecalTextureKey& a_key) const
			{
				const std::shared_lock lock(_lock);
				const auto it = _records.find(a_key);
				return it != _records.end() ? it->second : nullptr;
			}

			std::size_t Count() const
			{
				const std::shared_lock lock(_lock);
				return _records.size();
			}

		private:
			mutable std::shared_mutex _lock;
			std::unordered_map<DecalTextureKey, const MaterialRecord*, DecalKeyHash> _records;
		};

		DecalRecords& Decals()
		{
			static DecalRecords decals;
			return decals;
		}

		// Slots 0 and 1 as InitializeNonSkinnedDecal requests them.
		void NoteDecalKey(RE::BGSTextureSet& a_set, const MaterialRecord& a_record)
		{
			const auto base = TextureRequestID(a_set.GetTextureFilename(Slot::kBase));
			const auto normal = TextureRequestID(a_set.GetTextureFilename(Slot::kNormal));
			const auto rmaos = TextureRequestID(a_record.material.Texture(PbrTexture::kRmaos).c_str());
			if (base && normal && rmaos)
				Decals().Set({ *base, *normal, *rmaos }, &a_record);
		}

		// MNAM omits the materials\ root the engine prepends.
		const MaterialRecord* FindLeaf(const RE::BGSTextureSet& a_set)
		{
			const std::string_view leaf = a_set.materialName.c_str();
			if (leaf.empty())
				return nullptr;
			const auto name = CanonicalName(std::string("materials\\").append(leaf));
			return name ? Records().Find(*name) : nullptr;
		}

		// nullopt when no file exists; DecodeResult carries read failures.
		std::optional<DecodeResult> ReadFile(const char* a_path, const PbrMaterial& a_seed)
		{
			RE::BSTSmartPointer<RE::BSResource::Stream> stream;
			if (RE::BSResource::GetOrCreateStream(a_path, stream) != ErrorCode::kNone || !stream)
				return std::nullopt;
			if (stream->DoOpen() != ErrorCode::kNone)
				return std::unexpected(std::string("the file cannot be opened"));
			std::string text(stream->totalSize, '\0');
			std::uint64_t read = 0;
			const auto error = stream->DoRead(text.data(), text.size(), read);
			stream->DoClose();
			if (error != ErrorCode::kNone || read != text.size())
				return std::unexpected(std::string("the file cannot be read"));
			if (auto decoded = DecodeJsonMaterial(text, a_seed))
				return std::move(*decoded);
			return std::unexpected(std::string("the file has no TruePBR object"));
		}

		// Fork 6A: textures the file omits come from the set's own slots.
		PbrMaterial Seed(RE::BGSTextureSet& a_set)
		{
			PbrMaterial seed;
			const auto take = [&](PbrTexture a_texture, Slot a_slot) {
				if (const auto* name = a_set.GetTextureFilename(a_slot))
					seed.textures[static_cast<std::size_t>(a_texture)] = name;
			};
			take(PbrTexture::kBaseColor, Slot::kBase);
			take(PbrTexture::kNormal, Slot::kNormal);
			take(PbrTexture::kEmissive, Slot::kGlow);
			return seed;
		}

		const MaterialRecord* LoadEditorIDFile(RE::BGSTextureSet& a_set)
		{
			const auto editorID = engine::GetEditorID(&a_set);
			if (editorID.empty())
				return nullptr;
			const auto path = std::format("Data\\Materials\\PBRTextureSets\\{}.bgsm", editorID);
			auto decoded = ReadFile(path.c_str(), Seed(a_set));
			return decoded ? IngestDecoded(*CanonicalName(path), std::move(*decoded)) : nullptr;
		}

		struct BGSTextureSet_GetTexturesFromMaterial
		{
			// InitItem has other callers, so every step here tolerates a rerun.
			static void thunk(RE::BGSTextureSet* a_this)
			{
				func(a_this);
				g_probed.fetch_add(1, std::memory_order_relaxed);
				const auto* leaf = FindLeaf(*a_this);
				const auto* file = LoadEditorIDFile(*a_this);
				const auto* winner = file ? file : leaf;
				// The root demand leaves a vanilla path, so a set without a record clears it.
				a_this->materialData.materialPath = winner ? winner->name.c_str() : "";
				if (winner) {
					g_associated.fetch_add(1, std::memory_order_relaxed);
					NoteDecalKey(*a_this, *winner);
				}
				if (!leaf)
					return;
				// The copy moved RMAOS and feature maps into slots non-PBR users read.
				for (const auto slot : { Slot::kWrinkles, Slot::kMultilayer, Slot::kSmoothSpec })
					a_this->SetTextureFilename(slot, "");
				g_cleared.fetch_add(1, std::memory_order_relaxed);
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};
	}

	bool InstallTextureSetHooks()
	{
		static bool installed = false;
		return engine::EnsureDetourInstalled<BGSTextureSet_GetTexturesFromMaterial>(installed, RE::ID::BGSTextureSet::GetTexturesFromMaterial, "BGSTextureSet::GetTexturesFromMaterial");
	}

	const MaterialRecord* FindTextureSetRecord(const RE::BGSTextureSet& a_set)
	{
		const char* path = a_set.materialData.materialPath.c_str();
		return path && *path ? Records().Find(path) : nullptr;
	}

	std::optional<RE::BSResource::ID> TextureRequestID(const char* a_path)
	{
		if (!a_path || !*a_path)
			return std::nullopt;
		// Request's own buffer and prefix, so the ID matches the entry's.
		std::array<char, 0x104> buffer{};
		return RE::BSResource::ID(RE::BSResource::PrepareName(buffer.data(), static_cast<std::uint32_t>(buffer.size()), a_path, "textures\\"));
	}

	const MaterialRecord* FindDecalRecord(const DecalTextureKey& a_key)
	{
		return Decals().Find(a_key);
	}

	TextureSetCounts TextureSetStats() noexcept
	{
		return { g_probed.load(std::memory_order_relaxed), g_associated.load(std::memory_order_relaxed), g_cleared.load(std::memory_order_relaxed), Decals().Count() };
	}
}
