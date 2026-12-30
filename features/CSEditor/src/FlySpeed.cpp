#include "FlySpeed.h"

#include "RE/B/ButtonEvent.h"
#include "RE/M/MenuControls.h"
#include "RE/S/Setting.h"

#include <algorithm>

namespace cs::features::cs_editor
{
	namespace
	{
		constexpr float kMinimum = 1.0f;
		constexpr float kMaximum = 100.0f;
		constexpr float kStep = 2.0f;

		// What the console's sucsm sets.
		RE::Setting* GetSetting()
		{
			static auto* setting = RE::GetINISetting("fFreeCameraTranslationSpeed:Camera");
			return setting;
		}
	}

	void FlySpeed::Start()
	{
		auto* controls = RE::MenuControls::GetSingleton();
		const auto* setting = GetSetting();
		if (!controls || !setting)
			return;
		_original = setting->GetFloat();
		Set(Get() > 0.0f ? Get() : _original);
		controls->RegisterHandler(this);
	}

	void FlySpeed::Stop()
	{
		auto* controls = RE::MenuControls::GetSingleton();
		auto* setting = GetSetting();
		if (!controls || !setting)
			return;
		controls->UnregisterHandler(this);
		setting->SetFloat(_original);
	}

	void FlySpeed::Set(float a_speed)
	{
		_speed.store(std::clamp(a_speed, kMinimum, kMaximum), std::memory_order_relaxed);
		GetSetting()->SetFloat(Get());
	}

	bool FlySpeed::ShouldHandleEvent(const RE::InputEvent* a_event)
	{
		const auto* button = a_event ? a_event->As<RE::ButtonEvent>() : nullptr;
		if (!button || button->device != RE::INPUT_DEVICE::kMouse || !button->QPressed())
			return false;
		const auto code = button->GetBSButtonCode();
		return code == RE::BS_BUTTON_CODE::kWheelUp || code == RE::BS_BUTTON_CODE::kWheelDown;
	}

	void FlySpeed::OnButtonEvent(const RE::ButtonEvent* a_event)
	{
		Set(Get() + (a_event->GetBSButtonCode() == RE::BS_BUTTON_CODE::kWheelUp ? kStep : -kStep));
	}
}
