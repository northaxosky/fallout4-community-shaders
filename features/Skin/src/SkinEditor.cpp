#include "SkinEditor.h"

#include "Log.h"
#include "Menu/Section.h"
#include "Menu/SettingWidgets.h"
#include "SkinSurfaces.h"
#include "Utils/PathUtf8.h"

#include "RE/A/Actor.h"

#include <algorithm>
#include <format>
#include <functional>
#include <map>
#include <numeric>
#include <ranges>
#include <string_view>
#include <utility>

namespace cs::features::skin
{
	namespace
	{
		auto* L = cs::log::Get("cs.feature.skin");

		// Runs of kParameters.
		struct Group
		{
			const char* title;
			std::size_t count;
		};
		constexpr std::array kGroups{ Group{ "Surface", 10 }, Group{ "Fuzz", 3 }, Group{ "Light and Scattering", 4 }, Group{ "Detail", 4 }, Group{ "Wetness", 1 } };
		static_assert(std::ranges::fold_left(kGroups, std::size_t{}, [](std::size_t a_sum, const Group& a_group) { return a_sum + a_group.count; }) == kParameters.size());

		struct TextureLabel
		{
			const char* label;
			const char* help;
		};
		constexpr std::array<TextureLabel, kTextureCount> kTextureLabels{ {
			{ "Controls", "Red roughness, green fuzz, blue ambient occlusion, alpha specular." },
			{ "Wet", "A normal map for wet skin. Its alpha is how much water stays." },
			{ "Detail", "A tiled normal map for pores. Its alpha is the strength." },
			{ "Thickness", "White lets light through, black blocks it." },
		} };

		RE::Actor* ActorOf(RE::TESFormID a_id)
		{
			auto* form = RE::TESForm::GetFormByID(a_id);
			return form ? form->As<RE::Actor>() : nullptr;
		}

		std::string NameOf(RE::TESFormID a_id)
		{
			auto* actor = ActorOf(a_id);
			const char* name = actor ? actor->GetDisplayFullName() : nullptr;
			return name && *name ? std::string(name) : std::string("Unnamed");
		}

		// The last part of a skin texture's path, without its extension.
		std::string ShortName(const std::string& a_file)
		{
			const auto texture = TextureOf(a_file);
			const auto start = texture.rfind('\\') + 1;
			return texture.substr(start, texture.rfind('.') - start);
		}

		std::size_t CountValues(const Material& a_material)
		{
			const auto set = [](const auto& a_value) { return a_value.has_value(); };
			return static_cast<std::size_t>(std::ranges::count_if(a_material.parameters, set) + std::ranges::count_if(a_material.textures, set));
		}
	}

	void SkinEditor::DrawFiles()
	{
		const auto& characters = _library.Characters();
		ui::DrawStatusText(L, std::format("{} material files loaded, {} rejected. {} character files.", _library.FileCount(), _library.Rejected(), characters.Count()), dmui::TextTone::kInherit);
		for (const auto& problem : characters.Problems())
			ui::DrawStatusText(L, problem, dmui::TextTone::kWarning);
		if (ui::DrawButtonField({ "skin-editor-reload", { .label = "Skin files", .help = "Reads all files again, after you changed one outside the game." } }, "Reload")) {
			_library.Reload();
			_surfaces.Refresh();
		}
	}

	std::vector<std::string> SkinEditor::DrawPerson(const std::optional<host::WorldView>& a_view)
	{
		std::map<RE::TESFormID, std::vector<std::string>> people;
		for (auto& shown : _surfaces.Shown()) {
			if (ActorOf(shown.actor))
				people[shown.actor].push_back(std::move(shown.file));
		}
		if (!people.contains(_person))
			_person = 0;

		std::vector<dmui::ChoiceOption<RE::TESFormID>> options;
		if (_person == 0)
			options.push_back({ 0, people.empty() ? "Nobody in view" : "Pick a person", "none", true });
		std::map<std::string, std::size_t> uses;
		for (const auto id : people | std::views::keys)
			++uses[NameOf(id)];
		for (const auto id : people | std::views::keys) {
			auto name = NameOf(id);
			// The form ID tells two people of one name apart.
			if (uses[name] > 1)
				name += std::format(" ({:08X})", id);
			options.push_back({ id, std::move(name), std::format("{:08X}", id), true });
		}
		if (const auto pick = ui::PickChoice<RE::TESFormID>({ "skin-editor-person", { .label = "Person", .help = "Or click someone in the game around this window." } }, _person, options))
			_person = *pick;

		if (a_view) {
			const auto* clicked = a_view->FindClicked(people | std::views::keys, [](RE::TESFormID a_id) {
				const auto* model = ActorOf(a_id)->Get3D();
				return model ? std::optional(model->worldBound.center) : std::nullopt;
			});
			if (clicked)
				_person = *clicked;
		}
		if (_person == 0)
			return {};
		_personName = NameOf(_person);
		_target = SkinCharacters::TargetOf(ActorOf(_person));
		return people[_person];
	}

