#pragma once
// Shared vocabulary for the pet brain: species, behaviours, tiers, personality.

#include "ui/extension_overlay.hpp"

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace xell::pets
{
    // Surface ids come from the IDE; follow whatever integral type it uses.
    using SurfaceId = std::decay_t<decltype(std::declval<xterm::SurfaceRect>().id)>;

    enum class PetSpecies : std::uint8_t
    {
        Cat = 0,
        Fox = 1,
        Owl = 2
    };
    inline constexpr std::size_t kSpeciesCount = 3;

    // Lower value = higher priority. A behaviour can only be interrupted by a
    // lower tier, or by the same tier with equal/higher urgency.
    enum class Tier : std::uint8_t
    {
        Reflex = 0,   // physics & hard reflexes
        Reactive = 1, // user gestures and IDE events
        Social = 2,   // scripted two-pet interactions
        Goal = 3,     // utility-scored idle goals
        None = 4
    };

    enum class Behaviour : std::uint8_t
    {
        None = 0,
        // Tier 0
        HardLanding,
        ShooedEvade,
        Perched,
        // Tier 1
        Petted,
        BuildWatch,
        BuildCelebrate,
        BuildParty,
        BuildFail,
        BuildComfort,
        BreakpointFreeze,
        InspectDiagnostic,
        TreatSnack,
        LayoutStartle,
        // Tier 2
        Social,
        // Tier 3
        Patrol,
        Explore,
        CozySupervise,
        Sleep,
        IdleQuirk,
        CursorTease,
        ClearCaretLine,
        Count
    };

    enum class CursorGesture : std::uint8_t
    {
        None,
        Petting,
        Shoo,
        Tease
    };

    Tier tierOf(Behaviour b);
    int urgencyOf(Behaviour b); // tie-break inside a tier
    const char *behaviourName(Behaviour b);
    bool isGoalThatMoves(Behaviour b);

    struct PetPersonality
    {
        // --- locomotion ---
        float walkSpeed = 110.0f;
        float runSpeed = 230.0f;
        float jumpMaxRisePx = 220.0f; // how far up a single jump can reach
        float jumpMaxGapPx = 260.0f;  // horizontal gap a single jump can clear
        bool canGlide = false;
        float glideMaxFallSpeed = 90.0f;

        // --- cursor zones (head look + perch) ---
        float baseAwarenessPx = 140.0f; // outer radius of the head-look ring (n)
        float headLookInnerPx = 46.0f;  // inner radius (m): interaction zone
        float innerLookWeight = 0.0f;   // head-look weight inside m when no behaviour owns the head
        float zoneHysteresisPx = 8.0f;
        float perchPawRadiusPx = 12.0f;
        float perchDwellSec = 0.22f;
        float perchMaxCursorSpeed = 70.0f;
        float perchBreakDist = 36.0f;
        float perchBreakSpeed = 480.0f;
        float perchCooldown = 1.5f;
        float perchBoredSec = 40.0f;
        float shooAvoidSec = 18.0f;

        // --- temperament ---
        float curiosityBase = 1.0f;
        float sociability = 0.65f;
        float playfulness = 0.60f;
        float patrolTendency = 0.55f;
        float laziness = 0.40f;
        float mischiefGain = 1.0f;

        // --- archetype goal weights (utility multipliers) ---
        float wPatrol = 1.0f;
        float wExplore = 1.0f;
        float wCozy = 1.0f;
        float wSleep = 1.0f;
        float wQuirk = 1.0f;
        float wTease = 0.0f; // chasing a teasing cursor (opt-in, Fox mostly)

        // --- surface preferences ---
        float heightPreference = 0.0f;   // -1 likes low surfaces, +1 likes the top of the viewport
        float codeLineAffinity = 0.0f;   // >0 likes CodeLineWalkable surfaces
        float openSpaceAffinity = 0.0f;  // >0 likes wide PanelTops
        float lowEnergyAloofness = 0.0f; // >0: ignores the cursor when tired (Cat)
    };

    PetPersonality defaultPersonality(PetSpecies s);
    const char *speciesModelFile(PetSpecies s);
} // namespace xell::pets
