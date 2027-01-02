#include "Utils/DDSTexture.h"

#include "PCH.h"
#include "Render/Annotation.h"

#include <DirectXTex.h>

namespace cs::util
{
	winrt::com_ptr<ID3D11ShaderResourceView> LoadDDSTexture(ID3D11Device* a_device, const wchar_t* a_path, std::string_view a_name)
	{
		DirectX::ScratchImage image;
		DX::ThrowIfFailed(DirectX::LoadFromDDSFile(a_path, DirectX::DDS_FLAGS_NONE, nullptr, image));
		winrt::com_ptr<ID3D11ShaderResourceView> view;
		DX::ThrowIfFailed(DirectX::CreateShaderResourceView(a_device, image.GetImages(), image.GetImageCount(), image.GetMetadata(), view.put()));
		cs::render::annotation::SetName(view.get(), a_name);
		return view;
	}
}
