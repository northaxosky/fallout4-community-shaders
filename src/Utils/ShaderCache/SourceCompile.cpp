#ifndef NOMINMAX
#	define NOMINMAX
#endif

#include "Utils/ShaderCache/SourceCompile.h"
#include "Utils/ShaderBytecodeInfo.h"

#include "Utils/ShaderCache/DigestCodec.h"
#include "Utils/ShaderCache/CacheRecord.h"
#include "Utils/ShaderCache/CacheStorage.h"
#include "Utils/ShaderInclude.h"

#include <algorithm>
#include <d3dcompiler.h>
#include <memory>
#include <string_view>
#include <system_error>
#include <unordered_map>
#include <utility>
#include <wrl/client.h>

namespace cs::shader_cache
{
	namespace
	{
		class TracingIncludeHandler final : public ID3DInclude
		{
		public:
			TracingIncludeHandler(
				const void* a_rootData,
				std::string a_rootLocator,
				const std::vector<std::filesystem::path>& a_includeRoots,
				DependencyManifest& a_manifest) :
				_rootData(a_rootData),
				_rootLocator(std::move(a_rootLocator)),
				_includeRoots(a_includeRoots),
				_manifest(&a_manifest)
			{}
			HRESULT STDMETHODCALLTYPE Open(
				D3D_INCLUDE_TYPE a_includeType,
				LPCSTR a_fileName,
				LPCVOID a_parentData,
				LPCVOID* a_data,
				UINT* a_bytes) override
			{
				if (!a_fileName || !a_data || !a_bytes)
					return E_INVALIDARG;

				*a_data = nullptr;
				*a_bytes = 0;

				// never unwind through d3dcompiler
				try {
					IncludeResolution resolution;
					resolution.kind = a_includeType == D3D_INCLUDE_SYSTEM ? IncludeKind::kSystem : IncludeKind::kLocal;
					resolution.requestedName = a_fileName;
					resolution.parentLocator = _rootLocator;

					if (a_parentData && a_parentData != _rootData) {
						const auto parent = _openedFiles.find(a_parentData);
						if (parent != _openedFiles.end()) {
							resolution.parentLocator = parent->second.locator;
						}
					}

					// preserve the compiler's native include encoding
					const std::filesystem::path requested(resolution.requestedName);
					return Resolve(requested, resolution, a_data, a_bytes);
				} catch (...) {
					*a_data = nullptr;
					*a_bytes = 0;
					return E_FAIL;
				}
			}

			HRESULT STDMETHODCALLTYPE Close(LPCVOID a_data) override
			{
				if (a_data == _rootData)
					return S_OK;
				try {
					const auto file = _openedFiles.find(a_data);
					if (file == _openedFiles.end())
						return E_FAIL;
					_openedFiles.erase(file);
					return S_OK;
				} catch (...) {
					return E_FAIL;
				}
			}

		private:
			struct OpenedFile
			{
				std::unique_ptr<std::uint8_t[]> buffer;
				std::string locator;
			};

			HRESULT Resolve(
				const std::filesystem::path& a_requested,
				IncludeResolution& a_resolution,
				LPCVOID* a_data,
				UINT* a_bytes)
			{
				std::vector<std::filesystem::path> candidates;
				candidates.reserve(_includeRoots.size());
				const auto addCandidate = [&candidates](std::filesystem::path a_candidate) {
					if (std::ranges::find(candidates, a_candidate) == candidates.end())
						candidates.push_back(std::move(a_candidate));
				};
				for (const auto& root : _includeRoots)
					addCandidate(util::ResolveShaderInclude(root, a_requested));

				std::vector<std::uint8_t> bytes;
				for (const auto& candidate : candidates) {
					auto locator = EncodeLocator(candidate);
					IncludeProbe probe;
					probe.path = locator;

					const auto status = ReadFileBytes(candidate, kMaxSourceBytes, bytes);
					if (status == FileReadStatus::kMissing) {
						probe.status = ProbeStatus::kMissing;
						a_resolution.probes.push_back(std::move(probe));
						continue;
					}
					if (status != FileReadStatus::kOk) {
						probe.status = ProbeStatus::kReadFailed;
						a_resolution.probes.push_back(std::move(probe));
						_manifest->includes.push_back(std::move(a_resolution));
						return E_FAIL;
					}

					// hash exactly what the compiler receives
					probe.status = ProbeStatus::kSuccess;
					probe.contentDigest = sha256::Sha256Compute(bytes.data(), bytes.size());
					probe.contentLength = bytes.size();
					a_resolution.probes.push_back(std::move(probe));

					auto buffer =
						std::make_unique<std::uint8_t[]>(std::max<std::size_t>(bytes.size(), 1));
					std::ranges::copy(bytes, buffer.get());
					auto* data = buffer.get();

					const auto [file, inserted] = _openedFiles.emplace(
						static_cast<LPCVOID>(data),
						OpenedFile{
							std::move(buffer),
							std::move(locator) });
					if (!inserted) {
						_manifest->includes.push_back(std::move(a_resolution));
						return E_FAIL;
					}

					*a_data = file->first;
					*a_bytes = static_cast<UINT>(bytes.size());
					_manifest->includes.push_back(std::move(a_resolution));
					return S_OK;
				}

				_manifest->includes.push_back(std::move(a_resolution));
				return E_FAIL;
			}

