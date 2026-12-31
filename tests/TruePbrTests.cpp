#include "Check.h"
#include "Format/PbrJson.h"
#include "MaterialRegistry.h"
#include "Utils/AtomicFile.h"

#include <bit>
#include <cmath>
#include <filesystem>
#include <format>
#include <fstream>
#include <limits>
#include <sstream>
#include <thread>

// Fixtures come from the generator beside them; see its first line.
namespace
{
	using namespace cs::features::true_pbr;

	std::string ReadFile(const std::filesystem::path& a_path)
	{
		std::ifstream file(a_path, std::ios::binary);
		return { std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>() };
	}

	// What the engine parses from the generator's vanilla keys.
	PbrMaterial VanillaSeed()
	{
		PbrMaterial seed;
		seed.tileFlags = 3;
		seed.uvScale = { 1.0f, 1.0f };
		seed.blendSource = 6;
		seed.blendDestination = 7;
		seed.alphaTestRef = 128;
		seed.emitEnabled = true;
		seed.emittanceColor = { 1.0f, 1.0f, 1.0f };
		seed.textures[static_cast<std::size_t>(PbrTexture::kBaseColor)] = "textures\\architecture\\rock_d.dds";
		seed.textures[static_cast<std::size_t>(PbrTexture::kNormal)] = "textures\\architecture\\rock_n.dds";
		return seed;
	}

	std::string Hex(float a_value)
	{
		return std::format("{:08x}", std::bit_cast<std::uint32_t>(a_value));
	}

	template <class Range>
	std::string Hex(const Range& a_values)
	{
		std::string text;
		for (const auto value : a_values)
			text += (text.empty() ? "" : ",") + Hex(value);
		return text;
	}

	std::vector<std::string> Describe(const PbrMaterial& m, const std::vector<std::string>& a_unknown)
	{
		std::vector<std::string> cells{
			std::format("tileFlags={}", m.tileFlags),
			"uvOffset=" + Hex(m.uvOffset),
			"uvScale=" + Hex(m.uvScale),
			"alpha=" + Hex(m.alpha),
			std::format("blend={}/{}/{}", m.alphaBlend, m.blendSource, m.blendDestination),
			std::format("alphaTestRef={}", m.alphaTestRef),
			std::format("alphaTest={}", static_cast<int>(m.alphaTest)),
			std::format("refraction={}", static_cast<int>(m.refraction)),
			std::format("refractionFalloff={}", static_cast<int>(m.refractionFalloff)),
			"refractionPower=" + Hex(m.refractionPower),
			std::format("modelSpaceNormals={}", static_cast<int>(m.modelSpaceNormals)),
			std::format("emitEnabled={}", static_cast<int>(m.emitEnabled)),
			"emittanceColor=" + Hex(m.emittanceColor),
			"emittanceMult=" + Hex(m.emittanceMult),
			std::format("externalEmittance={}", static_cast<int>(m.externalEmittance)),
		};
		for (std::size_t slot = 0; slot < kTextureSlots.size(); ++slot)
			cells.push_back(std::format("{}={}", kTextureSlots[slot].name, m.textures[slot]));
		cells.push_back(std::format("version={}", m.version));
		cells.push_back(std::format("featureFlags={}", m.featureFlags));
		cells.push_back(std::format("fuzzRoughnessTexture={}", static_cast<int>(m.fuzzRoughnessTexture)));
		cells.push_back("parameters=" + Hex(m.parameters));
		std::string keys;
		for (const auto& key : a_unknown)
			keys += (keys.empty() ? "" : ",") + key;
		cells.push_back("unknownKeys=" + (keys.empty() ? "-" : keys));
		return cells;
	}

	struct Row
	{
		std::string file;
		std::string state;  // ok, reject or none
		std::size_t warnings;
		std::string error;
		std::vector<std::string> cells;
	};

	std::vector<Row> ReadExpected(const std::filesystem::path& a_directory)
	{
		std::vector<Row> rows;
		std::ifstream file(a_directory / "expected.tsv");
		for (std::string line; std::getline(file, line);) {
			std::vector<std::string> fields;
			std::stringstream stream(line);
			for (std::string field; std::getline(stream, field, '\t');)
				fields.push_back(field);
			if (fields.size() < 4)
				continue;
			rows.push_back({ fields[0], fields[1], std::stoull(fields[2]), fields[3], { fields.begin() + 4, fields.end() } });
		}
		return rows;
	}

