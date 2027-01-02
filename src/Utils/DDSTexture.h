#pragma once

#include <d3d11.h>
#include <winrt/base.h>

#include <string_view>

namespace cs::util
{
	// Throws when the file cannot be read or uploaded.
	[[nodiscard]] winrt::com_ptr<ID3D11ShaderResourceView> LoadDDSTexture(ID3D11Device* a_device, const wchar_t* a_path, std::string_view a_name);
}
