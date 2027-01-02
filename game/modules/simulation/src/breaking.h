// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <symocraft/simulation/session.h>
#include <algorithm>
#include <cmath>

namespace SymoCraft::Simulation::Detail {
    struct BreakProgress {
        World::HarvestTarget target{};
        double duration{};
        double elapsed{};

        static std::optional<BreakProgress> Begin(const ContentDefinitions& content,
                                                  const World::HarvestTarget& target, double efficiency) {
            const auto it = content.mineable.find(target.block_id);
            if (it == content.mineable.end()) return std::nullopt;
            if (!std::isfinite(efficiency) || efficiency <= 0)
                throw Rejected("Break efficiency must be finite and positive");
            const double duration = it->second.hardness / efficiency;
            if (!std::isfinite(duration) || duration <= 0)
                throw Rejected("Effective break duration must be finite and positive");
            return BreakProgress{target, duration};
        }

        bool Advance(float rule_seconds) noexcept {
            elapsed = std::min(duration, elapsed + rule_seconds);
            return elapsed >= duration;
        }
    };
}
