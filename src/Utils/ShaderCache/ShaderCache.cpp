#include "Utils/ShaderCache/ShaderCache.h"

#include "Utils/ShaderBytecodeInfo.h"
#include "Utils/ShaderCache/CacheStorage.h"
#include "Utils/ShaderCache/CompilerIdentity.h"
#include "Utils/ShaderCache/SourceCompile.h"

#include <array>
#include <atomic>
#include <chrono>
#include <mutex>
#include <span>
#include <utility>

namespace cs::shader_cache
{
	namespace
	{
		std::atomic<std::uint64_t> g_hit{ 0 };
		std::atomic<std::uint64_t> g_absent{ 0 };
		std::atomic<std::uint64_t> g_stale{ 0 };
		std::atomic<std::uint64_t> g_rejected{ 0 };
		std::atomic<std::uint64_t> g_reused{ 0 };
		std::atomic<std::uint64_t> g_written{ 0 };
		std::atomic<std::uint64_t> g_maxBytes{ 0 };
		std::atomic<std::uint64_t> g_bytesSinceTrim{ 0 };
		std::mutex g_trimMutex;

		void TrimAfterWrite(const std::filesystem::path& a_cacheRoot, std::uint64_t a_bytes)
		{
			const auto cap = g_maxBytes.load(std::memory_order_relaxed);
			if (!cap || g_bytesSinceTrim.fetch_add(a_bytes, std::memory_order_relaxed) + a_bytes < cap / 16)
				return;
			const std::unique_lock lock(g_trimMutex, std::try_to_lock);
			if (!lock.owns_lock())
				return;
			g_bytesSinceTrim.store(0, std::memory_order_relaxed);
			TrimCacheRecords(a_cacheRoot, cap);
		}

		struct LookupResult
		{
			CacheDisposition disposition = CacheDisposition::kAbsent;
			sha256::Sha256Result contentDigest{};
			std::string note;
		};

		LookupResult Reject(CacheDisposition a_disposition, std::string a_note)
		{
			return { a_disposition, {}, std::move(a_note) };
		}

		void CountDisposition(CacheDisposition a_disposition) noexcept
		{
			switch (a_disposition) {
			case CacheDisposition::kHit:
				g_hit.fetch_add(1, std::memory_order_relaxed);
				break;
			case CacheDisposition::kAbsent:
				g_absent.fetch_add(1, std::memory_order_relaxed);
				break;
			case CacheDisposition::kStale:
				g_stale.fetch_add(1, std::memory_order_relaxed);
				break;
			case CacheDisposition::kRejected:
				g_rejected.fetch_add(1, std::memory_order_relaxed);
				break;
			default:
				break;
			}
		}

		// Trim ranks by mtime; a day of slack avoids a metadata write per hit.
		void TouchRecord(const std::filesystem::path& a_path)
		{
			constexpr auto kTouchInterval = std::chrono::hours(24);
			std::error_code error;
			const auto now = std::filesystem::file_time_type::clock::now();
			const auto written = std::filesystem::last_write_time(a_path, error);
			if (error || now - written >= kTouchInterval)
				std::filesystem::last_write_time(a_path, now, error);
		}

		// Every recipe that expands to one text shares this file.
		bool LoadBytecode(
			const std::filesystem::path& a_path,
			const sha256::Sha256Result& a_contentDigest,
			ShaderCacheOutcome& a_outcome)
		{
			std::vector<std::uint8_t> bytes;
			std::vector<std::uint8_t> bytecode;
			if (ReadFileBytes(a_path, kMaxRecordBytes, bytes) != FileReadStatus::kOk ||
				ParseShaderBytecode(bytes, a_contentDigest, bytecode) != RecordStatus::kOk)
				return false;
			// Slot rules are not in the content key, so hits are rechecked.
			auto info = util::InspectShaderBytecode(bytecode);
			if (!info.slotError.empty())
				return false;
			TouchRecord(a_path);
			a_outcome.succeeded = true;
			a_outcome.origin = CompileOrigin::kCacheHit;
			a_outcome.bytecode = std::move(bytecode);
			a_outcome.samplers = info.samplers;
			return true;
		}