	void SkinEditor::DrawTextures(const std::vector<std::string>& a_files)
	{
		if (!std::ranges::contains(a_files, _file))
			_file = a_files.front();
		if (!dmui::ui::BeginTable("skin-editor-textures", 2, dmui::ui::TableFlags::kRowBg | dmui::ui::TableFlags::kSizingStretchProp | dmui::ui::TableFlags::kBordersInnerV))
			return;
		dmui::ui::TableSetupColumn("Skin Texture");
		dmui::ui::TableSetupColumn("Values Set");
		dmui::ui::TableHeadersRow();
		for (const auto& file : a_files) {
			dmui::ui::TableNextRow();
			static_cast<void>(dmui::ui::TableNextColumn());
			if (dmui::ui::Selectable(std::format("{}##{}", ShortName(file), file).c_str(), file == _file, dmui::ui::SelectableFlags::kSpanAllColumns))
				_file = file;
			ui::Tooltip([&] { return TextureOf(file); });
			static_cast<void>(dmui::ui::TableNextColumn());
			const auto layers = GetLayers(file);
			dmui::ui::Text("%zu", std::transform_reduce(layers.begin(), layers.end(), std::size_t{}, std::plus{}, &CountValues));
		}
		dmui::ui::EndTable();
	}

	void SkinEditor::DrawLayer()
	{
		if (_target.empty()) {
			_layer = Layer::kTexture;
			dmui::ui::TextDisabled("This person has no record of their own. Only the texture can be changed.");
		}
		const std::array options{
			dmui::ChoiceOption<Layer>{ Layer::kTexture, "Everyone, this texture", "texture", true },
			dmui::ChoiceOption<Layer>{ Layer::kPerson, std::format("{}, all skin", _personName), "person", !_target.empty() },
			dmui::ChoiceOption<Layer>{ Layer::kPersonTexture, std::format("{}, this texture", _personName), "person-texture", !_target.empty() }
		};
		if (const auto pick = ui::PickChoice<Layer>({ "skin-editor-layer", { .label = "Applies to", .help = "The texture on one person wins, then all skin of that person, then the texture on everyone." } }, _layer, options))
			_layer = *pick;
		const auto path = _layer == Layer::kTexture ? SkinLibrary::File(_file) : util::PathToUtf8(_library.Characters().File(_target));
		ui::DrawStatusText(L, "Saves to " + path, dmui::TextTone::kMuted);
	}

	SkinEditor::Layers SkinEditor::GetLayers(const std::string& a_file) const
	{
		Layers layers{ _library.Shown(a_file) };
		if (const auto character = _library.Characters().Shown(_target); !_target.empty()) {
			layers[1] = character.all;
			if (const auto entry = character.materials.find(a_file); entry != character.materials.end())
				layers[2] = entry->second;
		}
		return layers;
	}

	std::string SkinEditor::LayerName(std::size_t a_layer) const
	{
		return a_layer == 0 ? std::string("this texture on everyone") : a_layer == 1 ? std::format("all skin of {}", _personName) :
		                                                                               std::format("this texture on {}", _personName);
	}

	std::string SkinEditor::SourceOf(const std::array<bool, kLayerCount>& a_has, std::string_view a_unset) const
	{
		const auto current = static_cast<std::size_t>(_layer);
		for (std::size_t i = kLayerCount - 1; i > current; --i) {
			if (a_has[i])
				return std::format("The value for {} wins over this one.", LayerName(i));
		}
		if (a_has[current])
			return "Set here.";
		for (std::size_t i = current; i-- > 0;) {
			if (a_has[i])
				return std::format("Comes from {}.", LayerName(i));
		}
		return std::string{ a_unset };
	}

