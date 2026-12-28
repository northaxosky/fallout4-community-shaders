#include "World/CellReader.h"

#include "RE/T/TESFileArray.h"
#include "RE/T/TESObjectCELL.h"

#include <algorithm>
#include <cfloat>
#include <cstddef>
#include <mutex>
#include <ranges>
#include <utility>

namespace cs::engine
{
	namespace
	{
		bool SeekChunk(RE::TESFile* a_file, std::uint32_t a_type)
		{
			for (auto type = a_file->GetTESChunk(); type; type = a_file->GetTESChunk()) {
				if (type == a_type)
					return true;
				if (!a_file->NextChunk())
					break;
			}
			return false;
		}

		bool ReadChunk(RE::TESFile* a_file, void* a_data, std::uint32_t a_size)
		{
			// FO4: undersized buffers silently return truncated records.
			return a_file->actualChunkSize == a_size && a_file->GetChunkData(a_data, a_size);
		}

		template <class T>
		T LoadChunk(RE::TESFile* a_file)
		{
			T data{};
			(void)a_file->GetChunkData(&data, sizeof(data));
			return data;
		}

		// Calls a_visit with each remaining chunk's type.
		template <class Visit>
		void ForEachChunk(RE::TESFile* a_file, Visit&& a_visit)
		{
			for (auto type = a_file->GetTESChunk(); type; type = a_file->GetTESChunk()) {
				a_visit(type);
				if (!a_file->NextChunk())
					break;
			}
		}

		// Chunk and record types as the file stores them.
		consteval std::uint32_t FourCC(const char (&a_name)[5])
		{
			std::uint32_t value = 0;
			for (std::uint32_t i = 0; i < 4; ++i)
				value |= static_cast<std::uint32_t>(static_cast<unsigned char>(a_name[i])) << (i * 8);
			return value;
		}

		struct HeightChunk
		{
			float offset;
			std::int8_t deltas[kLandCellVertices];
			std::byte padding[3];
		};
		static_assert(sizeof(HeightChunk) == 1096);

		struct LayerChunk
		{
			RE::TESFormID texture;
			std::uint8_t quad;
			std::uint8_t pad;
			std::uint16_t layer;
		};
		static_assert(sizeof(LayerChunk) == 8);

		struct WeightEntry
		{
			std::uint16_t vertex;
			std::uint16_t pad;
			float opacity;
		};
		static_assert(sizeof(WeightEntry) == 8);

		constexpr std::uint32_t kGroup = FourCC("GRUP");
		constexpr std::uint32_t kCell = FourCC("CELL");
		constexpr std::uint32_t kWorld = FourCC("WRLD");
		constexpr std::uint32_t kExteriorCoords = FourCC("XCLC");
		constexpr std::uint32_t kPersistentCell = 0x400;

		enum class GroupType : std::uint32_t
		{
			kTop = 0,
			kWorldChildren = 1,
			kExteriorBlock = 4,
			kExteriorSubBlock = 5,
			kCellChildren = 6,
			kPersistentChildren = 8,
			kTemporaryChildren = 9
		};
	}

	WorldFiles OpenWorldFiles(const RE::TESWorldSpace& a_world)
	{
		WorldFiles result{ .world = a_world.GetFormID() };
		if (const auto* files = a_world.sourceFiles.array) {
			result.files.reserve(files->size());
			for (auto* file : *files) {
				if (auto* clone = file ? file->GetThreadSafeFile(16 * 1024) : nullptr)
					result.files.push_back(clone);
			}
		}
		return result;
	}

	bool CellReader::Seek(RE::TESFile* a_file, RE::TESFormID a_world, std::int32_t a_x, std::int32_t a_y)
	{
		auto found = _cellOffsets.find(a_file);
		if (found == _cellOffsets.end()) {
			// FO4: FindCellInFile rewalks the file per cell; index its worldspaces once.
			FileCells cells;
			const auto& form = a_file->currentform;
			bool inWorlds = false;
			RE::TESFormID world = 0;
			for (bool ok = a_file->SetOffset(0); ok && form.form;) {
				if (form.form == kGroup) {
					const auto type = static_cast<GroupType>(form.formID);
					const auto label = form.flags;
					if (type == GroupType::kTop) {
						if (inWorlds)
							break;
						inWorlds = label == kWorld;
						ok = inWorlds ? a_file->NextForm(true) : a_file->NextGroup();
					} else if (type == GroupType::kWorldChildren) {
						world = label;
						RE::TESForm::AddCompileIndex(world, a_file);
						ok = a_file->NextForm(true);
					} else if (type == GroupType::kExteriorBlock || type == GroupType::kExteriorSubBlock) {
						ok = a_file->NextForm(true);
					} else {
						ok = a_file->NextGroup();
					}
				} else if (form.form == kCell && inWorlds && world && !(form.flags & kPersistentCell)) {
					const auto offset = a_file->fileoffset;
					// Like the engine, a CELL without XCLC reads as (0, 0).
					std::int32_t coords[3]{};
					if (SeekChunk(a_file, kExteriorCoords))
						(void)a_file->GetChunkData(coords, sizeof(coords));
					cells[world].try_emplace(CellKey(coords[0], coords[1]), offset);
					ok = a_file->NextForm(true);
				} else {
					ok = a_file->NextForm(true);
				}
			}
			found = _cellOffsets.emplace(a_file, std::move(cells)).first;
		}
		const auto world = found->second.find(a_world);
		if (world == found->second.end())
			return false;
		const auto cell = world->second.find(CellKey(a_x, a_y));
		return cell != world->second.end() && a_file->SetOffset(cell->second);
	}

