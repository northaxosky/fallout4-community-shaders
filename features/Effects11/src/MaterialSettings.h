#pragma once

#include <DirectXMath.h>

class SettingManager;

namespace E11Materials
{
	struct Settings
	{
		float skyTop = 0, skyBottom = 0;
		float specular = 1, power = 1, flare = 1;
		int reflections = -1;
		bool puddles = true;
		DirectX::XMFLOAT4 water{ 1, 1, 1, 1 };
		float flatness = 0, dispersion = 0, caustics = 1;
		int displacement = -1;
		bool selfReflection = true;
		bool drops = false, visor = false, supersample = false, originalTexture = true;
		float stretch = 1, transparency = 0, blur = 0, refraction = 0, splash = 0;
		DirectX::XMFLOAT3 tint{ 1, 1, 1 };
	};

	void Register(SettingManager& a_settings);
	Settings Resolve(SettingManager& a_settings, bool a_interior);
}
