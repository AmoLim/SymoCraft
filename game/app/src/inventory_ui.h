// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <symocraft/platform/window.h>
#include <symocraft/scene/character_mesh.h>
#include <symocraft/simulation/session.h>

namespace SymoCraft::Application::Detail {
    struct Box {
        float x{}, y{}, w{}, h{};
        bool Contains(double px, double py) const { return x <= px && px < x+w && y <= py && py < y+h; }
    };
    enum class Region { Outside, Grid, Gear, Hotbar, Sort };
    struct Hit {
        Region region{};
        Simulation::Cell cell{};
        int index{};
        bool operator==(const Hit&) const = default;
    };
    struct InventoryLayout {
        Box panel, grid, sort;
        std::array<Box, 2> gear;
        std::vector<Box> hotbar;
        float unit{}, step{};
        InventoryLayout(int width, int height, const Simulation::PlayerInventory& player);
        Box Cells(Simulation::Cell anchor, int w = 1, int h = 1) const;
        Hit Locate(double x, double y) const;
    };
    struct Drag {
        Simulation::InventoryVersion version;
        Simulation::Cell source{}, offset{};
        Simulation::EquipmentSlot slot = Simulation::EquipmentSlot::None;
        std::string id;
        bool split{}, rotated{};
        std::uint64_t count{}, maximum{};
    };
    struct InventoryView {
        Simulation::InventorySnapshot inventory;
        std::optional<Drag> drag;
        Hit hover;
        bool open{};
        Simulation::InventoryError feedback{}, preview{};
        Simulation::Cell Anchor() const;
    };
    Simulation::InventoryConfig ReadInventoryConfig();
    CharacterMeshData DrawInventory(const InventoryLayout& layout, const InventoryView& view,
                                    const Simulation::InventoryConfig& rules);
    struct InventoryRouting {
        bool close_window{}, cursor_changed{}, suppress_world{}, block_left{}, block_right{};
    };
    class InventoryUi {
    public:
        InventoryRouting Route(Simulation::SimulationSession& session, const InputFrame& input, int width, int height);
        void ResetGestures();
        const InventoryView& View() const { return view_; }
        // Nothing is uploaded until the visible state or drawable size changes.
        std::optional<CharacterMeshData> Redraw(Simulation::SimulationSession& session, int width, int height);
    private:
        void Refresh(Simulation::SimulationSession& session, int width, int height);
        std::optional<Simulation::InventoryEdit> Drop() const;
        void Press(const Simulation::InventoryConfig& config, bool right);
        InventoryView view_;
        std::optional<InventoryLayout> layout_;
        int width_{}, height_{};
        bool dirty_ = true, block_left_{}, block_right_{}, sorting_{};
        double scroll_{};
    };
}
