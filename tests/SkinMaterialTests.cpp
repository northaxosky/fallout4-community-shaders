#include "Check.h"
#include "SkinMaterial.h"

#include <format>
#include <string>
#include <string_view>

namespace
{
	using namespace cs::features::skin;

	std::string File(std::string_view a_parameters, std::string_view a_textures = "", std::string_view a_version = "1")
	{
		return std::format(R"({{ "format": "CommunityShaders.SkinMaterial", "version": {}, "parameters": {{ {} }}, "textures": {{ {} }} }})", a_version, a_parameters, a_textures);
	}

	void TestUpstreamFile()
	{
		// The example of upstream's material document, with a comment.
		const auto material = ParseMaterial(R"({
			"format": "CommunityShaders.SkinMaterial",
			"version": 1,
			// Unknown members and comments are allowed.
			"parameters": { "Roughness": 0.62, "Fuzz": 0.8, "DetailEnabled": false },
			"textures": { "controls": "textures/myskin/femalebody_rfaos.dds", "detail": "Data/Textures/MySkin/pores_n.dds", "wet": "" },
			"authoredFor": { "size": 22369748, "hash": "9c1f0b6a2d3e4f50" }
		})");
		CHECK(material);
		if (!material)
			return;
		const Settings common{ .Roughness = 0.1f, .Reflectance = 0.05f };
		const auto settings = material->Over(common);
		CHECK(settings.Roughness == 0.62f && settings.Fuzz == 0.8f && !settings.DetailEnabled);
		CHECK(settings.Reflectance == common.Reflectance);
		CHECK(material->textures[0] == "textures\\myskin\\femalebody_rfaos.dds" && !material->textures[1] && material->textures[2] == "textures\\myskin\\pores_n.dds");

		// A save keeps what the editor does not know.
		const auto saved = EncodeMaterial(File("\"Fuzz\": 1").insert(1, "\"authoredFor\": 5,"), *material);
		CHECK(saved && saved->contains("authoredFor") && ParseMaterial(*saved) == material);
	}

	// One good value never survives beside a fault.
	void TestWrongFiles()
	{
		constexpr std::string_view good = "\"Roughness\": 0.5";
		const auto rejected = [&](const std::string& a_text) { return !ParseMaterial(a_text); };
		CHECK(!rejected(File(good)));
		CHECK(rejected(""));
		CHECK(rejected("[]"));
		CHECK(rejected(File(good).substr(1)));
		CHECK(rejected(File(good, "", "2")));
		CHECK(rejected(R"({ "version": 1, "parameters": { "Roughness": 0.5 } })"));
		CHECK(rejected(File("\"Roughness\": 0.5, \"Rougness\": 0.5")));
		CHECK(rejected(File("\"Roughness\": 0.5, \"Fuzz\": 2.01")));
		CHECK(rejected(File("\"Roughness\": 0.5, \"Fuzz\": \"1\"")));
		CHECK(rejected(File("\"Roughness\": 0.5, \"DetailEnabled\": 0.5")));
		CHECK(rejected(File(good, "\"skin\": \"textures/a.dds\"")));
		CHECK(rejected(File(good, "\"controls\": 1")));
		CHECK(rejected(File(good, "\"controls\": \"textures/../a.dds\"")));
		CHECK(rejected(File(good, "\"controls\": \"meshes/a.dds\"")));
		CHECK(rejected(File(good, "\"controls\": \"textures/a.png\"")));
	}

	void TestCharacterFile()
	{
		const auto file = [](std::string_view a_target, std::string_view a_all, std::string_view a_materials) {
			return std::format(R"({{ "format": "CommunityShaders.SkinCharacter", "version": 1, "target": "{}", "name": "x", "all": {{ {} }}, "materials": {{ {} }} }})", a_target, a_all, a_materials);
		};
		const auto character = ParseCharacter(file("0x01002F1E~Fallout4.esm", R"("parameters": { "Fuzz": 0.6, "Roughness": 0.3 })",
			R"("textures/a/head_n.dds": { "parameters": { "Roughness": 0.9 }, "textures": { "wet": "" } })"));
		CHECK(character && character->target == "0x2f1e~fallout4.esm" && character->materials.contains("textures\\a\\head_n.csskin.json"));
		if (!character)
			return;
		// The page, the texture's file, the character, then its texture entry.
		const auto below = ParseMaterial(File("\"Roughness\": 0.1, \"Fuzz\": 0.1, \"FuzzF0\": 0.2", "\"wet\": \"textures/w.dds\", \"controls\": \"textures/c.dds\""));
		const auto composed = below->With(character->all).With(character->materials.begin()->second);
		const auto settings = composed.Over(Settings{ .SSSAmount = 0.5f });
		CHECK(settings.Roughness == 0.9f && settings.Fuzz == 0.6f && settings.FuzzF0 == 0.2f && settings.SSSAmount == 0.5f);
		CHECK(composed.textures[0] == "textures\\c.dds" && composed.textures[1] == "");

		// The editor writes what it read, the emptied texture included.
		const auto saved = EncodeCharacter(file("player", "", "").insert(1, "\"note\": 5,"), *character);
		CHECK(saved && saved->contains("note") && ParseCharacter(*saved) == character);
		CHECK(!EncodeCharacter("{", *character));

		CHECK(ParseCharacter(file(" Player ", "", ""))->target == "player");
		CHECK(!ParseCharacter(File("\"Roughness\": 0.5")));
		CHECK(!ParseCharacter(file("Piper", "", "")));
		CHECK(!ParseCharacter(file("player", R"("textures": { "wet": "textures/w.dds" })", "")));
		CHECK(!ParseCharacter(file("player", "", R"("meshes/a.nif": {})")));
		CHECK(!ParseCharacter(file("player", R"("parameters": { "Fuzz": 0.6 })", R"("textures/a.dds": { "parameters": { "Fuzz": 9 } })")));
	}

	void TestFileNames()
	{
		constexpr std::string_view expected = "textures\\actors\\character\\basehumanfemale\\basefemalehead_n.csskin.json";
		CHECK(MaterialFileName("Actors\\Character\\BaseHumanFemale\\BaseFemaleHead_n.dds") == expected);
		CHECK(MaterialFileName("data/textures/actors/character/basehumanfemale/basefemalehead_n.dds") == expected);
		CHECK(!MaterialFileName(""));
	}
}

void RunSkinMaterialTests()
{
	TestUpstreamFile();
	TestWrongFiles();
	TestCharacterFile();
	TestFileNames();
}