	struct Outcome
	{
		bool found;
		std::expected<Ingested, Rejection> result;
		std::vector<std::string> unknown;
	};

	Outcome Load(MaterialRegistry& a_registry, std::string_view a_name, std::string_view a_text)
	{
		auto decoded = DecodeJsonMaterial(a_text, VanillaSeed());
		if (!decoded)
			return { false, std::unexpected(Rejection{}), {} };
		if (!*decoded)
			return { true, std::unexpected(Rejection{ { decoded->error() } }), {} };
		return { true, a_registry.Ingest(a_name, std::move((*decoded)->material)), std::move((*decoded)->unknown) };
	}

	std::string Stem(const std::string& a_file)
	{
		return "materials\\test\\" + a_file;
	}

	void TestFixtures(const std::filesystem::path& a_directory)
	{
		const auto rows = ReadExpected(a_directory);
		CHECK(!rows.empty());
		MaterialRegistry registry;
		for (const auto& row : rows) {
			const auto text = ReadFile(a_directory / row.file);
			CHECK_MSG(!text.empty() && text.front() == '{', row.file + " must start with {");
			auto loaded = Load(registry, Stem(row.file), text);
			if (row.state == "none") {
				CHECK_MSG(!loaded.found, row.file + " has no TruePBR object");
				continue;
			}
			CHECK_MSG(loaded.found, row.file + " has a TruePBR object");
			if (row.state == "reject") {
				CHECK_MSG(!loaded.result, row.file + " should be rejected");
				if (loaded.result || row.error == "-")
					continue;
				const auto& errors = loaded.result.error().errors;
				CHECK_MSG(errors.size() == 1, row.file + " should break exactly one rule");
				if (errors.size() == 1)
					CHECK_MSG(errors[0].starts_with(row.error), row.file + ": " + errors[0]);
				continue;
			}
			CHECK_MSG(loaded.result, row.file + " should be accepted");
			if (!loaded.result)
				continue;
			CHECK_MSG(loaded.result->warnings.size() == row.warnings, row.file + " warnings");
			const auto actual = Describe(loaded.result->record->material, loaded.unknown);
			CHECK_MSG(actual == row.cells, row.file + " differs from the reference reader");
			if (actual != row.cells)
				for (std::size_t i = 0; i < std::min(actual.size(), row.cells.size()); ++i)
					if (actual[i] != row.cells[i])
						std::cerr << "  " << actual[i] << " != " << row.cells[i] << '\n';
		}
	}

	// One bad number or switch conflict keeps the material PBR, as upstream.
	void TestLenientValues()
	{
		MaterialRegistry registry;
		const auto load = [&](std::string_view a_features, std::string_view a_parameters) {
			const auto name = std::format("materials\\lenient{}.bgsm", registry.Count());
			const auto text = std::format(R"({{ "TruePBR": {{ "textures": {{ "rmaos": "pbr\\a.dds" }}, "features": {{ {} }}, "parameters": {{ {} }} }} }})", a_features, a_parameters);
			auto loaded = Load(registry, name, text);
			CHECK_MSG(loaded.result, text);
			return loaded.result ? std::pair{ loaded.result->record->material, loaded.result->warnings.size() } : std::pair{ PbrMaterial{}, std::size_t{ 0 } };
		};

		const auto [numbers, numberWarnings] = load("", R"("subsurfaceBalance": -1, "thinSurfaceBackRoughnessScale": 9, "roughnessScale": -2, "specularLevel": 1e39)");
		CHECK(numberWarnings == 4);
		CHECK(numbers.parameters[ParameterIndex("subsurfaceBalance")] == 0.0f);
		CHECK(numbers.parameters[ParameterIndex("thinSurfaceBackRoughnessScale")] == 3.0f);
		CHECK(numbers.parameters[ParameterIndex("roughnessScale")] == -2.0f);
		CHECK(numbers.parameters[ParameterIndex("specularLevel")] == std::numeric_limits<float>::max());

		const auto [coat, coatWarnings] = load(R"("twoLayer": true, "coloredCoat": true, "hairMarschner": true, "fuzz": true, "foliage": true)", "");
		CHECK(coat.featureFlags == (feature::kTwoLayer | feature::kColoredCoat) && coatWarnings == 3);
		const auto [hair, hairWarnings] = load(R"("hairMarschner": true, "subsurface": true, "coatNormal": true)", "");
		CHECK(hair.featureFlags == feature::kHairMarschner && hairWarnings == 2);
		const auto [fuzz, fuzzWarnings] = load(R"("fuzz": true, "glint": true, "subsurface": true, "foliage": true)", "");
		CHECK(fuzz.featureFlags == (feature::kFuzz | feature::kSubsurface | feature::kFoliage) && fuzzWarnings == 1);
	}

