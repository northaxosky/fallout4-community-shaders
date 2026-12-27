#include "MaterialFile.h"

#include "Format/PbrJson.h"
#include "Format/PbrValidation.h"
#include "Utils/AtomicFile.h"

#include "RE/B/BSResource.h"
#include "RE/B/BSResource_Stream.h"

#include <filesystem>
#include <system_error>

namespace cs::features::true_pbr
{
	std::optional<std::expected<std::string, std::string>> ReadMaterialFile(const std::string& a_path)
	{
		using RE::BSResource::ErrorCode;
		RE::BSTSmartPointer<RE::BSResource::Stream> stream;
		if (RE::BSResource::GetOrCreateStream(a_path.c_str(), stream) != ErrorCode::kNone || !stream)
			return std::nullopt;
		if (stream->DoOpen() != ErrorCode::kNone)
			return std::unexpected("the file cannot be opened");
		std::string text(stream->totalSize, '\0');
		std::uint64_t read = 0;
		const auto error = stream->DoRead(text.data(), text.size(), read);
		stream->DoClose();
		if (error != ErrorCode::kNone || read != text.size())
			return std::unexpected("the file cannot be read");
		return text;
	}

	std::expected<void, std::string> SaveMaterialFile(const std::string& a_canonicalName, const PbrMaterial& a_loaded, const PbrMaterial& a_edited)
	{
		const auto path = "Data\\" + a_canonicalName;
		const auto text = ReadMaterialFile(path);
		if (!text)
			return std::unexpected("the file no longer exists");
		if (!*text)
			return std::unexpected(text->error());
		const auto edited = EncodeJsonMaterial(**text, a_loaded, a_edited);
		if (!edited)
			return std::unexpected(edited.error());

		// The file can hold newer values that rule out the edit.
		auto seed = a_loaded;
		seed.featureFlags = 0;
		if (const auto validation = Validate((*DecodeJsonMaterial(*edited, seed))->material); !validation.errors.empty())
			return std::unexpected(validation.errors.front());

		const std::filesystem::path target(path);
		std::error_code ec;
		std::filesystem::create_directories(target.parent_path(), ec);
		if (ec || !util::WriteFileAtomically(target, *edited))
			return std::unexpected("the loose file cannot be written");
		return {};
	}
}
