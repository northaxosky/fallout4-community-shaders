#include "CSEditor.h"

#include "Host/HostClient.h"
#include "Menu/Menu.h"
#include "Menu/SettingWidgets.h"
#include "Render/Engine.h"
#include "Render/FrameBoundary.h"
#include "Render/FrameDispatcher.h"
#include "Render/FrameState.h"

#include "RE/F/FreeCameraState.h"
#include "RE/M/Main.h"
#include "RE/P/PlayerCamera.h"
#include "RE/P/PlayerCharacter.h"

#include <algorithm>
#include <format>
#include <utility>

namespace cs::features::cs_editor
{
	namespace
	{
		ui::Vec2 ScreenSize()
		{
			const auto* graphics = engine::GetGraphicsState();
			return graphics ? ui::Vec2{ static_cast<float>(graphics->screenWidth), static_cast<float>(graphics->screenHeight) } : ui::Vec2{};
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

	bool EditorWindow::CanBeOpen()
	{
		const auto* player = RE::PlayerCharacter::GetSingleton();
		return !render::GetFrameState().mainOrLoading && player && !player->IsDead(true);
	}

	std::optional<host::WorldView> EditorWindow::GetWorldView() const
	{
		if (!_drawing)
			return std::nullopt;
		// Without the input, the pointer state holds no size.
		const auto pointer = ui::Pointer();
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
			.hotkey = { "dearmodding.cs.cs-editor.window.toggle", "Toggle CS Editor Window", "Ctrl+F10", [this] { Toggle(); }, dmui::ActionContext::kAlways },
			.shown = [this] { return _state.load() != State::kClosed; },
			.options = [] {
				const auto screen = ScreenSize();
				return dmui::OverlayOptions{
					.measure = dmui::Measure::kPixels,
					.offset = { 20.0f, 20.0f },
					.size = { screen.x * 0.35f, screen.y * 0.85f },
					.minimumSize = { 360.0f, 240.0f },
					.opacity = 0.9f,
					.contentScale = CSEditor::GetSingleton()->GetSettings().editorSize,
					.allowArrangement = true,
					.keepGameRunning = true
				}; },
			.draw = [this, draw = std::move(a_draw)] {
				_drawing = true;
				draw();
				_drawing = false; },
			.canOpen = &EditorWindow::CanBeOpen,
			.open = [this] { Open(); },
			.wantsInput = [this] { return _state.load() == State::kEditing; },
			.close = [this] { Close(); }
		};
	}

	void EditorWindow::DrawHistory()
	{
		ui::DrawActionField({ "cs-editor-history", { .label = "Changes", .help = "Ctrl+Z undoes the last change. Ctrl+Y or Ctrl+Shift+Z redoes it." } }, [] {
			const ui::Layout row{ "buttons", { ui::Fit(), ui::Fit() } };
			if (!row)
				return;
			const auto step = [&](const char* a_name, std::size_t a_count, bool a_undo) {
				row.Next();
				const auto label = a_count ? std::format("{} ({})", a_name, a_count) : std::string(a_name);
				if (ui::Button({ .label = label, .id = a_name, .enabled = a_count != 0 }))
					host::HostClient::StepHistory(a_undo);
			};
			const auto& history = FeatureManager::Get().History();
			step("Undo", history.UndoCount(), true);
			step("Redo", history.RedoCount(), false);
		});
	}

	void EditorWindow::DrawButtons()
	{
		if (_drawing) {
			ui::DrawActionField({ "cs-editor-fly", { .label = "Camera", .help = "Fly frees the camera, Walk lets you play. Ctrl+F10 (default) returns the mouse." } }, [&] {
				const ui::Layout row{ "buttons", { ui::Fit(), ui::Fit(), ui::Fit(), ui::Fit() } };
				if (!row)
					return;
				row.Next();
				if (ui::Button({ .label = "Fly" }))
					Fly();
				row.Next();
				if (ui::Button({ .label = "Walk" }))
					Walk();
				row.Next();
				if (ui::Button({ .label = "Close Window" }))
					Close();
				if (_state.load() == State::kFlying) {
					row.Next();
					ui::Text(std::format("Speed {:.0f} (mouse wheel)", _speed.Get()));
				}
			});
			DrawHistory();
			return;
		}
		const bool loaded = CanBeOpen();
		if (ui::DrawButtonField({ "cs-editor-open", { .label = "CS Editor Window", .help = loaded ? "Shows the editor over the running game. Hotkey: Ctrl+F10 (default)." : "Load a game first." } }, "Open", loaded))
			host::HostClient::Get().OpenWindow(*CSEditor::GetSingleton());
	}

	void EditorWindow::Toggle()
	{
		if (_state.load() == State::kEditing)
			Close();
		else
			host::HostClient::Get().OpenWindow(*CSEditor::GetSingleton());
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

	void EditorWindow::Walk()
	{
		// Update ends a free camera of ours.
		render::PostToFrame([this] {
			auto editing = State::kEditing;
			_state.compare_exchange_strong(editing, State::kWalking);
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
		if (_state.load() != State::kClosed && !CanBeOpen())
			Close();
		const bool open = _state.load() != State::kClosed;
		_weatherLock.Update(open);
		if (std::exchange(_wasOpen, open) && !open && _timePause.IsPlayerPause())
			Menu::ShowToast("Time is still paused", 6.0f, dmui::Severity::kWarning, "CS Editor");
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
		if (_ownsCamera && (state == State::kClosed || state == State::kWalking) && IsFreeCameraOnTop(*camera)) {
			ToggleFreeCamera(*camera);
			_ownsCamera = false;
		}
	}
}