	void TestPalette()
	{
		auto vanilla = VanillaSeed();
		vanilla.textures[static_cast<std::size_t>(PbrTexture::kPalette)] = "rock_grad.dds";
		MaterialRegistry registry;
		const auto palette = [&](std::string_view a_textures) {
			auto decoded = DecodeJsonMaterial(std::format(R"({{ "TruePBR": {{ "textures": {{ "rmaos": "pbr\\a.dds"{} }} }} }})", a_textures), vanilla);
			const auto name = std::format("materials\\palette{}.bgsm", registry.Count());
			const auto loaded = registry.Ingest(name, std::move((*decoded)->material));
			return loaded->record->material.Texture(PbrTexture::kPalette);
		};
		CHECK(palette("") == "rock_grad.dds");
		CHECK(palette(R"(, "baseColor": "pbr\\a_color.dds")").empty());
		CHECK(palette(R"(, "palette": "pbr\\a_grad.dds", "baseColor": "pbr\\a_gray.dds")") == "pbr\\a_grad.dds");
		vanilla.modelSpaceNormals = true;
		CHECK(palette("").empty());
	}

	void TestIdentity(const std::filesystem::path& a_directory)
	{
		const auto text = ReadFile(a_directory / "minimal.bgsm");

		// Every spelling, including the build path, names one record.
		MaterialRegistry registry;
		RecordId id = 0;
		for (const auto* spelling : { "DATA\\MATERIALS\\Test\\Rock.BGSM", "Data/Materials/test/rock.bgsm", "C:\\Build\\Data\\Materials\\TEST\\rock.bgsm", "materials\\test\\rock.bgsm" }) {
			const auto name = CanonicalName(spelling);
			CHECK(name && *name == "materials\\test\\rock.bgsm");
			const auto loaded = Load(registry, *name, text);
			CHECK(loaded.result);
			if (!loaded.result)
				continue;
			if (id == 0)
				id = loaded.result->record->id;
			CHECK(loaded.result->record->id == id);
		}
		CHECK(registry.Count() == 1);
		CHECK(registry.Find("MATERIALS\\TEST\\ROCK.BGSM") == registry.Get(id));
		CHECK(!CanonicalName("textures\\rock.dds"));

		// An edited file keeps the published record and its id.
		const auto changed = Load(registry, "materials\\test\\rock.bgsm", ReadFile(a_directory / "nondefault.bgsm"));
		CHECK(changed.result && changed.result->outcome == IngestOutcome::kChangedOnDisk);
		CHECK(changed.result && changed.result->record->id == id);
		CHECK(registry.Get(id)->material.uvScale[0] == 1.0f);

		// A rejected edit of a published file leaves it alone.
		CHECK(!Load(registry, "materials\\test\\rock.bgsm", ReadFile(a_directory / "invalid" / "missing_rmaos.bgsm")).result);
		CHECK(registry.Count() == 1 && registry.Get(id));
	}

	void TestConcurrentIngest(const std::filesystem::path& a_directory)
	{
		const auto text = ReadFile(a_directory / "minimal.bgsm");
		for (int round = 0; round < 5; ++round) {
			MaterialRegistry registry;
			std::array<RecordId, 8> ids{};
			std::vector<std::jthread> threads;
			for (std::size_t i = 0; i < ids.size(); ++i)
				threads.emplace_back([&, i] {
					const auto name = CanonicalName(i % 2 ? "Data\\Materials\\a.bgsm" : "C:\\Build\\Data\\MATERIALS\\a.bgsm");
					if (const auto loaded = Load(registry, *name, text); loaded.result)
						ids[i] = loaded.result->record->id;
				});
			threads.clear();
			CHECK(registry.Count() == 1);
			CHECK(std::ranges::all_of(ids, [&](RecordId a_id) { return a_id == ids[0] && a_id != 0; }));
		}
	}

	// Every parameter moved to another valid value, and two switches flipped.
	PbrMaterial Edited(const PbrMaterial& a_material)
	{
		auto edited = a_material;
		for (std::size_t i = 0; i < kParameterCount; ++i) {
			const auto& parameter = *ParameterAt(i).parameter;
			const auto low = std::max(parameter.min, -1.0f), high = std::min(parameter.max, 3.0f);
			edited.parameters[i] = std::lerp(low, high, 0.1f + 0.013f * static_cast<float>(i));
		}
		edited.featureFlags ^= feature::kGlint | feature::kThinSurface;
		return edited;
	}