	RE::TESFile* CellReader::SeekCell(const WorldFiles& a_world, std::int32_t a_x, std::int32_t a_y)
	{
		for (auto* file : a_world.files | std::views::reverse) {
			if (Seek(file, a_world.world, a_x, a_y))
				return file;
		}
		return nullptr;
	}

	RE::TESFile* CellReader::SeekLand(const WorldFiles& a_world, std::int32_t a_x, std::int32_t a_y)
	{
		const auto seek = [&](RE::TESFile* a_file) {
			return Seek(a_file, a_world.world, a_x, a_y) && RE::TESObjectCELL::FindLandDataInFile(a_file);
		};
		// Plain plugins load their land at startup; the last one wins.
		for (auto* file : a_world.files | std::views::reverse) {
			if (!file->flags.all(RE::TESFile::RecordFlag::kMaster) && seek(file))
				return file;
		}
		// The first master to load the form keeps it.
		for (auto* file : a_world.files) {
			if (file->flags.all(RE::TESFile::RecordFlag::kMaster) && seek(file) && RE::TESFile::GetTempIDCanLoadFromFile(file->currentform.formID, file))
				return file;
		}
		return nullptr;
	}

	bool CellReader::Read(RE::TESWorldSpace* a_world, std::int32_t a_x, std::int32_t a_y,
		RE::TESFormID& a_form, float& a_water, float& a_land)
	{
		static std::mutex cursorMutex;
		const std::scoped_lock lock(cursorMutex);
		a_form = 0;
		a_water = FLT_MAX;
		a_land = FLT_MAX;
		const auto files = OpenWorldFiles(*a_world);
		auto* file = SeekCell(files, a_x, a_y);
		if (!file)
			return false;
		if (SeekChunk(file, FourCC("XCLW")) && !ReadChunk(file, &a_water, 4))
			return false;
		if (SeekChunk(file, FourCC("XCWT"))) {
			if (!ReadChunk(file, &a_form, 4))
				return false;
			if (a_form)
				RE::TESForm::AddCompileIndex(a_form, file);
		}
		file = SeekLand(files, a_x, a_y);
		if (!file)
			return false;
		if (SeekChunk(file, FourCC("VHGT"))) {
			HeightChunk data{};
			if (!ReadChunk(file, &data, sizeof(data)))
				return false;
			float offset = data.offset;
			for (std::size_t y = 0; y < 33; ++y) {
				float rowOffset = 0;
				offset += static_cast<float>(data.deltas[y * 33]);
				for (std::size_t x = 0; x < 33; ++x) {
					if (x != 0)
						rowOffset += static_cast<float>(data.deltas[y * 33 + x]);
					a_land = std::min(a_land, (rowOffset + offset) * 8.0f);
				}
			}
		}
		if (a_water == FLT_MAX)
			a_water = a_world->defaultWaterHeight;
		if (a_land == FLT_MAX)
			a_land = a_world->defaultLandHeight;
		return true;
	}

	std::optional<CellRecord> CellReader::ReadCell(const WorldFiles& a_world, std::int32_t a_x, std::int32_t a_y)
	{
		auto* file = SeekCell(a_world, a_x, a_y);
		if (!file)
			return std::nullopt;
		CellRecord cell;
		ForEachChunk(file, [&](std::uint32_t a_type) {
			switch (a_type) {
			case FourCC("DATA"):
				cell.hasWater = (LoadChunk<std::uint16_t>(file) & std::to_underlying(RE::TESObjectCELL::Flag::kHasWater)) != 0;
				break;
			case kExteriorCoords:
				cell.hiddenQuads = static_cast<std::uint8_t>(LoadChunk<std::array<std::uint32_t, 3>>(file)[2] & 0xF);
				break;
			case FourCC("XCLW"):
				cell.waterHeight = LoadChunk<float>(file);
				break;
			default:
				break;
			}
		});
		return cell;
	}

