// SPDX-License-Identifier: Apache-2.0
#include "inventory_ui.h"
#include <symocraft/assets/asset_paths.h>
#include <symocraft/foundation/document_io.h>
#include <algorithm>
#include <cmath>
#include <limits>

namespace SymoCraft::Application::Detail {
    using namespace Simulation;
    namespace {
        int Number(const Data::Value& node, std::string_view name) {
            const auto& value = node[name].storage();
            if (auto n = std::get_if<std::uint64_t>(&value); n && *n <= INT_MAX) return static_cast<int>(*n);
            if (auto n = std::get_if<std::int64_t>(&value); n && *n >= 0 && *n <= INT_MAX) return static_cast<int>(*n);
            throw std::invalid_argument("Invalid inventory number: " + std::string(name));
        }
    }
    InventoryConfig ReadInventoryConfig() {
        const auto data = Data::LoadYamlFile(Assets::Resolve("configs/inventory.yaml"));
        InventoryConfig config;
        config.columns = Number(data, "columns");
        config.rows = Number(data, "rows");
        config.hotbar_slots = Number(data, "hotbar_slots");
        config.npc_cells = Number(data, "npc_cells");
        for (const auto& node : std::get<Data::Value::Sequence>(data["items"].storage())) {
            ItemDefinition item;
            item.id = node["id"].as<std::string>();
            item.category = node["category"].as<std::string>();
            item.width = Number(node, "width");
            item.height = Number(node, "height");
            item.stack_limit = Number(node, "limit");
            item.rotatable = std::get<bool>(node["rotate"].storage());
            if (node["slot"]) {
                auto slot = node["slot"].as<std::string>();
                if (slot == "back") item.slot = EquipmentSlot::Back;
                else if (slot == "waist") item.slot = EquipmentSlot::Waist;
                else throw std::invalid_argument("Unknown equipment slot for " + item.id);
            }
            if (node["extra_rows"]) item.extra_rows = Number(node, "extra_rows");
            if (node["extra_slots"]) item.extra_slots = Number(node, "extra_slots");
            config.items.push_back(std::move(item));
        }
        for (const auto& node : std::get<Data::Value::Sequence>(data["initial"].storage()))
            config.initial_player.push_back({node["id"].as<std::string>(), static_cast<std::uint64_t>(Number(node, "count"))});
        for (const auto& id : std::get<Data::Value::Sequence>(data["hotbar"].storage()))
            config.initial_bindings.push_back(id.as<std::string>());
        return config;
    }

