#pragma once

#include "Features/RealRain/RainModel.h"
#include "Render/FullscreenPass.h"
#include "Utils/CSBuffer.h"
#include "Utils/WorkerQueue.h"

#include <DirectXMath.h>
#include <d3d11.h>
#include <winrt/base.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <span>

namespace RE
{
	class BSParticleShaderCubeEmitter;
}

namespace cs::telemetry
{
	class Sink;
}

namespace cs::features
{
	// The rain past the engine's rain volume, drawn right after the rain.
	class RainLayers
	{
	public:
		struct Frame
		{
			const RE::BSParticleShaderCubeEmitter& emitter;
			const RainModel::MotionHistory& history;
			DirectX::XMFLOAT2 dropMotion;  // drops against the camera, units per real second
			ID3D11ShaderResourceView* zenithDepth;
			bool shells;
			bool curtains;
		};

		// Throws on device failure.
		void Create(ID3D11Device* a_device, ID3D11BlendState* a_alphaBlend);
		// Render thread. Draws nothing until its shaders have compiled.
		void Draw(ID3D11DeviceContext* a_context, const Frame& a_frame);
		// Once a frame; frees the textures after a long unused time.
		void ReleaseIdle() noexcept;
		void CollectTelemetry(telemetry::Sink& a_sink) const;

	private:
		enum class Shader : std::uint8_t
		{
			kSkyTable,
			kShellFields,
			kShellsVS,
			kShellsPS,
			kCurtainsTrace,
			kCurtainsComposite,
			kCount
		};
		enum class ShaderState : std::uint8_t
		{
			kIdle,
			kCompiling,
			kReady,
			kFailed
		};
		struct CompiledShader
		{
			Shader id;
			winrt::com_ptr<ID3D11DeviceChild> object;
		};

		static constexpr std::array kShellShaders{ Shader::kSkyTable, Shader::kShellFields, Shader::kShellsVS, Shader::kShellsPS };
		static constexpr std::array kCurtainShaders{ Shader::kSkyTable, Shader::kCurtainsTrace, Shader::kCurtainsComposite };
		static constexpr std::uint32_t kFieldSlices = 4;

		static CompiledShader Compile(Shader a_shader);
		// Queues the ones never asked for; true once all of them are ready.
		bool PrepareShaders(std::span<const Shader> a_shaders);
		template <class T>
		[[nodiscard]] T* Get(Shader a_shader) const noexcept
		{
			return static_cast<T*>(_shaders[static_cast<std::size_t>(a_shader)].get());
		}
		struct SceneTargets;
		static SceneTargets GetSceneTargets();
		void DrawCurtains(ID3D11DeviceContext* a_context, const render::FullscreenPass::Scope& a_pass, const SceneTargets& a_scene);
		void DrawShells(ID3D11DeviceContext* a_context, const render::FullscreenPass::Scope& a_pass, const SceneTargets& a_scene, const Frame& a_frame);
		void EnsureCurtainResources(std::uint32_t a_width, std::uint32_t a_height);
		void EnsureShellResources(ID3D11Device* a_device, std::uint32_t a_width, std::uint32_t a_height);

		render::FullscreenPass _pass;
		winrt::com_ptr<ID3D11BlendState> _alphaBlend;
		winrt::com_ptr<ID3D11DepthStencilState> _depthTest;
		std::unique_ptr<buffer::ConstantBuffer> _constants;

		util::WorkerQueue<Shader, CompiledShader> _compiler;
		std::array<winrt::com_ptr<ID3D11DeviceChild>, static_cast<std::size_t>(Shader::kCount)> _shaders;
		std::array<std::atomic<ShaderState>, static_cast<std::size_t>(Shader::kCount)> _shaderStates{};

		// Created on the first draw.
		std::unique_ptr<buffer::Texture2D> _skyTable;
		std::unique_ptr<buffer::Texture2D> _fields;
		std::array<winrt::com_ptr<ID3D11RenderTargetView>, kFieldSlices> _fieldTargets;
		std::unique_ptr<buffer::StructuredBuffer> _driftTable;
		std::array<DirectX::XMFLOAT4, RainModel::MotionHistory::kTableSize> _driftUpload{};
		// Coverage, coverage times distance and ray end; one is last frame's.
		std::array<std::unique_ptr<buffer::Texture2D>, 2> _curtains;
		std::uint32_t _currentCurtains = 0;
		std::uint32_t _curtainFrame = 0;  // engine frame of the last trace, 0 for none
		std::uint32_t _idleFrames = 0;

		std::atomic_uint64_t _shellDraws{ 0 };
		std::atomic_uint64_t _curtainDraws{ 0 };
	};
}