		// One thread compiles a text; the others wait and then load it.
		std::mutex& ContentMutex(const sha256::Sha256Result& a_contentDigest)
		{
			static std::array<std::mutex, 256> mutexes;
			return mutexes[a_contentDigest.bytes[0]];
		}

		LookupResult LookUpRecord(
			const std::filesystem::path& a_recordPath,
			const ShaderRecipe& a_recipe,
			std::span<const std::uint8_t> a_recipeBytes,
			const sha256::Sha256Result& a_logicalDigest,
			RevalidationContext* a_context)
		{
			std::vector<std::uint8_t> bytes;
			const auto readStatus = ReadFileBytes(a_recordPath, kMaxRecordBytes, bytes);
			if (readStatus == FileReadStatus::kMissing)
				return Reject(CacheDisposition::kAbsent, {});
			if (readStatus != FileReadStatus::kOk)
				return Reject(CacheDisposition::kRejected, "record unreadable");

			ShaderCacheRecord record;
			const auto status = ParseShaderCacheRecord(bytes, record);
			if (status != RecordStatus::kOk)
				return Reject(CacheDisposition::kRejected, DescribeRecordStatus(status));

			// path match alone does not authenticate the request
			if (record.logicalDigest != a_logicalDigest)
				return Reject(CacheDisposition::kRejected, "logical digest mismatch");
			if (record.stage != a_recipe.stage)
				return Reject(CacheDisposition::kRejected, "stage mismatch");
			if (record.profile != a_recipe.profile)
				return Reject(CacheDisposition::kRejected, "profile mismatch");
			if (record.manifest.rootLocator != EncodeLocator(a_recipe.source))
				return Reject(CacheDisposition::kRejected, "source locator mismatch");

			const auto revalidation =
				RevalidateDependencyManifest(record.manifest, a_context);
			if (!revalidation.Valid()) {
				return Reject(
					CacheDisposition::kStale,
					std::string(DescribeRevalidation(revalidation.status)) + " (" + revalidation.detail + ")");
			}

			if (ComputeFullRecipeDigest(a_recipeBytes, record.dependencyDigest) != record.recipeDigest) {
				return Reject(CacheDisposition::kRejected, "recipe digest mismatch");
			}

			LookupResult hit;
			hit.disposition = CacheDisposition::kHit;
			hit.contentDigest = record.contentDigest;
			TouchRecord(a_recordPath);
			return hit;
		}

		RecordWriteStatus WriteCacheFile(
			const std::filesystem::path& a_cacheRoot,
			const std::filesystem::path& a_path,
			std::span<const std::uint8_t> a_bytes,
			ShaderCacheOutcome& a_outcome) noexcept
		{
			std::string error;
			const auto status = WriteRecord(a_path, a_bytes, error);
			if (status == RecordWriteStatus::kWritten)
				TrimAfterWrite(a_cacheRoot, a_bytes.size());
			else
				a_outcome.cacheNote = std::move(error);
			return status;
		}

		void PublishRecord(
			const std::filesystem::path& a_cacheRoot,
			const ShaderRecipe& a_recipe,
			const sha256::Sha256Result& a_logicalDigest,
			std::span<const std::uint8_t> a_recipeBytes,
			const DependencyManifest& a_manifest,
			const sha256::Sha256Result& a_contentDigest,
			ShaderCacheOutcome& a_outcome) noexcept
		{
			try {
				std::vector<std::uint8_t> manifestBytes;
				if (!SerializeDependencyManifest(a_manifest, manifestBytes)) {
					a_outcome.cacheNote = "manifest cannot be serialized";
					return;
				}

				ShaderCacheRecord record;
				record.logicalDigest = a_logicalDigest;
				record.dependencyDigest =
					sha256::Sha256Compute(manifestBytes.data(), manifestBytes.size());
				record.recipeDigest =
					ComputeFullRecipeDigest(a_recipeBytes, record.dependencyDigest);
				if (sha256::Sha256IsZero(record.dependencyDigest) || sha256::Sha256IsZero(record.recipeDigest)) {
					a_outcome.cacheNote = "record digest unavailable";
					return;
				}
				record.contentDigest = a_contentDigest;
				record.stage = a_recipe.stage;
				record.profile = a_recipe.profile;
				record.manifest = a_manifest;

				std::vector<std::uint8_t> recordBytes;
				if (!SerializeShaderCacheRecord(record, recordBytes)) {
					a_outcome.cacheNote = "record exceeds serialization limits";
					return;
				}
				if (WriteCacheFile(a_cacheRoot, a_outcome.recordPath, recordBytes, a_outcome) == RecordWriteStatus::kWritten) {
					a_outcome.recordWritten = true;
					g_written.fetch_add(1, std::memory_order_relaxed);
				}
			} catch (...) {
				a_outcome.cacheNote = "record publication failed";
			}
		}