    InventoryLayout::InventoryLayout(int width, int height, const PlayerInventory& player) {
        const float w = 192.f + 64.f * std::max(8, player.columns);
        const float h = 48.f + 64.f * std::max(4, player.rows);
        const float screen_w = static_cast<float>(width), screen_h = static_cast<float>(height);
        unit = std::min({screen_w / std::max(w + 48, 72.f * player.unlocked + 32),
                         screen_h / (h + 154.f), std::clamp(screen_h/640.f,1.f,1.45f)});
        step = 64*unit;
        panel = {std::round((screen_w-w*unit)/2), std::round((screen_h-(h+100)*unit)/2), w*unit, h*unit};
        grid = {panel.x+168*unit, panel.y+22*unit, step*player.columns, step*player.rows};
        sort = {panel.x+24*unit, grid.y+grid.h-44*unit, 120*unit, 42*unit};
        const float slot_height = (grid.h-60*unit)/2;
        for (int i = 0; i < 2; ++i)
            gear[i] = {panel.x+24*unit, grid.y+(slot_height+8*unit)*i, 120*unit, slot_height};
        for (int i = 0; i < player.unlocked; ++i)
            hotbar.push_back({(screen_w-72*unit*player.unlocked)/2 + (72*i+2)*unit,
                              screen_h-96*unit, 68*unit, 68*unit});
    }
    Box InventoryLayout::Cells(Cell anchor, int w, int h) const {
        return {grid.x + step*anchor.x, grid.y + step*anchor.y, step*w, step*h};
    }
    Hit InventoryLayout::Locate(double x, double y) const {
        if (grid.Contains(x,y)) return {Region::Grid, {int((x-grid.x)/step), int((y-grid.y)/step)}};
        if (sort.Contains(x,y)) return {Region::Sort};
        for (int i = 0; i < 2; ++i) if (gear[i].Contains(x,y)) return {Region::Gear, {}, i};
        for (size_t i = 0; i < hotbar.size(); ++i)
            if (hotbar[i].Contains(x,y)) return {Region::Hotbar, {}, static_cast<int>(i)};
        return {};
    }
    Cell InventoryView::Anchor() const {
        return {hover.cell.x - drag->offset.x, hover.cell.y - drag->offset.y};
    }
    void InventoryUi::ResetGestures() {
        view_.drag.reset();
        view_.hover = {};
        view_.feedback = view_.preview = InventoryError::None;
        sorting_ = false;
        scroll_ = 0;
        block_left_ = block_right_ = true;
        dirty_ = true;
    }
    void InventoryUi::Refresh(SimulationSession& session, int width, int height) {
        const auto version = session.VersionOf(session.PlayerEntity());
        if (version.actor != view_.inventory.actor) {
            ResetGestures();
            view_.open = false;
            block_left_ = block_right_ = false;
        }
        const bool changed = version != view_.inventory.Version();
        if (changed) view_.inventory = session.InspectInventory(version.actor);
        if (!layout_ || changed || width != width_ || height != height_) {
            if (width != width_ || height != height_) view_.hover = {};
            width_ = width;
            height_ = height;
            layout_.emplace(width, height, *view_.inventory.player);
            dirty_ = true;
        }
    }
    void InventoryUi::Press(const InventoryConfig& config, bool right) {
        if (view_.drag || sorting_) return;
        view_.feedback = InventoryError::None;
        const auto& player = *view_.inventory.player;
        Drag drag;
        drag.version = view_.inventory.Version();
        const auto at = view_.hover;
        if (at.region == Region::Grid) {
            const auto* stack = StackAt(config, player, at.cell);
            if (!stack || (right && stack->item.quantity == 1)) return;
            drag.source = stack->cell;
            drag.offset = {at.cell.x-stack->cell.x, at.cell.y-stack->cell.y};
            drag.id = stack->item.id;
            drag.rotated = stack->rotated;
            drag.split = right;
            drag.maximum = stack->item.quantity - 1;
            drag.count = right ? stack->item.quantity/2 : stack->item.quantity;
        } else if (!right && at.region == Region::Gear) {
            drag.id = player.equipment[at.index];
            if (drag.id.empty()) return;
            drag.slot = static_cast<EquipmentSlot>(at.index);
            drag.count = 1;
        } else {
            sorting_ = !right && at.region == Region::Sort;
            return;
        }
        view_.drag = std::move(drag);
        scroll_ = 0;
    }
    std::optional<InventoryEdit> InventoryUi::Drop() const {
        const auto& drag = *view_.drag;
        const auto& hit = view_.hover;
        if (hit.region == Region::Grid) {
            const auto kind = drag.slot == EquipmentSlot::None ? EditKind::Move : EditKind::Unequip;
            return InventoryEdit{kind, drag.source, view_.Anchor(), drag.split ? drag.count : 0,
                                 drag.rotated, 0, drag.slot};
        }
        if (drag.slot != EquipmentSlot::None) return {};
        if (hit.region == Region::Hotbar) return InventoryEdit{EditKind::Bind, drag.source, {}, 0, false, hit.index};
        if (hit.region == Region::Gear && !drag.split)
            return InventoryEdit{EditKind::Equip, drag.source, {}, 0, false, 0, static_cast<EquipmentSlot>(hit.index)};
        return {};
    }

