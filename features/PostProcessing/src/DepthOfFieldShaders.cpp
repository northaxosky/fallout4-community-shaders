#include "DepthOfFieldShaders.h"

#include "Render/Annotation.h"
#include "Render/ShaderInjectionDefines.h"

#include <algorithm>

namespace cs::features::post_processing
{
	DepthOfFieldShaders::DepthOfFieldShaders(ID3D11Device* device, std::shared_ptr<engine::ShaderVariantCompilationCache> cache) :
		_cache(std::move(cache))
	{
		_device.copy_from(device);
	}

	void DepthOfFieldShaders::Request(const Selection& selection)
	{
		_selection = selection;
		_pending.clear();
		_shaders = {};
		_state = engine::ShaderVariantCompilationState::kPending;
		const auto enqueue = [&](Shader Set::* slot, const char* entry, const char* rings = nullptr) {
			engine::ShaderVariantCompilationRequest request;
			request.device = _device;
			request.sourcePath = L"Data\\Shaders\\PostProcessing\\DoF\\dof.cs.hlsl";
			request.entryPoint = entry;
			request.profile = "cs_5_0";
			request.stage = engine::ShaderStage::kCompute;
			request.owner = "PostProcessing/DoF";
			request.defines.emplace_back(engine::shader_injection_defines::kSubstrate, "1");
			if (rings)
				request.defines.emplace_back("GATHER_RING_COUNT", rings);
			auto handle = _cache->Request(std::move(request));
			_cache->Demand(handle);
			_pending.push_back({ slot, entry, std::move(handle) });
		};

		// Queue both expensive gathers before polling, so the device's workers can run them together.
		if (selection.adaptive) {
			const auto* rings = selection.quality ? "5" : "4";
			enqueue(&Set::farLayer, "CS_FarGather", rings);
			enqueue(&Set::nearLayer, "CS_NearGather", rings);
			enqueue(&Set::down, "CS_Downsample");
			enqueue(&Set::reduce, "CS_ReduceColorCoC");
			enqueue(&Set::reduceColor, "CS_ReduceColor");
		} else {
			enqueue(&Set::farLayer, "CS_FarBlur");
			enqueue(&Set::nearLayer, "CS_NearBlur");
			enqueue(&Set::down, "CS_DownsampleLegacy");
		}
		enqueue(&Set::circle, "CS_CalculateCoC");
		enqueue(&Set::flatten, "CS_CoCTileFlatten");
		enqueue(&Set::horizontal, "CS_CoCTileDilateH");
		enqueue(&Set::vertical, "CS_CoCTileDilateV");
		enqueue(&Set::postfilter, "CS_GatherPostfilter");
		enqueue(&Set::combine, "CS_Combiner");
		if (selection.smooth) {
			enqueue(&Set::smooth, "CS_PostSmoothing1");
			enqueue(&Set::finish, "CS_PostSmoothing2AndFocusing");
		}
	}

	const DepthOfFieldShaders::Set* DepthOfFieldShaders::Resolve(bool adaptive, unsigned quality, bool smooth)
	{
		using State = engine::ShaderVariantCompilationState;
		if (!_device || !_cache)
			return nullptr;
		const Selection selection{ _cache->Generation(), adaptive ? std::min(quality, 1u) : 0u, adaptive, smooth };
		if (_selection != selection)
			Request(selection);
		if (_state == State::kReady)
			return &_shaders;
		if (_state == State::kFailed)
			return nullptr;

		// As in Skyrim, keep the scene untouched until the entire selected pipeline can run.
		for (const auto& pass : _pending) {
			const auto state = pass.handle->GetState();
			if (state != State::kReady) {
				_state = state;
				return nullptr;
			}
		}
		for (const auto& pass : _pending) {
			auto shader = pass.handle->Acquire().try_as<ID3D11ComputeShader>();
			if (!shader) {
				_state = State::kFailed;
				return nullptr;
			}
			render::annotation::SetName(shader.get(), pass.name);
			_shaders.*pass.slot = std::move(shader);
		}
		_pending.clear();
		if (_cache->Generation() != selection.generation)
			return nullptr;
		_state = State::kReady;
		return &_shaders;
	}
}