			const void* _rootData;
			std::string _rootLocator;
			std::vector<std::filesystem::path> _includeRoots;
			DependencyManifest* _manifest;
			std::unordered_map<LPCVOID, OpenedFile> _openedFiles;
		};

		std::string ExtractText(ID3DBlob* a_blob)
		{
			std::string text;
			if (!a_blob)
				return text;
			const auto* data = static_cast<const char*>(a_blob->GetBufferPointer());
			const auto size = a_blob->GetBufferSize();
			if (data && size != 0) {
				text.assign(data, size);
				while (!text.empty() && text.back() == '\0')
					text.pop_back();
			}
			return text;
		}

		std::vector<D3D_SHADER_MACRO> BuildMacros(const ShaderRecipe& a_recipe)
		{
			std::vector<D3D_SHADER_MACRO> macros;
			macros.reserve(a_recipe.defines.size() + 1);
			for (const auto& [name, value] : a_recipe.defines)
				macros.push_back({ name.c_str(), value.c_str() });
			macros.push_back({ nullptr, nullptr });
			return macros;
		}

		// Debug info embeds the original files, so those compiles bypass the text.
		bool EmbedsSource(const ShaderRecipe& a_recipe)
		{
			return (a_recipe.flags1 & D3DCOMPILE_DEBUG) != 0;
		}

		// Line numbers and blank lines do not reach optimized bytecode.
		std::string StripLineLayout(std::string_view a_text)
		{
			std::string stripped;
			stripped.reserve(a_text.size());
			while (!a_text.empty()) {
				const auto end = a_text.find('\n');
				auto line = a_text.substr(0, end);
				a_text.remove_prefix(end == a_text.npos ? a_text.size() : end + 1);
				line = line.substr(0, line.find_last_not_of(" \t\r") + 1);
				if (line.empty() || line.starts_with("#line"))
					continue;
				stripped.append(line).push_back('\n');
			}
			return stripped;
		}
	}

	PreprocessedSource PreprocessSource(const ShaderRecipe& a_recipe)
	{
		PreprocessedSource outcome;

		auto& rootBytes = outcome.root;
		switch (ReadFileBytes(a_recipe.source, kMaxSourceBytes, rootBytes)) {
		case FileReadStatus::kOk:
			break;
		case FileReadStatus::kMissing:
			outcome.error = "Shader source missing";
			return outcome;
		default:
			outcome.error = "Shader source unreadable";
			return outcome;
		}
		if (rootBytes.empty()) {
			outcome.error = "Shader source is empty";
			return outcome;
		}

		outcome.manifest.rootLocator = EncodeLocator(a_recipe.source);
		outcome.manifest.rootDigest =
			sha256::Sha256Compute(rootBytes.data(), rootBytes.size());
		outcome.manifest.rootLength = rootBytes.size();

		const auto macros = BuildMacros(a_recipe);
		TracingIncludeHandler handler(
			rootBytes.data(),
			outcome.manifest.rootLocator,
			a_recipe.includeRoots,
			outcome.manifest);

		Microsoft::WRL::ComPtr<ID3DBlob> text;
		Microsoft::WRL::ComPtr<ID3DBlob> errors;
		const HRESULT result = D3DPreprocess(
			rootBytes.data(),
			rootBytes.size(),
			outcome.manifest.rootLocator.c_str(),
			macros.data(),
			&handler,
			text.GetAddressOf(),
			errors.GetAddressOf());
		if (FAILED(result) || !text) {
			outcome.error = ExtractText(errors.Get());
			if (outcome.error.empty())
				outcome.error = "Unknown preprocessor error";
			return outcome;
		}

		outcome.text = ExtractText(text.Get());
		outcome.succeeded = true;
		return outcome;
	}