		// False when no later recipe can load it, so no record may point at it.
		bool PublishBytecode(
			const std::filesystem::path& a_cacheRoot,
			const std::filesystem::path& a_path,
			const sha256::Sha256Result& a_contentDigest,
			ShaderCacheOutcome& a_outcome) noexcept
		{
			try {
				std::vector<std::uint8_t> bytes;
				if (SerializeShaderBytecode(a_contentDigest, a_outcome.bytecode, bytes))
					return WriteCacheFile(a_cacheRoot, a_path, bytes, a_outcome) != RecordWriteStatus::kFailed;
				a_outcome.cacheNote = "bytecode exceeds serialization limits";
			} catch (...) {
				a_outcome.cacheNote = "bytecode publication failed";
			}
			return false;
		}
	}

	const char* DescribeDisposition(CacheDisposition a_disposition) noexcept
	{
		switch (a_disposition) {
		case CacheDisposition::kHit:
			return "hit";
		case CacheDisposition::kNoCompilerIdentity:
			return "no compiler identity";
		case CacheDisposition::kAbsent:
			return "absent";
		case CacheDisposition::kRejected:
			return "rejected";
		case CacheDisposition::kStale:
			return "stale";
		case CacheDisposition::kBypassed:
			return "bypassed";
		}
		return "unknown";
	}

	void ResetShaderCacheCounters() noexcept
	{
		g_hit.store(0, std::memory_order_relaxed);
		g_absent.store(0, std::memory_order_relaxed);
		g_stale.store(0, std::memory_order_relaxed);
		g_rejected.store(0, std::memory_order_relaxed);
		g_reused.store(0, std::memory_order_relaxed);
		g_written.store(0, std::memory_order_relaxed);
	}

	ShaderCacheCounters GetShaderCacheCounters() noexcept
	{
		return {
			g_hit.load(std::memory_order_relaxed),
			g_absent.load(std::memory_order_relaxed),
			g_stale.load(std::memory_order_relaxed),
			g_rejected.load(std::memory_order_relaxed),
			g_reused.load(std::memory_order_relaxed),
			g_written.load(std::memory_order_relaxed)
		};
	}

	void SetShaderCacheMaxBytes(std::uint64_t a_maxBytes) noexcept
	{
		g_maxBytes.store(a_maxBytes, std::memory_order_relaxed);
		g_bytesSinceTrim.store(0, std::memory_order_relaxed);
	}

	std::string DescribeCacheOutcome(const ShaderCacheOutcome& a_outcome)
	{
		std::string description =
			DescribeDisposition(a_outcome.disposition);
		if (!a_outcome.cacheNote.empty())
			description += " (" + a_outcome.cacheNote + ")";
		return description;
	}

