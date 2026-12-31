#include "Materials/MaterialFile.h"

#include "Utils/AtomicFile.h"

#include "RE/B/BSResource.h"
#include "RE/B/BSResource_Stream.h"

#include <filesystem>
#include <system_error>

namespace cs::materials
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

	std::expected<void, std::string> WriteMaterialFile(const std::string& a_path, std::string_view a_text)
	{
		const std::filesystem::path target(a_path);
		std::error_code ec;
		std::filesystem::create_directories(target.parent_path(), ec);
		if (ec || !util::WriteFileAtomically(target, a_text))
			return std::unexpected("the loose file cannot be written");
		return {};
	}
}