	ui::EditResult SkinEditor::DrawParameter(std::size_t a_index, const Layers& a_layers, const Material& a_below, Material& a_material)
	{
		const auto& parameter = kParameters[a_index];
		auto& own = a_material.parameters[a_index];
		std::array<bool, kLayerCount> has{};
		std::ranges::transform(a_layers, has.begin(), [&](const Material& a_layer) { return a_layer.parameters[a_index].has_value(); });
		const auto id = std::format("skin-editor-{}", parameter.key);
		const auto help = std::format("{} {}", parameter.help, SourceOf(has, "Comes from the Advanced Skin page."));
		const ui::FieldSpec spec{ id, { .label = parameter.label, .help = help, .format = parameter.range.max <= 0.1f ? "%.4f" : "%.3f", .flags = dmui::ui::SliderFlags::kAlwaysClamp } };
		float value = own.value_or(parameter.Get(a_below.Over(_common)));
		return ui::DrawField(
			spec, own.has_value(),
			[&](const char* a_label) {
				ui::EditResult result;
				if (parameter.toggle) {
					bool enabled = value != 0.0f;
					result = ui::EditControl(a_label, spec, enabled, {});
					value = enabled ? 1.0f : 0.0f;
				} else {
					result = ui::EditControl(a_label, spec, value, parameter.range);
				}
				if (result.changed)
					own = value;
				return result;
			},
			[&] { own.reset(); });
	}

	ui::EditResult SkinEditor::DrawTexture(std::size_t a_index, const Layers& a_layers, const Material& a_below, Material& a_material)
	{
		auto& own = a_material.textures[a_index];
		std::array<bool, kLayerCount> has{};
		std::ranges::transform(a_layers, has.begin(), [&](const Material& a_layer) { return a_layer.textures[a_index].has_value(); });
		// The file is part of the id, so unfinished text stays with its texture.
		const auto id = std::format("skin-editor-{}-{}", kTextureNames[a_index], _file);
		const auto help = std::format("{} {}", kTextureLabels[a_index].help, SourceOf(has, "Not set."));
		auto path = own.value_or(a_below.textures[a_index].value_or(""));
		return ui::DrawField(
			{ id, { .label = kTextureLabels[a_index].label, .help = help } }, own.has_value(),
			[&](const char* a_label) {
				const auto result = _picker.DrawPath(a_label, path);
				if (!result.changed)
					return result;
				auto texture = TexturePath(path);
				if (!texture) {
					ui::EditSession::Report({ false, texture.error() });
					return ui::EditResult{};
				}
				// Below the material file there is no texture to take away.
				if (texture->empty() && _layer == Layer::kTexture)
					own.reset();
				else
					own = *std::move(texture);
				return result;
			},
			[&] { own.reset(); });
	}

	ui::EditResult SkinEditor::DrawCopy(Material& a_material)
	{
		return ui::DrawActionField({ "skin-editor-copy", { .label = "Copy values from", .help = "Copies the numbers another file sets. Textures fit one skin texture and stay." } }, [&](const char* a_label) {
			if (!dmui::ui::BeginCombo(a_label, "Pick a texture or person")) {
				_search.clear();
				return ui::EditResult{};
			}
			static_cast<void>(host::HostClient::Get().Client().DrawSearchInput("##skin-editor-copy-search", "Search", _search));
			bool copied = false;
			bool any = false;
			const auto row = [&](const std::string& a_name, const std::string& a_id, const Material& a_source) {
				if (std::ranges::none_of(a_source.parameters, [](const auto& a_value) { return a_value.has_value(); }))
					return;
				any = true;
				if (!dmui::ContainsFolded(a_name, _search))
					return;
				if (dmui::ui::Selectable(std::format("{}##{}", a_name, a_id).c_str(), false)) {
					a_material = a_material.With({ .parameters = a_source.parameters });
					copied = true;
				}
				ui::Tooltip([&] { return a_id; });
			};
			for (const auto& character : _library.Characters().All()) {
				const auto& name = character.name.empty() ? character.target : character.name;
				row(name, character.target, character.all);
				for (const auto& [file, material] : character.materials)
					row(std::format("{}, {}", name, ShortName(file)), std::format("{}, {}", character.target, TextureOf(file)), material);
			}
			const auto& records = _library.Records();
			for (std::size_t i = 0; i < records.Count(); ++i) {
				if (const auto* record = records.Get(static_cast<RecordId>(records.First() + i)); record && SkinLibrary::IsFile(*record))
					row(ShortName(record->name), TextureOf(record->name), _library.Shown(record->name));
			}
			if (!any)
				dmui::ui::TextDisabled("No file sets a value yet.");
			dmui::ui::EndCombo();
			return ui::EditResult{ copied, copied };
		});
	}

