#include "World/FormProfiles.h"

#include <array>

namespace cs::profiles
{
	feature_config::WriteResult Save(std::string_view a_featureKey, const Profiles& a_profiles)
	{
		const std::array path{ std::string_view("features"), a_featureKey, a_profiles.Table() };
		return feature_config::UpdateOwnedSettings(path, a_profiles.Serialize());
	}
}