	sha256::Sha256Result ComputeContentDigest(
		const ShaderRecipe& a_recipe,
		const PreprocessedSource& a_source,
		const CompilerIdentity& a_identity)
	{
		std::vector<std::uint8_t> bytes;
		ByteWriter writer(bytes);
		writer.Text("FO4CS.shader-content");
		if (EmbedsSource(a_recipe)) {
			std::vector<std::uint8_t> manifest;
			if (!SerializeDependencyManifest(a_source.manifest, manifest))
				return {};
			writer.Text(a_source.text);
			writer.Bytes(manifest.data(), manifest.size());
		} else {
			writer.Text(StripLineLayout(a_source.text));
		}
		writer.Text(a_recipe.entryPoint);
		writer.Text(a_recipe.profile);
		writer.U32(a_recipe.flags1);
		writer.U32(a_recipe.flags2);
		writer.U64(a_identity.moduleLength);
		WriteDigest(writer, a_identity.moduleDigest);
		return sha256::Sha256Compute(bytes.data(), bytes.size());
	}

	SourceCompileOutcome CompileSource(const ShaderRecipe& a_recipe, const PreprocessedSource& a_source)
	{
		SourceCompileOutcome outcome;
		if (!a_source.succeeded) {
			outcome.error = a_source.error;
			return outcome;
		}

		const auto macros = BuildMacros(a_recipe);
		DependencyManifest replayed;
		TracingIncludeHandler handler(
			a_source.root.data(),
			a_source.manifest.rootLocator,
			a_recipe.includeRoots,
			replayed);

		Microsoft::WRL::ComPtr<ID3DBlob> blob;
		Microsoft::WRL::ComPtr<ID3DBlob> errors;
		const auto compile = [&](bool a_original) {
			return D3DCompile(
				a_original ? static_cast<const void*>(a_source.root.data()) : a_source.text.data(),
				a_original ? a_source.root.size() : a_source.text.size(),
				a_source.manifest.rootLocator.c_str(),
				a_original ? macros.data() : nullptr,
				a_original ? &handler : nullptr,
				a_recipe.entryPoint.c_str(),
				a_recipe.profile.c_str(),
				a_recipe.flags1,
				a_recipe.flags2,
				blob.ReleaseAndGetAddressOf(),
				errors.ReleaseAndGetAddressOf());
		};
		const bool embeds = EmbedsSource(a_recipe);
		HRESULT result = compile(embeds);
		// Expanded text shifts the columns that errors report.
		if (FAILED(result) && !embeds)
			result = compile(true);

		outcome.error = ExtractText(errors.Get());
		if (FAILED(result) || !blob || blob->GetBufferSize() == 0) {
			if (outcome.error.empty())
				outcome.error = "Unknown error";
			return outcome;
		}

		const auto* payload = static_cast<const std::uint8_t*>(blob->GetBufferPointer());
		auto info = util::InspectShaderBytecode({ payload, blob->GetBufferSize() });
		if (!info.slotError.empty()) {
			outcome.error = std::move(info.slotError);
			return outcome;
		}
		outcome.samplers = info.samplers;
		outcome.bytecode.assign(payload, payload + blob->GetBufferSize());
		outcome.succeeded = true;
		outcome.error.clear();
		return outcome;
	}

	SourceCompileOutcome CompileSource(const ShaderRecipe& a_recipe)
	{
		return CompileSource(a_recipe, PreprocessSource(a_recipe));
	}
}