	void SkinEditor::DrawValues(ui::EditSession& a_edits)
	{
		const auto layers = GetLayers(_file);
		const auto current = static_cast<std::size_t>(_layer);
		Material below;
		for (std::size_t i = 0; i < current; ++i)
			below = below.With(layers[i]);
		auto material = layers[current];

		ui::EditResult edit;
		const auto add = [&](ui::EditResult a_edit) {
			edit.changed |= a_edit.changed;
			edit.completed |= a_edit.completed;
		};
		add(DrawCopy(material));
		std::size_t next = 0;
		for (const auto& group : kGroups) {
			const auto first = std::exchange(next, next + group.count);
			const auto own = std::ranges::count_if(std::span(material.parameters).subspan(first, group.count), [](const auto& a_value) { return a_value.has_value(); });
			const ui::Section section{ std::format("skin-editor-{}", group.title).c_str(), group.title,
				ui::Collapsible{ .count = static_cast<std::size_t>(own), .expandedByDefault = first == 0, .framed = false } };
			for (std::size_t i = first; section && i < next; ++i)
				add(DrawParameter(i, layers, below, material));
		}
		const auto own = std::ranges::count_if(material.textures, [](const auto& a_value) { return a_value.has_value(); });
		if (const ui::Section section{ "skin-editor-maps", "Textures", ui::Collapsible{ .count = static_cast<std::size_t>(own), .expandedByDefault = true, .framed = false } }; section) {
			if (_layer == Layer::kPerson)
				dmui::ui::TextDisabled("A map fits one skin texture. Pick another choice in Applies to.");
			else
				for (std::size_t i = 0; i < kTextureCount; ++i)
					add(DrawTexture(i, layers, below, material));
		}
		_picker.DrawList();
		Update(edit, material, a_edits);
	}

	void SkinEditor::Update(ui::EditResult a_edit, const Material& a_material, ui::EditSession& a_edits)
	{
		if (_layer == Layer::kTexture) {
			a_edits.Update(
				_file, a_edit,
				[&](std::string&) {
					_library.Preview(_file, a_material);
					// The characters that add their layers to this file follow.
					_surfaces.Refresh();
					return true;
				},
				[this, file = _file] {
					return ui::EditSession::Commit<Material>(
						ShortName(file), [this, file] { return _library.Saved(file); },
						[this, file](const Material& a_saved) { _surfaces.Refresh(); return _library.Save(file, a_saved); }, _library.Shown(file));
				});
			return;
		}
		a_edits.Update(
			_target, a_edit,
			[&](std::string&) {
				auto character = _library.Characters().Shown(_target);
				if (character.name.empty())
					character.name = _personName;
				(_layer == Layer::kPerson ? character.all : character.materials[_file]) = a_material;
				_library.Characters().Preview(std::move(character));
				_surfaces.Refresh();
				return true;
			},
			[this, target = _target] {
				const auto shown = _library.Characters().Shown(target);
				return ui::EditSession::Commit<Character>(
					"Skin of " + shown.name, [this, target] { return _library.Characters().Saved(target); },
					[this](const Character& a_saved) { _surfaces.Refresh(); return _library.Characters().Save(a_saved); }, shown);
			});
	}

	void SkinEditor::Draw(const std::optional<host::WorldView>& a_view, ui::EditSession& a_edits)
	{
		std::vector<std::string> files;
		if (const ui::Section section{ "skin-editor-selection", "Person and Skin" }; section) {
			files = DrawPerson(a_view);
			if (!files.empty()) {
				DrawTextures(files);
				DrawLayer();
			}
		}
		if (!files.empty()) {
			if (const ui::Section section{ "skin-editor-values", "Values" }; section) {
				// An active slider must not carry over to another texture or layer.
				dmui::ui::PushID(std::format("{}{}{}", _target, _file, static_cast<std::size_t>(_layer)).c_str());
				DrawValues(a_edits);
				dmui::ui::PopID();
			}
		}
		if (const ui::Section section{ "skin-editor-files", "Files" }; section)
			DrawFiles();
	}
}
