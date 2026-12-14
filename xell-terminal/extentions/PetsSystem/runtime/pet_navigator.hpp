#pragma once
// Surface graph built from the IDE's layout: multi-hop routes, surface
// preferences per species, and spatial queries (surface under, code line at caret, ...).

#include "pet_environment.hpp"
#include "pet_memory.hpp"
#include "pet_types.hpp"

#include <glm/glm.hpp>

#include <array>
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

        // --- derived on layout change only (never per frame) ---
        static constexpr int kMaxAnchors = 5;
        int anchorCount = 0;
        std::array<float, kMaxAnchors> anchorX{};    // landing x candidates (wide surfaces get 3-5)
        std::array<float, kMaxAnchors> anchorHead{}; // free vertical space above each anchor
        float bestAnchorX = 0.0f;                    // anchor with the most headroom
        float headroom = 0.0f;                       // headroom at bestAnchorX
        bool usable = true;                          // inside the UI (the title bar's lower edge counts)
        int density = 0;                             // other surfaces within the crowd radius (text stacks)
        // cached local hop targets: upLeft, upRight, downLeft, downRight (index into surfaces(), -1 = none)
        std::array<int, 4> neighbor{-1, -1, -1, -1};

        float right() const { return x + w; }
        glm::vec2 center() const { return {x + w * 0.5f, y}; }
    };

    struct JumpAbility
    {
        float maxRise = 220.0f;
        float maxGap = 260.0f;
    };

    enum NeighborDir : int
    {
        UpLeft = 0,
        UpRight = 1,
        DownLeft = 2,
        DownRight = 3
    };

    // Everything the utility field needs from the session / pet, snapshotted (no heap).
    struct FieldPulse
    {
        glm::vec2 pos{0.0f};
        float amp = 0.0f; // already decayed
        float sigma = 160.0f;
    };
    struct FieldRest
    {
        glm::vec2 pos{0.0f};
        float weight = 0.0f; // dwell factor * time decay
    };
    struct FieldInputs
    {
        bool hasMind = false;
        glm::vec2 mind{0.0f};
        float activity = 0.0f;
        std::array<FieldPulse, kMaxPulses> pulses{};
        int pulseCount = 0;
        std::array<FieldRest, kMaxRestSpots> rests{};
        int restCount = 0;
        float timeSec = 0.0f;
    };

    struct PickQuery
    {
        FieldInputs field{};
        const PetPersonality *personality = nullptr;
        glm::vec2 from{0.0f};
        bool hasCurrent = false;
        SurfaceId current{};
        bool excludeCurrent = false;
        bool hasExclude = false;
        SurfaceId exclude{};
        glm::vec2 avoid{0.0f};
        float avoidRadius = 0.0f;
        // optional point of interest (diagnostic, caret): + wFocus * gauss(dist / focusSigma)
        bool hasFocus = false;
        glm::vec2 focus{0.0f};
        float focusSigma = 160.0f;
        // other pets: spots where this body would overlap one are never picked
        const std::vector<AgentBox> *agents = nullptr;
        std::uint32_t self = 0;
        std::uint32_t ignore = 0;
        BodyBox body{};
        float personalSpace = 0.0f;
        // remembered places: + placeWeight * value of the spot (-1..1)
        const PlaceMap *places = nullptr;
        float placeWeight = 0.0f;
        // other pets by species: + likingWeight * liking * gauss(dist / likingSigma)
        const std::array<float, kSpeciesCount> *liking = nullptr;
        float likingWeight = 0.0f;
        float likingSigma = 220.0f;
        float minWidth = 40.0f;
        JumpAbility jump{};
        bool requireRoute = true;
    };

    class PetNavigator
    {
    public:
        // Sprite height + top margin: surfaces whose feet are above margin+height are unusable.
        void setSprite(float spriteH, float topMargin);
        // Surfaces closer than this count toward each other's crowd density.
        void setCrowdRadius(float px) { crowdRadius_ = px; }
        // Rebuilds headroom + hop neighbours only when the layout actually changed.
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
        const NavSurface *codeLineAt(glm::vec2 caret) const;
        const NavSurface *pickPreferred(const PickQuery &q, std::minstd_rand &rng) const;
        // Same, also returns the chosen landing x (anchor with good headroom, lightly jittered).
        const NavSurface *pickPreferredAt(const PickQuery &q, std::minstd_rand &rng, float &outX) const;
        int neighborIndex(const NavSurface &s, NeighborDir d) const { return s.neighbor[static_cast<std::size_t>(d)]; }

        static float clampX(const NavSurface &s, float x, float margin);
        static bool occupied(const std::vector<AgentBox> &agents, const PickQuery &q, float x, float y);

        static constexpr int kMaxHops = 8;

    private:
        int indexOf(SurfaceId id) const;
        void rebuildDerived();
        bool planRouteImpl(int start, int goal, const JumpAbility &j, std::vector<SurfaceId> &out, bool neighborsOnly) const;

        std::vector<NavSurface> surfaces_;
        float vw_ = 1280.0f;
        float vh_ = 720.0f;
        float spriteH_ = 96.0f;
        float topMargin_ = 8.0f;
        float crowdRadius_ = 60.0f;
        std::uint64_t layoutHash_ = 0;
    };
} // namespace xell::pets
