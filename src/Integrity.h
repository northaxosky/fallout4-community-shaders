#pragma once

#include <cstddef>
#include <string_view>
#include <vector>

// Compares the installed shader files with the ones this build packages.
namespace cs::integrity
{
	struct ShaderFile
	{
		// Relative to the shader root, with forward slashes.
		std::string_view path;
		// Lowercase hex.
		std::string_view sha256;
	};

	struct Report
	{
		std::vector<std::string_view> changed;
		std::vector<std::string_view> missing;
	};

	// Starts the check on a background thread. Call once.
	void Start();

	// Null while the check runs.
	const Report* GetReport() noexcept;
}
