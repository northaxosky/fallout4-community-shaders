#include "Host.h"

#include <cmath>

namespace cs::features::effects
{
	namespace fs = std::filesystem;

	fs::path OverridePath(const fs::path& a_user, const fs::path& a_preset)
	{
		if (a_user.empty())
			return {};
		const auto root = a_user / "FO4CommunityShaders/Effects11/Overrides";
		const auto path = a_preset.lexically_normal();
		if (path.empty() || path.has_root_path() || *path.begin() == "..")
			throw std::runtime_error("Expected a game-relative preset folder.");
		if (path == ".")
			return root / "Game.ini";
		if (path == "Data")
			return root / "Data.ini";
		const auto library = path.parent_path().parent_path().filename() == "Effects11" ? "Effects11" : "Presets";
		return root / library / (path.filename().wstring() + L".ini");
	}

	void Control::Store(Ini& a_changes, const std::string& a_file) const
	{
		if (readOnly || hidden || !separation.empty())
			return;
		if (type == D3D_SVT_BOOL) {
			bool value{};
			CheckResult(variable->AsScalar()->GetBool(&value));
			a_changes.Set(a_file, key, value ? "true" : "false");
		} else if (type == D3D_SVT_INT) {
			int value{};
			CheckResult(variable->AsScalar()->GetInt(&value));
			a_changes.Set(a_file, key, std::to_string(value));
		} else {
			Vector values{};
			CheckResult(variable->GetRawValue(values.data(), 0, columns * 4));
			StoreVector(a_changes, a_file, values, 0xF);
		}
	}

	void Control::StoreVector(Ini& a_changes, const std::string& a_section, const Vector& a_values, unsigned a_mask) const
	{
		if (readOnly || hidden || type != D3D_SVT_FLOAT || !a_mask)
			return;
		std::string text;
		for (unsigned i = 0; i < columns; ++i) {
			if (components && !(a_mask & (1u << i)))
				continue;
			if (!std::isfinite(a_values[i]))
				throw std::runtime_error("Expected a finite shader parameter.");
			const auto value = std::format("{}", a_values[i]);
			if (components)
				a_changes.Set(a_section, key + "XYZW"[i], value);
			else
				text += (i ? "," : "") + value;
		}
		if (!components)
			a_changes.Set(a_section, key, text);
	}

	Vector Editor::EditValue(const Control& a_control, const std::string& a_file, const std::string& a_weather) const
	{
		// The effect variable holds a blend for this frame, not an editable endpoint.
		const auto base = a_control.Read(draft, a_file, a_control.base);
		if (a_weather.empty())
			return base;
		const auto local = a_control.Read(weather.at(a_weather).values, a_file, base);
		return a_control.Read(draft, a_weather + "." + a_file, local);
	}

	Editor::Editor(const fs::path& a_root, const fs::path& a_file) :
		root(a_root), file(a_file), source(root / "enbseries.ini")
	{
		if (!file.empty() && fs::is_regular_file(file))
			saved = Ini(file);
		draft = saved;
		const auto folder = root / "enbseries";
		const Ini list(folder / "_weatherlist.ini");
		for (const auto& entry : list.sections) {
			const auto path = WeatherFile(list, entry.first);
			if (!path.empty())
				weather.emplace(entry.first, WeatherEntry{ std::format("{} ({})", path.generic_string(), entry.first), Ini(folder / path) });
		}
	}

	void Editor::ResetWeather(const std::string& a_section)
	{
		if (!weather.contains(a_section))
			return;
		const auto prefix = a_section + ".";
		std::erase_if(draft.sections, [&](const auto& entry) { return entry.first.starts_with(prefix); });
	}

	void Editor::Revert(bool a_defaults)
	{
		draft = a_defaults ? Ini{} : saved;
	}

	void Editor::Reload(ID3D11Device* a_device, const fs::path& a_correction)
	{
		// A rescan can race an editor writing the FX and INI files. Keep the running
		// host and its editable values together until the new shaders compile.
		if (!fs::is_regular_file(root / "enbseries.ini"))
			throw std::runtime_error("Missing enbseries.ini.");
		Editor candidate(root, file);
		candidate.Apply(a_device, a_correction, false);
		*this = std::move(candidate);
	}

	void Editor::Apply(ID3D11Device* a_device, const fs::path& a_correction, bool a_save)
	{
		Ini merged = source;
		merged.Merge(draft);
		std::unique_ptr<Host> replacement;
		if (merged.Active())
			replacement = std::make_unique<Host>(a_device, root, a_correction, draft);
		// Save only after the whole candidate compiles. Swap after the write succeeds.
		if (a_save) {
			auto copy = draft;
			copy.Save(file);
			saved = std::move(copy);
		}
		host = std::move(replacement);
	}
}
