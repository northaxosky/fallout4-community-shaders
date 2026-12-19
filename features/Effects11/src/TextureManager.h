#pragma once

#include <d3d11.h>
#include <string>
#include <unordered_map>
#include <winrt/base.h>

class TextureManager
{
public:
	struct Texture
	{
		winrt::com_ptr<ID3D11Texture2D> texture;
		winrt::com_ptr<ID3D11RenderTargetView> rtv;
		winrt::com_ptr<ID3D11ShaderResourceView> srv;
	};

	struct DownsampleTexture
	{
		winrt::com_ptr<ID3D11Texture2D> texture;
		winrt::com_ptr<ID3D11ShaderResourceView> srvChain;   // Mip 0 -> Mip 1 -> Mip2
		winrt::com_ptr<ID3D11ShaderResourceView> srv;        // Mip 0: 1024x1024
		winrt::com_ptr<ID3D11ShaderResourceView> srvBlurry;  // Mip 2: 256x256
		winrt::com_ptr<ID3D11RenderTargetView> rtv;
	};

	static TextureManager& GetSingleton();

	/** @brief Creates a named texture with render-target and shader views. */
	static Texture CreateTexture(uint32_t width, uint32_t height, DXGI_FORMAT format, const std::string& debugName);

	void Initialize();
	Texture* GetCommonTexture(const std::string& name);
	Texture* FindCommonTexture(const std::string& name);

	// FO4: Fallout 4 can render the scene at another resolution than the output, so the chain's full-size textures follow the scene texture;
	// a change of size recreates the existing ones in place and advances the generation, which tells holders of their sizes to re-read them.
	void SetSceneSize(uint32_t width, uint32_t height);
	uint32_t GetSceneSizeGeneration() const { return sceneSizeGeneration; }

	void SwapTextures(const std::string& name1, const std::string& name2);

	// Downsampled texture methods
	void UpdateDownsampledTexture(ID3D11ShaderResourceView* source);
	ID3D11ShaderResourceView* GetDownsampleTexture() const;
	ID3D11ShaderResourceView* GetDownsampleTextureBlurry() const;

	// Frame-based state access
	uint32_t GetTextureSwap() const { return textureSwap; }
	void IncrementTextureSwap() { textureSwap++; }

private:
	void CreateDownsampleResources();
	static DownsampleTexture CreateDownsampleTexture(DXGI_FORMAT format);
	void DownsampleToFixed(ID3D11ShaderResourceView* source, DownsampleTexture& texture);

	std::unordered_map<std::string, Texture> commonTextureCache;
	uint32_t sceneWidth = 0;
	uint32_t sceneHeight = 0;
	uint32_t sceneSizeGeneration = 0;

	// Downsampling resources
	winrt::com_ptr<ID3D11VertexShader> downsampleVS;
	winrt::com_ptr<ID3D11PixelShader> downsamplePS;

	winrt::com_ptr<ID3D11SamplerState> linearSampler;
	DownsampleTexture sharedDownsampleTexture;

	// Frame-based state
	uint32_t textureSwap = 0;
};