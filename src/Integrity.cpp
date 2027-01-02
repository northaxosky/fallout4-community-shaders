#include "Integrity.h"

#include "Log.h"
#include "Utils/CSSha256.h"
#include "Utils/CSUtil.h"
#include "Utils/ShaderInclude.h"

#include "ShaderManifest.h"

#include <atomic>
#include <iterator>
#include <thread>

namespace cs::integrity
{
	namespace
	{
		auto* L = log::Get("cs.integrity");

		std::atomic<const Report*> finished{ nullptr };

		Report CheckShaders()
		{
			Report report;
			sha256::Sha256InitOnce();
			const std::filesystem::path root(util::kDefaultShaderRoot);
			for (const auto& file : kShaderFiles) {
				const auto path = root / file.path;
				std::error_code ec;
				// FO4: one package holds every feature, so a missing file is damage.
				if (!std::filesystem::exists(path, ec)) {
					report.missing.push_back(file.path);
					continue;
				}
				sha256::Sha256Result hash;
				std::uint64_t length = 0;
				if (!sha256::Sha256ComputeFile(path, hash, length)) {
					L->warn("Could not read shader file {}", file.path);
					continue;
				}
				if (sha256::Sha256ToHex(hash) != file.sha256)
					report.changed.push_back(file.path);
			}
			return report;
		}

		void Run()
		{
			static Report report;
			try {
				report = CheckShaders();
				L->info("Checked {} shader files: {} changed, {} missing", std::size(kShaderFiles), report.changed.size(), report.missing.size());
				for (const auto path : report.changed)
					L->warn("Shader file differs from this version: {}", path);
				for (const auto path : report.missing)
					L->warn("Shader file is missing: {}", path);
				finished.store(&report, std::memory_order_release);
			} catch (...) {
				L->error("Shader file check failed: {}", util::CurrentExceptionMessage());
			}
		}
	}

	void Start()
	{
		std::thread(Run).detach();
	}

	const Report* GetReport() noexcept { return finished.load(std::memory_order_acquire); }
}
