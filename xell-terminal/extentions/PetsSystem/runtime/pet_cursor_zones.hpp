#pragma once
// Head-look ring + paw perch trigger.
//
//   d(head) > n            : Outside  -> head returns to rest
//   m < d(head) <= n       : Watch    -> head tracks cursor (faded near n)
//   d(head) <= m           : Inner    -> reserved for petting / shoo / other interactions
//   d(paw) <= pawRadius    : Paw      -> dwell here slowly and the pet hops onto the cursor
//
// All boundaries have hysteresis so the state never flickers on an edge.

#include "pet_types.hpp"

#include <glm/glm.hpp>

namespace xell::pets
{
    enum class CursorZone : std::uint8_t
    {
        Outside,
        Watch,
        Inner,
        Paw
    };

    struct CursorZoneState
    {
        CursorZone zone = CursorZone::Outside;
        bool insideOuter = false;
        bool insideInner = false;
        bool atPaw = false;
        float lookWeight = 0.0f; // smoothed 0..1
        float perchDwell = 0.0f;
        float perchCooldown = 0.0f;
        float innerTime = 0.0f; // seconds the cursor has stayed in Inner/Paw
    };

    struct CursorZoneInput
    {
        glm::vec2 head{0.0f};
        glm::vec2 paw{0.0f};
        glm::vec2 cursor{0.0f};
        float cursorSpeed = 0.0f;
        bool cursorActive = false;
        float dt = 0.0f;
    };

    void updateCursorZone(CursorZoneState &st, const CursorZoneInput &in, const PetPersonality &p);

    inline bool perchReady(const CursorZoneState &st, const PetPersonality &p)
    {
        return st.perchCooldown <= 0.0f && st.perchDwell >= p.perchDwellSec;
    }
} // namespace xell::pets
