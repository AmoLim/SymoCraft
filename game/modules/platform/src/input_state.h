#pragma once
#include <symocraft/platform/window.h>
#include <SDL3/SDL_events.h>
#include <array>
#include <optional>
#include <stdexcept>

namespace SymoCraft::Platform::Detail {
    inline constexpr std::array<SDL_Scancode, static_cast<std::size_t>(Key::Count)> ControlScancodes{
        SDL_SCANCODE_ESCAPE, SDL_SCANCODE_LSHIFT, SDL_SCANCODE_CAPSLOCK, SDL_SCANCODE_LCTRL,
        SDL_SCANCODE_W, SDL_SCANCODE_S, SDL_SCANCODE_D, SDL_SCANCODE_A, SDL_SCANCODE_SPACE,
        SDL_SCANCODE_E, SDL_SCANCODE_Q, SDL_SCANCODE_I, SDL_SCANCODE_R,
        SDL_SCANCODE_1, SDL_SCANCODE_2, SDL_SCANCODE_3, SDL_SCANCODE_4, SDL_SCANCODE_5,
        SDL_SCANCODE_6, SDL_SCANCODE_7, SDL_SCANCODE_8, SDL_SCANCODE_9};

    inline std::optional<Key> ProjectKey(SDL_Scancode scancode) {
        for (std::size_t index = 0; index < ControlScancodes.size(); ++index)
            if (ControlScancodes[index] == scancode) return static_cast<Key>(index);
        return std::nullopt;
    }

    struct PhysicalInputState {
        SDL_WindowID window_id{};
        bool focused{}, minimized{};
        std::array<bool, static_cast<std::size_t>(Key::Count)> keys{};
        bool left_button{}, right_button{};
    };

    class InputState {
    public:
        explicit InputState(SDL_WindowID window_id, bool initially_focused)
            : window_id_(window_id), focused_(initially_focused) {
            input_.pointer_events.reserve(64);
            pending_pointer_events_.reserve(64);
        }

        void Handle(const SDL_Event& event, double sx = 1, double sy = 1, bool absolute = false) {
            if (event.type == SDL_EVENT_QUIT) { close_ = true; return; }
            if (!BelongsToWindow(event)) return;
            switch (event.type) {
            case SDL_EVENT_WINDOW_CLOSE_REQUESTED: close_ = true; break;
            case SDL_EVENT_WINDOW_FOCUS_LOST: {
                const auto queued = pressed_;
                focused_ = false;
                ResetInput();
                pending_focus_loss_ = true;
                pressed_ = queued;
                break;
            }
            case SDL_EVENT_WINDOW_FOCUS_GAINED: focused_ = true; first_motion_ = true; break;
            case SDL_EVENT_WINDOW_MINIMIZED: {
                minimized_ = true;
                ResetInput();
                pending_focus_loss_ = true; // A same-poll restore also invalidates a gesture.
                break;
            }
            case SDL_EVENT_WINDOW_RESTORED: minimized_ = false; first_motion_ = true; break;
            case SDL_EVENT_KEY_DOWN:
            case SDL_EVENT_KEY_UP: HandleKey(event.key); break;
            case SDL_EVENT_MOUSE_MOTION:
                if (focused_ && !minimized_) {
                    if (absolute || !first_motion_)
                        pending_pointer_events_.push_back({first_motion_ ? 0. : event.motion.xrel,
                            first_motion_ ? 0. : -event.motion.yrel, 0, InputKind::Motion,
                            event.motion.x * sx, event.motion.y * sy});
                    first_motion_ = false;
                }
                break;
            case SDL_EVENT_MOUSE_WHEEL:
                if (focused_ && !minimized_) {
                    const double direction = event.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -1.0 : 1.0;
                    pending_pointer_events_.push_back({0, 0, direction * event.wheel.y, InputKind::Wheel,
                        event.wheel.mouse_x * sx, event.wheel.mouse_y * sy});
                }
                break;
            case SDL_EVENT_MOUSE_BUTTON_DOWN:
            case SDL_EVENT_MOUSE_BUTTON_UP:
                if (focused_ && !minimized_) {
                    const bool down = event.type == SDL_EVENT_MOUSE_BUTTON_DOWN;
                    if (event.button.button == SDL_BUTTON_LEFT) left_button_ = down;
                    else if (event.button.button == SDL_BUTTON_RIGHT) right_button_ = down;
                    else break;
                    pending_pointer_events_.push_back({0, 0, 0, down ? InputKind::Press : InputKind::Release,
                        event.button.x * sx, event.button.y * sy, event.button.button == SDL_BUTTON_RIGHT});
                }
                break;
            default: break;
            }
        }

