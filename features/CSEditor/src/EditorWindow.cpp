#include "EditorWindow.h"

#include "Menu/SettingWidgets.h"
#include "Render/Engine.h"
#include "Render/FrameBoundary.h"
#include "Render/FrameDispatcher.h"
#include "Render/FrameState.h"

#include "RE/F/FreeCameraState.h"
#include "RE/M/Main.h"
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

	std::optional<host::WorldView> EditorWindow::GetWorldView() const
	{
		if (!_drawing)
			return std::nullopt;
		// Without the input, the pointer state holds no size.
		const auto pointer = dmui::ui::GetPointerState();
		host::WorldView view{ pointer.active ? pointer.viewport : ScreenSize(), std::nullopt };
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
			.pageId = "cs-editor-window",
			.title = "CS Editor",
			// Always: it must also act while the window has the input.
			.hotkey = { "CS Editor window", "dearmodding.cs.cs-editor.window.toggle", "Toggle CS Editor Window", "Ctrl+F10", [this] { Toggle(); }, DMUI_HOTKEY_CONTEXT_ALWAYS },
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
			.draw = [this, draw = std::move(a_draw)] {
				_drawing = true;
				draw();
				_drawing = false; },
			.wantsInput = [this] { return _state.load() == State::kEditing; },
			.close = [this] { Close(); }
		};
	}

	void EditorWindow::DrawButtons()
	{
		if (_drawing) {
			ui::DrawActionField({ "cs-editor-fly", { .label = "Camera", .help = "The mouse wheel sets the speed. Ctrl+F10 (default) returns the mouse." } }, [&](const char* a_label) {
				if (dmui::ui::Button(std::format("Fly{}", a_label).c_str()))
					Fly();
				dmui::ui::SameLine();
				if (dmui::ui::Button(std::format("Close Window{}", a_label).c_str()))
					Close();
				if (_state.load() == State::kFlying) {
					dmui::ui::SameLine();
					dmui::ui::Text("Speed %.0f", _speed.Get());
				}
				return ui::EditResult{};
			});
			return;
		}
		const dmui::DisabledScope disabled{ render::GetFrameState().mainOrLoading };
		const bool closed = _state.load() == State::kClosed;
		if (ui::DrawButtonField({ "cs-editor-open", { .label = "Editor Window", .help = "Shows this page over the game. Hotkey: Ctrl+F10 (default)." } }, closed ? "Open After Menu" : "Do Not Open"))
			_state.store(closed ? State::kEditing : State::kClosed);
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
		const bool flying = state == State::kFlying;
		if (std::exchange(_wasFlying, flying) != flying) {
			if (flying) {
				_speed.Start();
			} else {
				_speed.Stop();
				StopFreeCamera(*camera);
			}
		}
		if (_ownsCamera && state == State::kClosed && IsFreeCameraOnTop(*camera)) {
			ToggleFreeCamera(*camera);
			_ownsCamera = false;
		}
	}
}
