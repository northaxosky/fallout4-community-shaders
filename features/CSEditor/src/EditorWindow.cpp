#include "EditorWindow.h"
#include "WorldView.h"

#include "Menu/SettingField.h"
#include "Render/Engine.h"
#include "Render/FrameBoundary.h"
#include "Render/FrameDispatcher.h"
#include "Render/FrameState.h"

#include "RE/F/FreeCameraState.h"
#include "RE/M/Main.h"
#include "RE/N/NiCamera.h"
#include "RE/P/PlayerCamera.h"
#include "RE/P/PlayerCharacter.h"

#include <DearModdingUI/UI.h>

#include <algorithm>
#include <format>
#include <utility>

namespace cs::features::cs_editor
{
	namespace
	{
		// Draw callback only.
		bool drawing = false;

		dmui::ui::Vec2 ScreenSize()
		{
			const auto* graphics = engine::GetGraphicsState();
			return graphics ? dmui::ui::Vec2{ static_cast<float>(graphics->screenWidth), static_cast<float>(graphics->screenHeight) } : dmui::ui::Vec2{};
		}

		bool IsFreeCameraOnTop(const RE::PlayerCamera& a_camera)
		{
			return a_camera.currentState && a_camera.currentState == a_camera.cameraStates[RE::CameraState::kFree];
		}

		// Also true while another state, such as VATS, will return to it.
		bool HasFreeCamera(const RE::PlayerCamera& a_camera)
		{
			return IsFreeCameraOnTop(a_camera) ||
			       std::ranges::contains(a_camera.tempReturnStates, a_camera.cameraStates[RE::CameraState::kFree]);
		}

		void ToggleFreeCamera(RE::PlayerCamera& a_camera)
		{
			// The engine call also ends a time freeze that others started.
			auto* main = RE::Main::GetSingleton();
			const bool frozen = main->freezeTime;
			a_camera.ToggleFreeCameraMode(false);
			main->freezeTime = frozen;
		}

		// A key released over the window never reaches the camera.
		void StopFreeCamera(const RE::PlayerCamera& a_camera)
		{
			const auto state = a_camera.GetState<RE::FreeCameraState>();
			state->upDown = {};
			state->worldZDirection = 0;
			state->runInput = false;
		}
	}

	std::optional<dmui::ui::Vec2> WorldView::Project(const RE::NiPoint3& a_point) const
	{
		const auto* camera = RE::Main::WorldRootCamera();
		if (!camera)
			return std::nullopt;
		// The engine divides by |w|, which mirrors points behind the camera.
		const auto& row = camera->worldToCam[3];
		float x = 0.0f, y = 0.0f, z = 0.0f;
		if (row[0] * a_point.x + row[1] * a_point.y + row[2] * a_point.z + row[3] <= 0.0f ||
			!camera->WorldPtToScreenPt3(a_point, x, y, z, 1e-5f))
			return std::nullopt;
		return dmui::ui::Vec2{ x * size.x, (1.0f - y) * size.y };
	}

	std::optional<WorldView> GetWorldView()
	{
		if (!drawing)
			return std::nullopt;
		// Without the input, the pointer state holds no size.
		const auto pointer = dmui::ui::GetPointerState();
		WorldView view{ pointer.active ? pointer.viewport : ScreenSize(), std::nullopt };
		if (pointer.pressed & DMUI_POINTER_BUTTON_LEFT)
			view.click = pointer.position;
		return view;
	}

	bool EditorWindow::Install()
	{
		// No owner: a failed CS Editor must still return the camera.
		return render::RegisterPostSwap([this] { Update(); });
	}