        void PublishEvents() {
            input_.pointer_events.clear();
            input_.pointer_events.swap(pending_pointer_events_);
            input_.focus_lost = pending_focus_loss_;
            pending_focus_loss_ = false;
        }

        void CaptureKeys() {
            for (std::size_t index = 0; index < down_.size(); ++index) {
                input_.held[index] = down_[index];
                input_.pressed[index] = pressed_[index];
                pressed_[index] = false;
            }
            input_.left_button = left_button_;
            input_.right_button = right_button_;
        }

        void Exchange(InputFrame& destination) {
            if (!destination.Empty()) throw std::logic_error("CaptureInput: destination must be cleared");
            CaptureKeys();
            destination.held = input_.held;
            destination.pressed = input_.pressed;
            destination.left_button = input_.left_button;
            destination.right_button = input_.right_button;
            destination.focus_lost = input_.focus_lost;
            destination.pointer_events.swap(input_.pointer_events);
            input_.Clear();
        }

        void SynchronizeWindowState(SDL_WindowID window_id, bool focused, bool minimized) {
            if (window_id != window_id_ || (focused == focused_ && minimized == minimized_)) return;
            const bool focus_loss = pending_focus_loss_ || (focused_ && !focused) || minimized;
            const auto queued = pressed_;
            focused_ = focused;
            minimized_ = minimized;
            ClearHeldInput();
            ResetInput();
            pending_focus_loss_ = focus_loss;
            // Preserve window-local presses as facts; app chooses gameplay/cancellation policy.
            if (!minimized) pressed_ = queued;
        }

        void SynchronizePhysicalState(const PhysicalInputState& physical) {
            if (physical.window_id != window_id_) return;
            if (physical.focused != focused_ || physical.minimized != minimized_ || !focused_ || minimized_) {
                ClearHeldInput();
                return;
            }
            down_ = physical.keys;
            left_button_ = physical.left_button;
            right_button_ = physical.right_button;
        }

        void ResetInput() {
            // Match sticky-key reset: discard presses, but retain physically held controls.
            if (!focused_ || minimized_) ClearHeldInput();
            pressed_.fill(false);
            input_.Clear();
            pending_pointer_events_.clear();
            pending_focus_loss_ = false;
            first_motion_ = true;
        }

        const InputFrame& Input() const { return input_; }
        bool ShouldClose() const { return close_; }
        void Close() { close_ = true; }

    private:
        void ClearHeldInput() { down_.fill(false); left_button_ = right_button_ = false; }

        bool BelongsToWindow(const SDL_Event& event) const {
            switch (event.type) {
            case SDL_EVENT_KEY_DOWN:
            case SDL_EVENT_KEY_UP: return event.key.windowID == window_id_;
            case SDL_EVENT_MOUSE_MOTION: return event.motion.windowID == window_id_;
            case SDL_EVENT_MOUSE_WHEEL: return event.wheel.windowID == window_id_;
            case SDL_EVENT_MOUSE_BUTTON_DOWN:
            case SDL_EVENT_MOUSE_BUTTON_UP: return event.button.windowID == window_id_;
            case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
            case SDL_EVENT_WINDOW_FOCUS_LOST:
            case SDL_EVENT_WINDOW_FOCUS_GAINED:
            case SDL_EVENT_WINDOW_MINIMIZED:
            case SDL_EVENT_WINDOW_RESTORED: return event.window.windowID == window_id_;
            default: return false;
            }
        }

        void HandleKey(const SDL_KeyboardEvent& event) {
            const auto key = ProjectKey(event.scancode);
            if (!key) return;
            const auto index = static_cast<std::size_t>(*key);
            if (event.type == SDL_EVENT_KEY_UP) down_[index] = false;
            else if (!event.repeat && !minimized_) {
                if (!down_[index]) {
                    pressed_[index] = true;
                    if (focused_ && (*key == Key::Escape || *key >= Key::I))
                        pending_pointer_events_.push_back({0, 0, 0, InputKind::KeyPress, 0, 0, false, *key});
                }
                down_[index] = true;
            }
        }

        SDL_WindowID window_id_{};
        bool focused_{}, minimized_{}, close_{};
        bool first_motion_{true}, pending_focus_loss_{}, left_button_{}, right_button_{};
        std::array<bool, static_cast<std::size_t>(Key::Count)> down_{};
        std::array<bool, static_cast<std::size_t>(Key::Count)> pressed_{};
        InputFrame input_;
        std::vector<PointerEvent> pending_pointer_events_ = std::vector<PointerEvent>(0);
    };
}
