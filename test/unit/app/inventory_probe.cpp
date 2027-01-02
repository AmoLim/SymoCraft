// SPDX-License-Identifier: Apache-2.0
#include "application.h"
#include "application_probe.h"
#include "inventory_ui.h"
#include "startup_options.h"
#include <symocraft/assets/image.h>
#include <symocraft/renderer/types.h>
#include <SDL3/SDL.h>
#include <chrono>
#include <iostream>
#include <stdexcept>

namespace {
    using namespace SymoCraft;
    using namespace Application::Detail;
    void Require(bool value, const char* message) { if (!value) throw std::runtime_error(message); }
    struct Probe {
        SDL_Window* native;
        SDL_WindowID window;
        std::string backend;
        int stage{}, initial_width{};
        float sx{}, sy{}, yaw{}, pitch{};
        std::uint64_t revision{};
        bool complete{}, held_left{};
        void Push(SDL_Event event) { Require(SDL_PushEvent(&event), "Cannot enqueue inventory event"); }
        void KeyTap(SDL_Scancode key, bool repeat = false) {
            SDL_Event event{}; event.type = SDL_EVENT_KEY_DOWN;
            event.key.windowID = window; event.key.scancode = key; event.key.down = true;
            Push(event);
            if (repeat) { event.key.repeat = true; Push(event); }
            event.type = SDL_EVENT_KEY_UP; event.key.down = false; event.key.repeat = false; Push(event);
        }
        void Focus(bool gain) {
            SDL_Event e{}; e.type = gain ? SDL_EVENT_WINDOW_FOCUS_GAINED : SDL_EVENT_WINDOW_FOCUS_LOST;
            e.window.windowID = window; Push(e);
        }
        void Wheel(float amount) {
            SDL_Event e{}; e.type = SDL_EVENT_MOUSE_WHEEL; e.wheel.windowID = window; e.wheel.y = amount; Push(e);
        }
        void Mouse(Box b, bool down, bool right = false) {
            if (!right) held_left = down;
            SDL_Event e{}; e.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
            e.button.windowID = window; e.button.button = right ? SDL_BUTTON_RIGHT : SDL_BUTTON_LEFT;
            e.button.x = (b.x+b.w/2)*sx; e.button.y = (b.y+b.h/2)*sy; e.button.down = down; Push(e);
        }
        void Move(Box b) {
            SDL_Event e{}; e.type = SDL_EVENT_MOUSE_MOTION; e.motion.windowID = window;
            e.motion.x = (b.x+b.w/2)*sx; e.motion.y = (b.y+b.h/2)*sy;
            e.motion.xrel = 100; e.motion.yrel = 200; Push(e);
        }
        bool Observe(const InventoryView& ui, const Simulation::AdvanceResult& result,
                     const Rendering::FrameResult& frame, int width, int height) {
            int w{}, h{};
            Require(SDL_GetWindowSize(native, &w, &h), "Missing test window");
            sx = float(w)/width; sy = float(h)/height;
            const auto& inv = ui.inventory;
            const auto& player = *inv.player;
            InventoryLayout l(width, height, player);
            const auto item = [&](const std::string& id) {
                for (const auto& stack : player.stacks) if (stack.item.id == id) return l.Cells(stack.cell);
                throw std::runtime_error("Missing test item " + id);
            };
            if (frame.screenshot) {
                const auto& shot = *frame.screenshot;
                Require(shot.extent.width == unsigned(width) && shot.extent.height == unsigned(height), "Stale readback");
                Assets::WritePng("inventory-"+backend+"-"+std::to_string(stage)+".png",width,height,4,shot.pixels);
            }
            if (stage >= 3 && stage <= 12)
                Require(result.pose.yaw==yaw && result.pose.pitch==pitch && result.lens.fov==45 && !result.edit,
                        "Inventory input leaked into world");
            std::cout << "inventory stage " << stage << " extent " << width << 'x' << height
                      << " focus=" << (SDL_GetKeyboardFocus()==native) << " selected=" << player.selected
                      << " open=" << ui.open << " drag=" << ui.drag.has_value()
                      << " hit=" << result.selection.has_value() << " edit=" << (result.edit ? result.edit->id : 0)
                      << " oak=" << inv.stock.Count("oak_planks") << std::endl;
            if (backend=="opengl") {
                Require(!ui.open, "Legacy renderer opened a panel");
                if (stage++==0) {
                    KeyTap(SDL_SCANCODE_I); KeyTap(SDL_SCANCODE_2); KeyTap(SDL_SCANCODE_3);
                    KeyTap(SDL_SCANCODE_Q); KeyTap(SDL_SCANCODE_E);
                    Mouse({},true,true); Mouse({},false,true);
                } else if (stage==2) {
                    Require(player.selected==2 && result.requires_commit && result.edit && result.edit->id==8 &&
                            inv.stock.Count("oak_planks")==6, "Legacy placement or debit failed");
                } else {
                    Require(!result.edit && inv.stock.Count("oak_planks")==6, "Legacy duplicate placement");
                    complete = true;
                    KeyTap(SDL_SCANCODE_ESCAPE);
                }
                return false;
            }
            switch (stage++) {
            case 0:
                initial_width = width;
                Require(!ui.open && player.unlocked==3 && player.selected==0, "Wrong initial hotbar");
                KeyTap(SDL_SCANCODE_2); Wheel(.5f); Wheel(.5f); KeyTap(SDL_SCANCODE_1); Wheel(1); KeyTap(SDL_SCANCODE_5);
                return true;
            case 1:
                Require(player.selected==2 && result.lens.fov==45 && frame.screenshot, "Ordered hotbar input");
                KeyTap(SDL_SCANCODE_I, true);
                return true;
            case 2:
                Require(ui.open && !SDL_GetWindowRelativeMouseMode(native) && frame.screenshot, "I did not open");
                yaw = result.pose.yaw; pitch = result.pose.pitch;
                Move(l.grid); Wheel(2); KeyTap(SDL_SCANCODE_E);
                Mouse(item("pack"),true); Mouse(l.gear[0],false);
                break;
            case 3:
                Require(player.rows==6 && player.unlocked==3, "Back slot");
                Mouse(item("belt"),true); Mouse(l.gear[1],false);
                return true;
            case 4:
                Require(player.unlocked==5 && player.rows==6, "Waist slot");
                Mouse(item("seed"),true,true); Wheel(1); Mouse(l.Cells({7,5}),false,true);
                Mouse(l.Cells({7,5}),true); Mouse(l.hotbar[4],false);
                break;
            case 5:
                Require(player.bindings[4]=="seed" && player.stacks.back().item.quantity==9 &&
                        inv.stock.Count("seed")==20, "Split or aggregate binding");
                Mouse(item("stick"),true); KeyTap(SDL_SCANCODE_R); Move(l.Cells({6,5}));
                return true;
            case 6:
                Require(ui.drag && ui.drag->rotated && ui.preview==Simulation::InventoryError::NoSpace, "Invalid preview");
                Move(l.Cells({6,4})); return true;
            case 7:
                Require(ui.drag && ui.preview==Simulation::InventoryError::None &&
                        ui.candidate.primary==Simulation::InventoryFootprint{{6,4},1,2,true}, "Valid preview");
                Mouse(l.Cells({6,4}),false); break;
            case 8:
                Require(!ui.drag && ui.feedback==Simulation::InventoryError::None, "Drop failed");
                revision = inv.stock.revision;
                Mouse(item("fruit"), true); break;
            case 9:
                Require(ui.drag.has_value(), "Drag missing");
                Focus(false); Focus(true); Mouse(l.Cells({0,0}),false); break;
            case 10:
                Require(!ui.drag && result.statistics.rule_seconds==0 && inv.stock.revision==revision, "Focus recovery");
                Require(SDL_SetWindowSize(native,initial_width==960 ? 920 : 960,640), "Cannot resize"); break;
            case 11:
                if (width==initial_width) { --stage; break; }
                Mouse(l.sort,true); Mouse(l.sort,false); return true;
            case 12:
                Require(player.bindings[4]=="seed" && inv.stock.revision==revision+1 &&
                        inv.stock.Count("seed")==20 && !ui.drag && frame.screenshot, "Sort after resize");
                Mouse(item("fruit"),true); KeyTap(SDL_SCANCODE_ESCAPE, true); break;
            case 13:
                Require(!ui.drag && !ui.open && SDL_GetWindowRelativeMouseMode(native), "Escape should close only panel");
                KeyTap(SDL_SCANCODE_5); Wheel(-.5f); break;
            case 14:
                Require(player.selected==4 && result.lens.fov==45, "Expanded digit");
                Wheel(-.5f); break;
            case 15:
                Require(player.selected==0 && result.lens.fov==45, "Fractional wheel wrap");
                KeyTap(SDL_SCANCODE_I); break;
            case 16:
                Require(ui.open, "Reopen failed");
                Mouse(l.gear[0],true); Mouse(l.Cells({6,4}),false); return true;
            case 17:
                Require(frame.screenshot && ui.feedback==Simulation::InventoryError::NoSpace &&
                        player.rows==6 && player.equipment[0]=="pack", "Failed shrink did not roll back");
                Mouse(l.gear[1],true); Mouse(l.Cells({4,3}),false); break;
            case 18:
                Require(player.unlocked==3 && player.equipment[1].empty(), "Belt removal");
                Mouse(item("belt"),true); Mouse(l.gear[1],false); break;
            case 19:
                Require(player.unlocked==5 && player.bindings[4]=="seed", "Binding lost on belt removal");
                Move(item("oak_planks")); return true;
            case 20:
                Require(ui.hover.region==Region::Grid && frame.screenshot && !result.edit, "Stack hover");
                Move(l.hotbar[2]); return true;
            case 21:
                Require(ui.hover.region==Region::Hotbar && ui.hover.index==2 && frame.screenshot, "Hotbar hover");
                Mouse(l.hotbar[2],true); Move(l.hotbar[0]); return true;
            case 22:
                Require(ui.drag && ui.drag->binding==2 && ui.preview==Simulation::InventoryError::None &&
                        player.bindings[2]=="oak_planks" && frame.screenshot, "Swap preview changed contents");
                Mouse(l.hotbar[0],false);
                Mouse(l.hotbar[2],true,true); Mouse(l.hotbar[2],false,true);
                Mouse(item("oak_planks"),true); Mouse(l.hotbar[3],false);
                return true;
            case 23:
                Require(!result.edit && !ui.drag && player.selected==0 && player.bindings[0]=="oak_planks" &&
                        player.bindings[2].empty() && player.bindings[3]=="oak_planks" && frame.screenshot,
                        "Swap, unbind or duplicate binding");
                Mouse(item("chest"),true);
                {
                    const auto furnace = item("furnace");
                    Move({furnace.x+l.step,furnace.y+l.step,l.step,l.step});
                }
                return true;
            case 24:
                Require(ui.candidate.primary && ui.candidate.displaced && ui.preview==Simulation::InventoryError::None &&
                        ui.candidate.primary->width==2 && ui.candidate.displaced->height==2 && frame.screenshot,
                        "Missing two-sided swap");
                Mouse({-100,-100,1,1},false);
                KeyTap(SDL_SCANCODE_I); break;
            case 25:
                Require(!ui.open && !result.edit && inv.stock.Count("oak_planks")==7, "I did not close");
                KeyTap(SDL_SCANCODE_2); KeyTap(SDL_SCANCODE_1); KeyTap(SDL_SCANCODE_Q); KeyTap(SDL_SCANCODE_E);
                Mouse({},true,true); Mouse({},false,true); return true;
            case 26:
                Require(player.selected==0 && result.edit && result.edit->id==8 && result.requires_commit &&
                        inv.stock.Count("oak_planks")==6 && frame.screenshot, "Oak placement or debit failed");
                return true;
            case 27:
                Require(!result.edit && inv.stock.Count("oak_planks")==6 && frame.screenshot,
                        "Repaint repeated debit");
                Mouse({},true); break;
            case 28:
                Require(!result.edit, "Instant player removal");
                // The smoke frame budget must also cover the cooldown and
                // actual mining time on high frame rate backends.
                if (result.break_progress.value_or(0) <= 0) { SDL_Delay(8); --stage; break; }
                Mouse({},false); Mouse({},true); Mouse({},false); break;
            case 29:
                Require(!result.edit && !result.break_progress, "Short click started a break");
                Mouse({},true); break;
            case 30:
                Require(!result.edit && result.break_progress, "Held button was ignored");
                if (result.break_progress==0) { --stage; break; }
                Mouse({},false); Mouse({},true); break;
            case 31:
                Require(result.break_progress==0 && !result.edit, "Re-press kept prior progress");
                KeyTap(SDL_SCANCODE_I); break;
            case 32:
                Require(ui.open && !result.break_progress && !result.edit, "Mining continued while inventory open");
                KeyTap(SDL_SCANCODE_I); break;
            case 33:
                Require(!ui.open && !result.break_progress && !result.edit, "Closing triggered held button");
                Mouse({},false); break;
            case 34:
                Mouse({},true); break;
            case 35:
                Require(result.break_progress==0 && !result.edit, "Reacquired stale progress");
                break;
            case 36:
                Require(result.break_progress.has_value(), "Lost continuous aim");
                if (!result.edit) { SDL_Delay(8); --stage; break; }
                Require(result.break_progress==1 && result.edit->operation==World::EditOperation::Remove &&
                        result.requires_commit && inv.stock.Count("oak_planks")==6, "Timed removal credited inventory");
                Mouse({},false);
                complete = true;
                KeyTap(SDL_SCANCODE_ESCAPE); break;
            default: throw std::runtime_error("Escape did not exit");
            }
            return false;
        }
    };
}
int main(int argc, char** argv) {
    try {
        Require(argc==2, "Specify d3d12, vulkan or opengl");
        const std::string_view args[]{"--renderer",argv[1],"--smoke-frames","480","--seed","12",
                                      "--scene","regression","--checkpoint","positive-x"};
        SymoCraft::Application::Application app(SymoCraft::ParseStartupOptions(args),std::chrono::steady_clock::now());
        app.Initialize();
        int count{};
        auto** windows = SDL_GetWindows(&count);
        Require(windows && count==1,"Expected one window");
        Probe probe{windows[0],SDL_GetWindowID(windows[0]),argv[1]};
        SDL_free(windows);
        // Windows may initially keep a process started by a build runner in
        // the background. Start the input sequence only with real focus.
        Require(SDL_RaiseWindow(probe.native), "Cannot show test window");
        for (int i=0; i<600 && SDL_GetKeyboardFocus()!=probe.native; ++i) {
            SDL_PumpEvents();
            SDL_Delay(50);
        }
        Require(SDL_GetKeyboardFocus()==probe.native, "Select the game window to run the input probe");
        SetInventoryProbe([](void* context, const InventoryView& ui, const Simulation::AdvanceResult& result,
                             const Rendering::FrameResult& frame, int w, int h) {
            return static_cast<Probe*>(context)->Observe(ui,result,frame,w,h);
        }, &probe, &probe.held_left);
        app.Run();
        SetInventoryProbe(nullptr,nullptr);
        Require(probe.complete && app.Shutdown().Succeeded(), "Inventory probe incomplete");
        std::cout << "Inventory probe passed on " << argv[1] << '\n';
        return 0;
    } catch (const std::exception& error) {
        SetInventoryProbe(nullptr,nullptr);
        std::cerr << "Inventory probe failed: " << error.what() << '\n';
        return 1;
    }
}