	host::FeatureWindow EditorWindow::Describe(std::function<void()> a_draw)
	{
		return {
			.name = "CS Editor window",
			.pageId = "cs-editor-window",
			.title = "CS Editor",
			// Always: it must also act while the window has the input.
			.hotkey = { "dearmodding.cs.cs-editor.window.toggle", "Toggle CS Editor Window", "Ctrl+F10", DMUI_HOTKEY_CONTEXT_ALWAYS },
			.toggle = [this] { Toggle(); },
			.shown = [this] { return _state.load() != State::kClosed; },
			.options = [] {
				const auto screen = ScreenSize();
				return DMUI_ManagedOverlayOptions{
					.anchor = DMUI_OVERLAY_ANCHOR_FREE,
					.offset = { 20.0f, 20.0f },
					.size = { screen.x * 0.35f, screen.y * 0.85f },
					.minimumSize = { 360.0f, 240.0f },
					.maximumSize = { 0.0f, 0.0f },
					.opacity = 0.9f,
					.contentScale = 1.0f,
					.backgroundVisible = 1u,
					.borderVisible = 1u,
					.allowArrangement = 1u
				}; },
			.draw = [draw = std::move(a_draw)] {
				drawing = true;
				draw();
				drawing = false; },
			.wantsInput = [this] { return _state.load() == State::kEditing; },
			.close = [this] { Close(); }
		};
	}

	void EditorWindow::DrawButtons()
	{
		const auto button = [](const char* a_text, const char* a_label) {
			return dmui::ui::Button(std::format("{}{}", a_text, a_label).c_str());
		};
		if (drawing) {
			ui::DrawActionField({ "cs-editor-fly", { .label = "Camera", .help = "Fly moves the camera with the game's controls while this window stays open. The hotkey of this window, Ctrl+F10 at first, returns the mouse. Closing the window returns the camera." } }, [&](const char* a_label) {
				if (button("Fly", a_label))
					Fly();
				dmui::ui::SameLine();
				if (button("Close Window", a_label))
					Close();
				return ui::EditResult{};
			});
			return;
		}
		ui::DrawActionField({ "cs-editor-open", { .label = "Editor Window", .help = "Shows this page over the game. It appears once you close the menu. The hotkey, Ctrl+F10 at first, opens it too." } }, [&](const char* a_label) {
			const dmui::DisabledScope disabled{ render::GetFrameState().mainOrLoading };
			const bool closed = _state.load() == State::kClosed;
			if (button(closed ? "Open After Menu" : "Do Not Open", a_label))
				_state.store(closed ? State::kEditing : State::kClosed);
			return ui::EditResult{};
		});
	}

	void EditorWindow::Toggle() noexcept
	{
		_state.store(_state.load() == State::kEditing ? State::kClosed : State::kEditing);
	}

	void EditorWindow::Fly()
	{
		render::PostToFrame([this] {
			auto* camera = RE::PlayerCamera::GetSingleton();
			if (_state.load() != State::kEditing || !camera || !camera->currentState)
				return;
			if (!HasFreeCamera(*camera)) {
				ToggleFreeCamera(*camera);
				_ownsCamera = true;
			}
			_state.store(State::kFlying);
		});
	}

	void EditorWindow::LeaveCamera()
	{
		if (!_ownsCamera)
			return;
		Close();
		Update();
	}

	void EditorWindow::Update()
	{
		const auto* player = RE::PlayerCharacter::GetSingleton();
		if (_state.load() != State::kClosed && (render::GetFrameState().mainOrLoading || !player || player->IsDead(true)))
			Close();
		auto* camera = RE::PlayerCamera::GetSingleton();
		if (!camera)
			return;
		const bool free = HasFreeCamera(*camera);
		// The console's tfc or the engine ended the flight.
		if (!free) {
			_ownsCamera = false;
			auto flying = State::kFlying;
			_state.compare_exchange_strong(flying, State::kEditing);
		}
		const auto state = _state.load();
		if (std::exchange(_wasFlying, state == State::kFlying) && state != State::kFlying)
			StopFreeCamera(*camera);
		if (_ownsCamera && state == State::kClosed && IsFreeCameraOnTop(*camera)) {
			ToggleFreeCamera(*camera);
			_ownsCamera = false;
		}
	}
}
