#include "input_state.h"
#include <symocraft/platform/window.h>
#include <iostream>
#include <stdexcept>

namespace {
    using namespace SymoCraft;
    using Platform::Detail::InputState;
    void Require(bool value, const char* message) { if (!value) throw std::runtime_error(message); }
    SDL_Event KeyEvent(SDL_Scancode key, bool down, bool repeat = false, SDL_WindowID id = 7) {
        SDL_Event event{}; event.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
        event.key.windowID = id; event.key.scancode = key; event.key.repeat = repeat;
        return event;
    }
    SDL_Event WindowEvent(Uint32 type) { SDL_Event event{}; event.type = type; event.window.windowID = 7; return event; }
    SDL_Event Motion(float x, float y) {
        SDL_Event event{}; event.type = SDL_EVENT_MOUSE_MOTION; event.motion.windowID = 7;
        event.motion.xrel = x; event.motion.yrel = y; return event;
    }
    void KeysAndHandoff() {
        InputState state(7, true);
        state.Handle(KeyEvent(SDL_SCANCODE_W, true)); state.Handle(KeyEvent(SDL_SCANCODE_W, false));
        state.Handle(KeyEvent(SDL_SCANCODE_Q, true, false, 99));
        state.PublishEvents();
        InputFrame first; state.Exchange(first);
        const auto index = static_cast<std::size_t>(Key::W);
        Require(!first.held[index] && first.pressed[index] && first.Down(Key::W) && first.Down(Key::W),
            "Short press fact or non-consuming query changed");
        Require(!first.Down(Key::Q), "Foreign window input entered the frame");
        state.PublishEvents(); InputFrame next; state.Exchange(next);
        Require(!next.Down(Key::W) && first.Down(Key::W), "Handoff consumed twice or changed the owned old frame");
        state.Handle(KeyEvent(SDL_SCANCODE_W, true)); state.Handle(KeyEvent(SDL_SCANCODE_W, true, true));
        state.PublishEvents(); next.Clear(); state.Exchange(next);
        Require(next.held[index] && next.pressed[index], "Held or initial press missing");
        state.PublishEvents(); next.Clear(); state.Exchange(next);
        Require(next.held[index] && !next.pressed[index], "Repeat fabricated a press");
        bool rejected = false;
        try { state.Exchange(next); } catch (const std::logic_error&) { rejected = true; }
        Require(rejected, "Non-cleared destination was accepted");
    }
    void InventoryOrder() {
        InputState state(7, true);
        state.Handle(KeyEvent(SDL_SCANCODE_2, true));
        state.Handle(KeyEvent(SDL_SCANCODE_2, true, true));
        SDL_Event e{}; e.type = SDL_EVENT_MOUSE_WHEEL; e.wheel.windowID = 7; e.wheel.y = .5f;
        state.Handle(e); state.Handle(e);
        state.Handle(KeyEvent(SDL_SCANCODE_1, true));
        state.Handle(KeyEvent(SDL_SCANCODE_1, false));
        e = {}; e.type = SDL_EVENT_MOUSE_BUTTON_DOWN; e.button.button = SDL_BUTTON_LEFT;
        e.button.windowID = 6; state.Handle(e);
        e.button.windowID = 7; e.button.x = 4; state.Handle(e, 2, 3);
        auto motion = Motion(1, 2); motion.motion.x = 7; state.Handle(motion, 2, 3, true);
        e.type = SDL_EVENT_MOUSE_BUTTON_UP; e.button.y = 10; state.Handle(e, 2, 3);
        e.button.button = SDL_BUTTON_RIGHT; e.type = SDL_EVENT_MOUSE_BUTTON_DOWN; state.Handle(e);
        e.type = SDL_EVENT_MOUSE_BUTTON_UP; state.Handle(e);
        state.PublishEvents();
        InputFrame frame; state.Exchange(frame);
        const auto& events = frame.pointer_events;
        Require(events.size() == 9 && events[0].key == Key::Digit2 && events[1].scroll_y == .5 &&
            events[2].scroll_y == .5 && events[3].key == Key::Digit1 && events[4].x == 8 && events[5].x == 14 &&
            events[6].kind == InputKind::Release && events[6].y == 30 && events[7].right && events[8].right &&
            !frame.left_button && !frame.right_button, "Inventory order, pixel conversion or held state changed");
        state.PublishEvents(); frame.Clear(); state.Exchange(frame);
        Require(frame.pointer_events.empty(), "Gesture replayed");
    }
    void PendingAndFocus() {
        InputState state(7, true);
        state.Handle(Motion(1, 1)); // First movement establishes the baseline.
        state.Handle(Motion(2, -3));
        state.PublishEvents();
        InputFrame first; state.Exchange(first);
        Require(first.pointer_events.size() == 1 && first.pointer_events[0].mouse_dx == 2 &&
            first.pointer_events[0].mouse_dy == 3, "Ordered pointer projection changed");
        state.Handle(Motion(4, 5)); // Wait-style pending facts must survive exchange/reset of the caller frame.
        InputFrame empty; state.Exchange(empty);
        Require(empty.pointer_events.empty(), "Unpublished pending event escaped early");
        first.Clear(); state.PublishEvents(); state.Exchange(first);
        Require(first.pointer_events.size() == 1 && first.pointer_events[0].mouse_dx == 4,
            "Pending event was lost or applied twice");
        const auto old = first;
        state.Handle(KeyEvent(SDL_SCANCODE_ESCAPE, true));
        state.Handle(WindowEvent(SDL_EVENT_WINDOW_FOCUS_LOST));
        state.Handle(WindowEvent(SDL_EVENT_WINDOW_FOCUS_GAINED));
        Platform::Detail::PhysicalInputState physical;
        physical.window_id = 7; physical.focused = true; physical.keys[static_cast<std::size_t>(Key::W)] = true;
        state.SynchronizePhysicalState(physical);
        state.PublishEvents(); first.Clear(); state.Exchange(first);
        Require(first.focus_lost && first.Down(Key::Escape) && first.held[static_cast<std::size_t>(Key::W)],
            "Same-poll focus loss/queued Escape/fresh held facts were lost");
        state.ResetInput();
        Require(first.focus_lost && old.pointer_events.size() == 1, "Reset mutated already owned frames");
        state.PublishEvents(); InputFrame restored; state.Exchange(restored);
        Require(!restored.Down(Key::Escape) && restored.Down(Key::W) && !restored.focus_lost,
            "Reset replayed a press or discarded physical held state");
        state.Handle(WindowEvent(SDL_EVENT_WINDOW_FOCUS_LOST));
        physical.focused = false; physical.keys.fill(true); state.SynchronizePhysicalState(physical);
        state.PublishEvents(); restored.Clear(); state.Exchange(restored);
        Require(!restored.Down(Key::Escape) && !restored.Down(Key::W), "Unfocused global held keys leaked");
    }
}
int main() {
    try { KeysAndHandoff(); PendingAndFocus(); InventoryOrder(); std::cout << "Owned input facts, pending events and focus handoff passed\n"; return 0; }
    catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}
