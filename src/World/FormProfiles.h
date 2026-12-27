#pragma once

#include "Settings/FeatureConfig.h"
#include "Settings/SettingsMetadata.h"
#include "Settings/SettingsSchema.h"

#include <optional>
#include <string>
#include <string_view>

#include <toml++/toml.hpp>

namespace cs::profiles
{
	inline constexpr std::string_view kEnabledKey = "__enabled";

	struct EntryFlags
	{
		bool enabled = false;
	};

	inline constexpr settings::Schema kEntryFlags{
		std::tuple{ settings::Field{ kEnabledKey, "Apply this entry's overrides.", &EntryFlags::enabled } }
	};

	// A feature's overrides for one form type, keyed by engine::FormKey.
	class Profiles
	{
	public:
		virtual ~Profiles() = default;

		// The TOML table name under [features.<key>].
		virtual std::string_view Table() const = 0;
		// The overridable variables, in registration order.
		virtual settings::SchemaView Variables() const = 0;
		// The fields one entry may hold.
		settings::SchemaView Entry() const
		{
			auto fields = Variables();
			fields.push_back(settings::MakeSchemaView(kEntryFlags).front());
			return fields;
		}
		// True when the form has an enabled override.
		virtual bool IsActive(std::string_view a_form) const = 0;
		// The form's `__enabled` flag and overridden variables, as written to TOML.
		virtual std::optional<toml::table> Get(std::string_view a_form) const = 0;
		// Applies live; a null profile restores any shipped entry.
		virtual bool Set(std::string_view a_form, const toml::table* a_profile, std::string& a_error) = 0;
		// Every override that differs from the shipped ones, as written to TOML.
		virtual toml::table Serialize() const = 0;
	};

	// Persists the feature's overrides to their table.
	feature_config::WriteResult Save(std::string_view a_featureKey, const Profiles& a_profiles);
}