	ShaderCacheOutcome LoadOrCompileShader(
		const ShaderRecipe& a_recipe,
		const ShaderCacheOptions& a_options,
		CacheMode a_mode)
	{
		ShaderCacheOutcome outcome;
		try {
			const auto cacheRoot = a_options.cacheRoot.empty() ? DefaultCacheRoot() : a_options.cacheRoot;
			const auto& identity = GetD3DCompilerIdentity();
			if (!identity.established) {
				outcome.disposition = CacheDisposition::kNoCompilerIdentity;
				outcome.cacheNote = "d3dcompiler identity unavailable";
			}

			std::vector<std::uint8_t> recipeBytes;
			sha256::Sha256Result logicalDigest{};
			bool cacheAvailable = identity.established;
			if (cacheAvailable) {
				recipeBytes = EncodeShaderRecipe(a_recipe, identity);
				logicalDigest = ComputeLogicalDigest(recipeBytes);
				if (sha256::Sha256IsZero(logicalDigest)) {
					cacheAvailable = false;
					outcome.disposition = CacheDisposition::kBypassed;
					outcome.cacheNote = "recipe digest unavailable";
				}
			}
			if (cacheAvailable) {
				outcome.recordPath = BuildRecordPath(
					cacheRoot,
					a_recipe.stage,
					logicalDigest);

				if (a_mode == CacheMode::kReadWrite) {
					LookupResult lookup;
					try {
						lookup = LookUpRecord(
							outcome.recordPath,
							a_recipe,
							recipeBytes,
							logicalDigest,
							a_options.revalidation);
						if (lookup.disposition == CacheDisposition::kHit &&
							!LoadBytecode(BuildRecordPath(cacheRoot, a_recipe.stage, lookup.contentDigest), lookup.contentDigest, outcome))
							lookup = Reject(CacheDisposition::kAbsent, "bytecode unavailable");
					} catch (...) {
						lookup = Reject(
							CacheDisposition::kRejected,
							"record validation failed");
					}
					outcome.disposition = lookup.disposition;
					outcome.cacheNote = std::move(lookup.note);
					CountDisposition(outcome.disposition);
					if (outcome.succeeded) {
						outcome.contentDigest = lookup.contentDigest;
						return outcome;
					}
				} else {
					outcome.disposition = CacheDisposition::kBypassed;
				}
			}

			const auto source = PreprocessSource(a_recipe);
			if (!source.succeeded) {
				outcome.error = source.error;
				return outcome;
			}
			sha256::Sha256Result contentDigest{};
			if (cacheAvailable) {
				contentDigest = outcome.contentDigest = ComputeContentDigest(a_recipe, source, identity);
				if (sha256::Sha256IsZero(contentDigest)) {
					cacheAvailable = false;
					outcome.cacheNote = "content digest unavailable";
				}
			}
			std::filesystem::path bytecodePath;
			std::unique_lock<std::mutex> contentLock;
			if (cacheAvailable) {
				bytecodePath = BuildRecordPath(cacheRoot, a_recipe.stage, contentDigest);
				contentLock = std::unique_lock(ContentMutex(contentDigest));
				if (a_mode == CacheMode::kReadWrite && LoadBytecode(bytecodePath, contentDigest, outcome)) {
					contentLock.unlock();
					g_reused.fetch_add(1, std::memory_order_relaxed);
					PublishRecord(cacheRoot, a_recipe, logicalDigest, recipeBytes, source.manifest, contentDigest, outcome);
					return outcome;
				}
			}

			auto compiled = CompileSource(a_recipe, source);
			if (!compiled.succeeded) {
				outcome.error = std::move(compiled.error);
				return outcome;
			}

			outcome.succeeded = true;
			outcome.origin = CompileOrigin::kFreshCompile;
			outcome.bytecode = std::move(compiled.bytecode);
			outcome.samplers = compiled.samplers;

			// publication failure must not discard compiled bytecode
			if (cacheAvailable && PublishBytecode(cacheRoot, bytecodePath, contentDigest, outcome))
				PublishRecord(cacheRoot, a_recipe, logicalDigest, recipeBytes, source.manifest, contentDigest, outcome);
			return outcome;
		} catch (const std::exception& exception) {
			outcome.succeeded = false;
			outcome.bytecode.clear();
			outcome.error = exception.what();
			return outcome;
		} catch (...) {
			outcome.succeeded = false;
			outcome.bytecode.clear();
			outcome.error = "unexpected shader cache failure";
			return outcome;
		}
	}
}
