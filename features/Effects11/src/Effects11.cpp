#include "EffectManager.h"
#include "Feature.h"
#include "Menu/Section.h"
#include "Menu/SettingsEdit.h"
#include "Render/Engine.h"
#include "Render/FeatureShaderBindings.h"
#include "Render/FrameState.h"
#include "Render/RenderExtents.h"
#include "Render/SharedData.h"
#include "Render/SubstrateSlots.h"
#include "Render/TemporalPipeline.h"
#include "ShaderDefines.h"
#include "Telemetry/Telemetry.h"
#include "Utils/ShaderCache/CacheStorage.h"

#include <DearModdingUI/Client.h>

#include <filesystem>

namespace cs::features
{
	class Effects11 final : public ShaderFeature<effects11::kShaderDefines>
	{
	public:
		static Effects11* GetSingleton()
		{
			static Effects11 instance;
			return &instance;
		}

		std::string_view GetName() const override { return "Effects11"; }
		std::string_view GetDisplayName() const override { return "Effects 11"; }
		std::string GetCategory() const override { return FeatureCategories::kDisplay; }
		std::string GetFeatureSummary() const override
		{
			return "Use Data\\Shaders\\Effects11.fx for the final scene colour. Switch off to use the game's tone mapping.";
		}

		void Load() override
		{
			if (!engine::RegisterFeatureShaderBindings(*this, [this](engine::ShaderReplacementRegistration& a_registration) {
					a_registration.bindWhileDisabled = true;
					a_registration.bind = [this](ID3D11DeviceContext* a_context) { RenderTonemap(a_context); };
				}))
				FailLoad("Effects 11 shader contribution registration failed.");
		}

		void OnD3D11Ready(IDXGIAdapter*, ID3D11Device* a_device) override
		{
			_manager.Create(a_device);
			Reload(a_device);
		}

		void Prepass() override
		{
			if (!IsEnabled())
				_manager.ReleaseOutput();
			if (_reload.exchange(false) || _postRequested != _live.Get().EnablePostPassShader)
				Reload(engine::GetDevice());
		}

		void DrawSettings() override
		{
			settings::SettingsEdit edit{ *this };
			const auto field = edit.Bind(_live);
			if (const ui::Section section{ "effects11-color", "Color correction" }; section) {
				field(&effects11::Settings::Brightness, { .format = "%.2f", .flags = dmui::ui::SliderFlags::kLogarithmic });
				field(&effects11::Settings::GammaCurve, { .format = "%.2f" });
			}
			if (const ui::Section section{ "effects11-file", "Cinematic effect" }; section) {
				field(&effects11::Settings::UseOriginalPostProcessing);
				field(&effects11::Settings::EnablePostPassShader);
				dmui::ui::TextWrapped(_status.load());
				if (dmui::ui::Button("Reload effects"))
					_reload = true;
			}
		}

		bool ProducesTelemetry() const override { return true; }
		void CollectTelemetry(telemetry::Sink& a_sink) const override
		{
			a_sink.Field("operational", IsInjectionOperational()).Field("effect", _status.load());
		}

	private:
		bool ValidateInjectionPrerequisites(std::string& a_error) override
		{
			if (!_manager.Ready()) {
				a_error = "The fullscreen pass is unavailable.";
				return false;
			}
			return true;
		}

		void Reload(ID3D11Device* a_device)
		{
			_postRequested = _live.Get().EnablePostPassShader;
			std::vector<std::uint8_t> source, post;
			std::string error;
			const auto read = shader_cache::ReadFileBytes(L"Data\\Shaders\\Effects11.fx", shader_cache::kMaxSourceBytes, source);
			if (_postRequested) {
				constexpr auto path = L"Data\\Shaders\\Effects11PostPass.fx";
				const auto status = shader_cache::ReadFileBytes(path, shader_cache::kMaxSourceBytes, post);
				// The cache reader also reports kMissing if it cannot open a file.
				std::error_code ec;
				if (status == shader_cache::FileReadStatus::kMissing && !std::filesystem::exists(path, ec) && !ec)
					post.clear();
				else if (status != shader_cache::FileReadStatus::kOk || post.empty())
					error = "Could not read Effects11PostPass.fx.";
			}
			if (!error.empty() || read != shader_cache::FileReadStatus::kOk || !a_device || !_manager.LoadFXFile(a_device, source, error, post)) {
				Log()->warn("Effects11.fx: {}", error.empty() ? "Could not read the effect." : error);
				_status = _loaded ? "Reload failed. The previous effect is still in use." : "No usable Effects11.fx. Using the game curve.";
				return;
			}
			_loaded = true;
			_status = post.empty() ? "Effects11.fx loaded." : "Effects11.fx and Effects11PostPass.fx loaded.";
		}

		void RenderTonemap(ID3D11DeviceContext* a_context)
		{
			constexpr auto& slot = render::kEffectOutputSlot;
			if (!a_context || !engine::ActiveShaderInjectionVariantBinds(engine::ShaderInjectionTarget::kImageSpace, slot))
				return;

			// Clear the persistent binding on every path, including a disabled feature.
			ID3D11ShaderResourceView* output = nullptr;
			engine::BindInjectionShaderResources(a_context, slot.first, 1, &output);
			const auto frame = render::GetFrameState();
			if (!IsEnabled() || !IsInjectionOperational() || !_loaded || frame.mainOrLoading || a_context != engine::GetImmediateContext())
				return;
			if (render::TemporalPipeline::Get().IsHdrContainerActive() && !render::IsSharedDataReady())
				return;
			output = _manager.ExecuteEffects(a_context, REX::FModule::IsRuntimeOG(), render::GetRenderResolution().Scaled(), _live.Get(), frame.engineFrame);
			if (output)
				engine::BindInjectionShaderResources(a_context, slot.first, 1, &output);
		}

		settings::LiveSettingsAccess* GetLiveSettings() override { return &_live; }

		settings::LiveSettings<effects11::kSchema> _live;
		effects11::EffectManager _manager;
		std::atomic<const char*> _status{ "No effect loaded." };
		std::atomic<bool> _reload{};
		bool _loaded = false;
		bool _postRequested = false;
	};

	namespace
	{
		AutoRegister<Effects11> _autoRegister;
	}
}
