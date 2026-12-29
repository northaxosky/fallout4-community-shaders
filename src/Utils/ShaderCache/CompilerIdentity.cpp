#include "Utils/ShaderCache/CompilerIdentity.h"

#ifndef NOMINMAX
#	define NOMINMAX
#endif
#include <Windows.h>

#include <string>
#include <system_error>
#include <utility>

#include "Utils/ModuleInfo.h"
#include "Utils/PathUtf8.h"

// IAT slot, not &D3DCompile; that names our own thunk
extern "C" void* __imp_D3DCompile;

namespace cs::shader_cache
{
	const char* DescribeCompilerIdentityMechanism(
		CompilerIdentityMechanism a_mechanism) noexcept
	{
		switch (a_mechanism) {
		case CompilerIdentityMechanism::kUnavailable:
			return "unavailable";
		case CompilerIdentityMechanism::kVersionInfo:
			return "version info";
		case CompilerIdentityMechanism::kContentHash:
			return "content hash fallback";
		}
		return "unknown";
	}

	std::string DescribeCompilerIdentityValue(
		const CompilerIdentity& a_identity)
	{
		if (!a_identity.established)
			return "unavailable";
		if (a_identity.mechanism == CompilerIdentityMechanism::kVersionInfo)
			return a_identity.fileVersion.ToString();
		if (a_identity.mechanism == CompilerIdentityMechanism::kContentHash)
			return "sha256:" + sha256::Sha256ToHex(a_identity.moduleDigest);
		return "unavailable";
	}

	std::string DescribeCompilerIdentity(const CompilerIdentity& a_identity)
	{
		if (!a_identity.established)
			return "unavailable";
		return util::PathToUtf8(a_identity.modulePath.filename()) + " " + DescribeCompilerIdentityValue(a_identity);
	}

	CompilerIdentity MakeVersionCompilerIdentity(
		std::filesystem::path a_modulePath,
		std::uint64_t a_moduleLength,
		util::FileVersion a_version)
	{
		CompilerIdentity identity;
		if (a_modulePath.empty() || a_moduleLength == 0)
			return identity;

		const auto version = a_version.ToString();
		const auto material =
			std::string("FO4CS.compiler-version.v1|") + version;
		const auto digest =
			sha256::Sha256Compute(material.data(), material.size());
		if (sha256::Sha256IsZero(digest))
			return identity;

		identity.established = true;
		identity.modulePath = std::move(a_modulePath);
		identity.moduleLength = a_moduleLength;
		identity.moduleDigest = digest;
		identity.mechanism = CompilerIdentityMechanism::kVersionInfo;
		identity.fileVersion = a_version;
		return identity;
	}

	CompilerIdentity ResolveCompilerIdentity(
		const std::filesystem::path& a_modulePath) noexcept
	{
		try {
			std::error_code error;
			auto canonical =
				std::filesystem::weakly_canonical(a_modulePath, error);
			if (error || canonical.empty())
				canonical = a_modulePath;

			const auto length = std::filesystem::file_size(canonical, error);
			if (!error) {
				if (const auto version = util::ReadFileVersion(canonical)) {
					return MakeVersionCompilerIdentity(
						std::move(canonical),
						length,
						*version);
				}
			}

			sha256::Sha256Result digest{};
			std::uint64_t hashedLength = 0;
			if (!sha256::Sha256ComputeFile(
					canonical,
					digest,
					hashedLength) ||
				sha256::Sha256IsZero(digest)) {
				return {};
			}

			CompilerIdentity identity;
			identity.established = true;
			identity.modulePath = std::move(canonical);
			identity.moduleLength = hashedLength;
			identity.moduleDigest = digest;
			identity.mechanism = CompilerIdentityMechanism::kContentHash;
			return identity;
		} catch (...) {
			return {};
		}
	}

	CompilerIdentity ResolveD3DCompilerIdentity() noexcept
	{
		try {
			const auto* address = static_cast<const void*>(__imp_D3DCompile);
			if (!address)
				return {};

			const auto module = util::ModuleFromAddress(address);
			if (!module)
				return {};

			const auto modulePath = util::ModulePath(module);
			if (!modulePath)
				return {};
			return ResolveCompilerIdentity(modulePath->native());
		} catch (...) {
			return {};
		}
	}

	const CompilerIdentity& GetD3DCompilerIdentity() noexcept
	{
		static const CompilerIdentity identity = ResolveD3DCompilerIdentity();
		return identity;
	}
}
