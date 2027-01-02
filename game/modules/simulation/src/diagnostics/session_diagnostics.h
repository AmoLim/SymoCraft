#pragma once
#include <symocraft/simulation/session.h>
#include <symocraft/simulation/component.h>

namespace SymoCraft::Simulation::Detail {
    struct MotionDiagnostics {
        PlayerPose pose;
        Physics::RigidBody body;
        Character::CharacterComponent character;
        LensState lens;
    };
    struct SessionDiagnostics {
        SessionState state;
        double budget_seconds;
        float edit_cooldown;
        bool resume_pending;
        std::optional<MotionDiagnostics> motion;
        int selected_slot{-1};
        std::string binding;
        std::optional<World::BlockId> material;
    };
    // Production-owned adapter, authorized to narrow root tests only. No stored borrows.
    struct SessionDiagnosticsAdapter {
        static SessionDiagnostics Capture(const SimulationSession& session);
        // Exercise publication on owned copies. No access to mutable session state.
        static InventorySnapshot AfterPlacement(World::EditResult result, InventorySnapshot before,
                                                InventorySnapshot prepared);
    };
}