	// The save path rewrites an author's file: values stick, the rest stays.
	void TestSave(const std::filesystem::path& a_directory)
	{
		const auto target = std::filesystem::temp_directory_path() / "fo4cs_truepbr_save.bgsm";
		for (const auto& row : ReadExpected(a_directory)) {
			if (row.state != "ok")
				continue;
			const auto text = ReadFile(a_directory / row.file);
			const auto original = DecodeJsonMaterial(text, {});
			const auto edited = Edited((*original)->material);
			const auto encoded = EncodeJsonMaterial(text, (*original)->material, edited);
			CHECK_MSG(encoded, row.file + " encodes");
			if (!encoded)
				continue;
			CHECK(cs::util::WriteFileAtomically(target, text) && cs::util::WriteFileAtomically(target, *encoded));
			const auto saved = ReadFile(target);
			const auto read = DecodeJsonMaterial(saved, {});
			CHECK_MSG(read && *read && (*read)->material == edited && (*read)->unknown == (*original)->unknown, row.file + " reads back the edit");
			const auto vanillaKeys = text.find("sWrinklesTexture");
			CHECK_MSG(saved.substr(0, vanillaKeys) == text.substr(0, vanillaKeys), row.file + " keeps the vanilla keys");
			CHECK_MSG(EncodeJsonMaterial(saved, edited, edited) == saved, row.file + " without changes keeps every byte");
		}
		CHECK(!std::filesystem::exists(std::filesystem::path(target) += L".tmp"));
		std::error_code ec;
		std::filesystem::remove(target, ec);

		// Comments, spacing, escapes, unknown keys and a missing group.
		const std::string text =
			"{ // vanilla\r\n  \"fAlpha\": 1.0, \"sNote\": \"a\\\\b \\\"c\\\"\",\r\n  \"truepbr\": { /* mine */ \"version\": 2,\r\n"
			"    \"features\": {},\r\n    \"parameters\": { \"roughnessScale\" : 1e0 , \"coatColor\":[ 1, 1 ,1 ],\"other\": [ 1 ] } // end\r\n  }\r\n}\r\n";
		const std::string expected =
			"{ // vanilla\r\n  \"fAlpha\": 1.0, \"sNote\": \"a\\\\b \\\"c\\\"\",\r\n  \"truepbr\": { /* mine */ \"version\": 2,\r\n"
			"    \"features\": {\"glint\": true},\r\n    \"parameters\": { \"glintParameters\": {\"screenSpaceScale\":2.5}, \"roughnessScale\" : 0.7 , \"coatColor\":[1,0.04,1],\"other\": [ 1 ] } // end\r\n  }\r\n}\r\n";
		const auto loaded = (*DecodeJsonMaterial(text, {}))->material;
		auto edited = loaded;
		edited.featureFlags = feature::kGlint;
		edited.parameters[ParameterIndex("roughnessScale")] = 0.7f;
		edited.parameters[ParameterIndex("coatColor") + 1] = 0.04f;
		edited.parameters[ParameterIndex("screenSpaceScale")] = 2.5f;
		CHECK(EncodeJsonMaterial(text, loaded, edited) == expected);

		// Values the author changed on disk after the load survive the save.
		const std::string newer = R"({ "TruePBR": { "features": { "fuzz": true }, "parameters": { "roughnessScale": 1, "fuzzWeight": 0.6, "coatColor": [1, 0.5, 1] } } })";
		auto rougher = loaded;
		rougher.parameters[ParameterIndex("roughnessScale")] = 0.7f;
		CHECK(EncodeJsonMaterial(newer, loaded, rougher) == R"({ "TruePBR": { "features": { "fuzz": true }, "parameters": { "roughnessScale": 0.7, "fuzzWeight": 0.6, "coatColor": [1, 0.5, 1] } } })");

		CHECK(!EncodeJsonMaterial("{ \"fAlpha\": 1 }", {}, {}));
	}
}

void RunTruePbrTests(const std::filesystem::path& a_directory)
{
	TestFixtures(a_directory);
	TestLenientValues();
	TestPalette();
	TestIdentity(a_directory);
	TestConcurrentIngest(a_directory);
	TestSave(a_directory);
}
