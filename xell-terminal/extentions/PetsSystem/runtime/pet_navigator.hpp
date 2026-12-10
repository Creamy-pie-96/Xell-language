#pragma once
// Surface graph built from the IDE's layout: multi-hop routes, surface
// preferences per species, and spatial queries (ledge above, surface under, ...).

#include "pet_types.hpp"

#include <glm/glm.hpp>

#include <cstddef>
#include <random>
#include <vector>

namespace xell::pets
{
    struct NavSurface
    {
        SurfaceId id{};
        float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f; // y is the walkable top edge
        xterm::SurfaceKind kind{};
        float right() const { return x + w; }
        glm::vec2 center() const { return {x + w * 0.5f, y}; }
    };

    struct JumpAbility
    {
        float maxRise = 220.0f;
        float maxGap = 260.0f;
    };

    struct PickQuery
    {
        const PetPersonality *personality = nullptr;
        glm::vec2 from{0.0f};
        bool hasCurrent = false;
        SurfaceId current{};
        bool excludeCurrent = false;
        bool hasExclude = false;
        SurfaceId exclude{};
        glm::vec2 avoid{0.0f};
        float avoidRadius = 0.0f;
        float minWidth = 40.0f;
        JumpAbility jump{};
        bool requireRoute = true;
    };

    class PetNavigator
    {
    public:
        void setSurfaces(const xterm::SurfaceRect *rects, std::size_t count, float viewportW, float viewportH);

        const std::vector<NavSurface> &surfaces() const { return surfaces_; }
        const NavSurface *find(SurfaceId id) const;
        float viewportW() const { return vw_; }
        float viewportH() const { return vh_; }

        bool reachable(const NavSurface &from, const NavSurface &to, const JumpAbility &j) const;
        // out = [from, ..., to]. false when no route within kMaxHops.
        bool planRoute(SurfaceId from, SurfaceId to, const JumpAbility &j, std::vector<SurfaceId> &out) const;

        const NavSurface *surfaceUnder(glm::vec2 p) const;
        const NavSurface *nearestOfKind(glm::vec2 p, xterm::SurfaceKind kind) const;
        const NavSurface *ledgeAbove(glm::vec2 p, float minClear, float maxRise) const;
        const NavSurface *codeLineAt(glm::vec2 caret) const;
        const NavSurface *pickPreferred(const PickQuery &q, std::minstd_rand &rng) const;

        static float clampX(const NavSurface &s, float x, float margin);

        static constexpr int kMaxHops = 8;

    private:
        int indexOf(SurfaceId id) const;

        std::vector<NavSurface> surfaces_;
        float vw_ = 1280.0f;
        float vh_ = 720.0f;
    };
} // namespace xell::pets