	bool CellReader::ReadLand(const WorldFiles& a_world, std::int32_t a_x, std::int32_t a_y, float a_defaultHeight, LandRecord& a_land)
	{
		auto* file = SeekLand(a_world, a_x, a_y);
		if (!file)
			return false;
		a_land.heights.fill(a_defaultHeight);
		a_land.normals.fill({ 0, 0, 127 });
		a_land.colors.fill({ 255, 255, 255 });
		a_land.quads = {};
		a_land.brokenLayers = false;

		// DATA names the parts the record holds; the engine skips the others.
		constexpr std::uint32_t kGeometry = 1, kColors = 2, kTextures = 4;
		std::uint32_t parts = 0;
		// Weights belong to the layer chunk before them.
		std::optional<LayerChunk> layer;
		ForEachChunk(file, [&](std::uint32_t a_type) {
			switch (a_type) {
			case FourCC("DATA"):
				parts = LoadChunk<std::uint32_t>(file);
				break;
			case FourCC("VHGT"):
				if (parts & kGeometry) {
					const auto data = LoadChunk<HeightChunk>(file);
					float row = data.offset;
					float height = 0.0f;
					for (std::size_t i = 0; i < kLandCellVertices; ++i) {
						height = static_cast<float>(data.deltas[i]) + (i % kLandCellSide ? height : row);
						if (i % kLandCellSide == 0)
							row = height;
						// The engine drops the fraction before the scale.
						a_land.heights[i] = static_cast<float>(8 * static_cast<std::int32_t>(height));
					}
				}
				break;
			case FourCC("VNML"):
				if (parts & kGeometry)
					a_land.normals = LoadChunk<decltype(a_land.normals)>(file);
				break;
			case FourCC("VCLR"):
				if (parts & kColors)
					a_land.colors = LoadChunk<decltype(a_land.colors)>(file);
				break;
			case FourCC("BTXT"):
				if (parts & kTextures) {
					auto data = LoadChunk<LayerChunk>(file);
					if (data.quad >= a_land.quads.size())
						break;
					RE::TESForm::AddCompileIndex(data.texture, file);
					a_land.quads[data.quad].base = data.texture;
				}
				break;
			case FourCC("ATXT"):
				if (parts & kTextures) {
					auto data = LoadChunk<LayerChunk>(file);
					if (data.layer >= kLandQuadLayers) {
						data.layer = kLandQuadLayers - 1;
						a_land.brokenLayers = true;
					}
					layer.reset();
					if (data.quad >= a_land.quads.size())
						break;
					if (data.texture)
						RE::TESForm::AddCompileIndex(data.texture, file);
					a_land.quads[data.quad].layers[data.layer] = data.texture;
					layer = data;
				}
				break;
			case FourCC("VTXT"):
				if ((parts & kTextures) && layer) {
					const auto size = file->actualChunkSize;
					if (size % sizeof(WeightEntry) != 0) {
						a_land.brokenLayers = true;
					} else {
						std::vector<WeightEntry> entries(size / sizeof(WeightEntry));
						if (!entries.empty())
							(void)file->GetChunkData(entries.data(), size);
						auto& weights = a_land.quads[layer->quad].weights;
						for (const auto& entry : entries) {
							if (entry.vertex < kLandQuadVertices)
								weights[entry.vertex][layer->layer] = ToLandWeight(entry.opacity);
						}
					}
				}
				if (parts & kTextures)
					layer.reset();
				break;
			default:
				break;
			}
		});
		return true;
	}

	bool CellReader::HasReferences(const WorldFiles& a_world, std::int32_t a_x, std::int32_t a_y)
	{
		return std::ranges::any_of(a_world.files, [&](RE::TESFile* a_file) {
			if (!Seek(a_file, a_world.world, a_x, a_y))
				return false;
			const auto& form = a_file->currentform;
			while (a_file->NextForm(true)) {
				if (form.form == kGroup) {
					const auto type = static_cast<GroupType>(form.formID);
					if (type != GroupType::kCellChildren && type != GroupType::kPersistentChildren && type != GroupType::kTemporaryChildren)
						return false;
				} else if (form.form != FourCC("LAND") && form.form != FourCC("NAVM")) {
					return form.form != kCell;
				}
			}
			return false;
		});
	}
}
