#include "pet_cursor_zones.hpp"

#include <algorithm>

namespace xell::pets
{
    namespace
    {
        float smoothstep(float e0, float e1, float x)
        {
            const float t = std::clamp((x - e0) / (e1 - e0), 0.0f, 1.0f);
            return t * t * (3.0f - 2.0f * t);
        }
    } // namespace

    void updateCursorZone(CursorZoneState &st, const CursorZoneInput &in, const PetPersonality &p)
    {
        st.perchCooldown = std::max(0.0f, st.perchCooldown - in.dt);

        float target = 0.0f;
        if (!in.cursorActive)
        {
            st.insideOuter = st.insideInner = st.atPaw = false;
            st.zone = CursorZone::Outside;
            st.perchDwell = 0.0f;
            st.innerTime = 0.0f;
        }
        else
        {
            const float dHead = glm::length(in.cursor - in.head);
            const float dPaw = glm::length(in.cursor - in.paw);
            const float outer = p.baseAwarenessPx;
            const float inner = p.headLookInnerPx;
            const float h = p.zoneHysteresisPx;

            st.insideOuter = st.insideOuter ? (dHead <= outer + h) : (dHead < outer);
            st.insideInner = st.insideInner ? (dHead <= inner + h) : (dHead < inner);
            st.atPaw = st.atPaw ? (dPaw <= p.perchPawRadiusPx * 1.5f) : (dPaw < p.perchPawRadiusPx);

            st.zone = st.atPaw         ? CursorZone::Paw
                      : st.insideInner ? CursorZone::Inner
                      : st.insideOuter ? CursorZone::Watch
                                       : CursorZone::Outside;

            switch (st.zone)
            {
            case CursorZone::Watch:
                // full weight inside the ring, fading out over the last ~24 px before n
                target = 1.0f - smoothstep(outer - 24.0f, outer + h, dHead);
                break;
            case CursorZone::Inner:
            case CursorZone::Paw:
                target = p.innerLookWeight;
                break;
            case CursorZone::Outside:
                break;
            }

            st.perchDwell = (st.atPaw && in.cursorSpeed < p.perchMaxCursorSpeed) ? st.perchDwell + in.dt : 0.0f;
            st.innerTime = (st.zone == CursorZone::Inner || st.zone == CursorZone::Paw) ? st.innerTime + in.dt : 0.0f;
        }

        // Smooth so crossing m or n never snaps the head.
        st.lookWeight += (target - st.lookWeight) * std::min(1.0f, in.dt * 6.0f);
    }
} // namespace xell::pets