    InventoryRouting InventoryUi::Route(SimulationSession& session, const InputFrame& input, int width, int height) {
        Refresh(session, width, height);
        InventoryRouting route;
        route.suppress_world = view_.open;
        auto commit = [&](InventoryVersion version, const InventoryEdit& edit) {
            view_.feedback = session.EditInventory(version, edit);
            Refresh(session, width, height);
            dirty_ = true;
        };
        for (const auto& event : input.pointer_events) {
            if (event.kind == InputKind::KeyPress && (event.key == Key::I || event.key == Key::Escape)) {
                if (!view_.open && event.key == Key::Escape) {
                    route.close_window = true;
                    return route;
                }
                view_.open = !view_.open;
                ResetGestures();
                route.cursor_changed = route.suppress_world = true;
                continue;
            }
            if (event.kind == InputKind::Release) (event.right ? block_right_ : block_left_) = false;
            if (event.kind == InputKind::Wheel && std::isfinite(event.scroll_y)) {
                double steps{};
                scroll_ = std::modf(scroll_ + event.scroll_y, &steps);
                if (!steps) continue;
                if (!view_.open) {
                    const auto& player = *view_.inventory.player;
                    const auto n = player.unlocked;
                    const auto index = (static_cast<std::int64_t>(player.selected) + n - int(std::fmod(steps, n))) % n;
                    commit(view_.inventory.Version(), {EditKind::Select, {}, {}, 0, false, static_cast<int>(index)});
                } else if (view_.drag && view_.drag->split) {
                    auto& drag = *view_.drag;
                    drag.count = static_cast<std::uint64_t>(std::clamp(double(drag.count) + steps, 1., double(drag.maximum)));
                    dirty_ = true;
                }
                continue;
            }
            if (event.kind == InputKind::KeyPress) {
                if (!view_.open && event.key >= Key::Digit1 && event.key <= Key::Digit9) {
                    const int index = int(event.key) - int(Key::Digit1);
                    if (index < view_.inventory.player->unlocked)
                        commit(view_.inventory.Version(), {EditKind::Select, {}, {}, 0, false, index});
                } else if (view_.open && view_.drag && event.key == Key::R) {
                    auto& drag = *view_.drag;
                    if (session.InventoryRules().Find(drag.id)->rotatable) {
                        drag.rotated = !drag.rotated;
                        std::swap(drag.offset.x, drag.offset.y);
                    } else view_.feedback = InventoryError::RotationForbidden;
                    dirty_ = true;
                }
                continue;
            }
            if (!view_.open) continue;
            const auto hit = layout_->Locate(event.x, event.y);
            if (hit != view_.hover) { view_.hover = hit; dirty_ = true; }
            if (event.kind == InputKind::Press) {
                Press(session.InventoryRules(), event.right);
                dirty_ = true;
            }
            if (event.kind != InputKind::Release) continue;
            if (sorting_ && !event.right) {
                sorting_ = false;
                if (hit.region == Region::Sort) commit(view_.inventory.Version(), {EditKind::Organize});
            } else if (view_.drag && view_.drag->split == event.right) {
                if (const auto request = Drop()) commit(view_.drag->version, *request);
                else view_.feedback = InventoryError::InvalidTarget;
                view_.drag.reset();
                dirty_ = true;
            }
        }
        route.block_left = block_left_ = block_left_ && input.left_button;
        route.block_right = block_right_ = block_right_ && input.right_button;
        return route;
    }
    std::optional<CharacterMeshData> InventoryUi::Redraw(SimulationSession& session, int width, int height) {
        Refresh(session, width, height);
        if (!dirty_) return {};
        if (view_.drag) {
            const auto edit = Drop();
            view_.preview = edit ? session.PreviewInventory(view_.drag->version, *edit) : InventoryError::InvalidTarget;
        }
        dirty_ = false;
        return DrawInventory(*layout_, view_, session.InventoryRules());
    }
}
