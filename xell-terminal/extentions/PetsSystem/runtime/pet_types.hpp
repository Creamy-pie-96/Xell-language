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
    inline constexpr int kMaxPulses = 16;    // active event pulses in SessionMemory
    inline constexpr int kMaxRestSpots = 10; // recent rest spots per pet
    inline constexpr float kPetTopMargin = 8.0f; // keep this much screen above a pet's head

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

        // --- goal rhythm ---
        float goalBoredomSec = 30.0f;  // a goal loses its appeal over this long of doing it
        float goalRecoverySec = 45.0f; // ...and regains it over this long of doing something else
        float goalStickiness = 0.08f;  // small bonus for the current goal (stops flapping)
        float awakeDrain = 0.004f;     // energy/s lost just being awake (so it does get sleepy)
        float moveDrain = 0.012f;      // extra energy/s while moving
        float turnRateDegPerSec = 360.0f; // how fast the body turns around

        // --- surface utility field (panel-agnostic; see PetNavigator::pickPreferred) ---
        float muY = 0.5f, sigmaY = 0.25f;     // preferred vertical band (normalised 0..1) + tolerance
        float dPref = 200.0f, sigmaD = 100.0f; // preferred orbit radius (px) around the user's focus
        float wHeight = 0.5f, wMind = 0.5f, wOpen = 0.5f, wInteract = 0.5f;
        float wBoredom = 1.0f;
        float tauMemSec = 25.0f;               // boredom memory / decay time
        float temperature = 0.35f;             // softmax T: low = picky, high = restless
        float moodPhase = 0.0f;                // phi0 of the slow mood sinusoids
        float lowEnergyAloofness = 0.0f; // >0: ignores the cursor when tired (Cat)
        float crowdAversion = 1.0f;      // 0 = ignores clutter; 1 = a stack of N close surfaces counts as one
        float wFocus = 1.0f;             // pull toward a behaviour's point of interest (diagnostic, caret)

        // --- hops (all heights in px; the UI top always caps them) ---
        float hopPx = 30.0f;        // personal in-place hop height (cheers, tricks); sites scale it
        float hopArcPx = 52.0f;     // extra arc above the higher end of a hop to another surface
        float hopDropArcPx = 18.0f; // pop-off height when hopping down
        float hopMinArcPx = 10.0f;  // an in-place hop lower than this is skipped
        float hopDriftPx = 36.0f;   // sideways drift of a hop down (so it isn't a vertical bounce)
        float hopMaxVx = 420.0f;
        float evadeHopPx = 110.0f;  // shoo: how far it springs sideways

        // --- body & personal space ---
        float bodyHalfWidthFrac = 0.26f; // fallback until the model's bounding box is measured
        float personalSpacePx = 30.0f;   // gap kept from other pets
        float separationSpeed = 45.0f;   // px/s when stepping out of another pet's space

        // --- obstacles in the way (caret, other pets): initial affinities, learned from outcomes ---
        float obstacleWait = 0.5f;
        float obstacleHop = 0.5f;
        float obstacleDetour = 0.3f;
        float obstaclePatienceSec = 1.6f; // how long a wait lasts before it counts as failed
        float obstacleLearnRate = 0.25f;

        // --- petting ---
        float petWindowSec = 1.0f;      // strokes must happen within this window
        int petMinStrokes = 2;          // left + right = 2 strokes
        float petInsideFraction = 0.7f; // share of cursor samples that must be over the body
        float petPleasure = 0.8f;       // 0 = stoic, 1 = melts (scales every petting reaction)
        float petToleranceSec = 600.0f; // after this long it has had enough and leaves
        float purrHz = 9.0f;            // body vibration
        float purrAmp = 0.012f;
        float breatheHz = 0.75f;        // slow contented squash
        float breatheAmp = 0.035f;
        float petLeanDeg = 7.0f;        // leans into the hand
        float petEyeClose = 0.9f;       // how far the lids close (0..1)
        // body language while petted (full strength once the pleasure has built up; 0 = off)
        float petEyeFlutterHz = 0.0f;   // lids drift open and shut at this rate
        float petEyeFlutter = 0.0f;     // ...this deep (0..1 of the closed amount)
        float petHeadTiltDeg = 0.0f;    // head rolls toward the hand
        float petNuzzleDeg = 0.0f;      // head pushes down into the hand
        float petEarBackDeg = 0.0f;     // ears fold back
        float petEarSplayDeg = 0.0f;    // ears slide out to the sides
        float petTailWagHz = 0.0f;
        float petTailWagDeg = 0.0f;
        float petTailLiftDeg = 0.0f;    // tail rises above the back (shows from the front) and swishes up/down
        float petWingDeg = 0.0f;        // wings loosen away from the body
        float petWingFlutterHz = 0.0f;  // ...and ruffle at this rate (a third of petWingDeg)
        float petPuff = 0.0f;           // feathers / fur fluff up: body grows by this fraction

        // --- emotes ---
        float emoteScale = 1.0f;
        float heartIntervalSec = 0.5f;
        float zzzIntervalSec = 2.4f;

        // --- energy ---
        float sleepRecharge = 0.09f; // energy/s while asleep

        // --- mood: valence (happy +, grumpy -) and arousal (lively +, tired -), both -1..1 ---
        // Each is a smoothed weighted sum of the drives; it only feeds utilities, never picks actions.
        float moodTauSec = 8.0f;      // how quickly mood follows its inputs
        float moodKickTauSec = 25.0f; // how long a felt event (petting, a shoo) colours the mood
        float valBaseline = 0.10f;
        float valAffection = 0.9f;    // affection 0..1 -> +
        float valAnnoyance = 1.3f;    // annoyance 0..1 -> -
        float valEnergy = 0.25f;      // well rested -> a bit happier
        float valPlace = 0.5f;        // standing on a loved / disliked spot
        float valEvents = 1.0f;       // felt events (see moodKick)
        float aroBaseline = 0.0f;
        float aroEnergy = 1.3f;
        float aroMischief = 0.6f;
        float aroSocial = 0.3f;
        float aroActivity = 0.3f;     // the user being busy livens it up
        float moodPetGain = 0.4f;     // a happy pet enjoys petting more (scales petPleasure)
        float moodHopGain = 0.5f;     // a lively pet cheers higher
        float humThreshold = 0.55f;   // valence above this, idle: hums now and then (note emote)
        float humIntervalSec = 16.0f;
        float huffThreshold = -0.35f; // valence below this: huffs now and then (puff emote)
        float huffIntervalSec = 12.0f;
        // how much a felt event moves the mood (valence kick; fades over moodKickTauSec)
        float kickPetted = 0.5f;      // per second of petting
        float kickShooed = -0.8f;
        float kickTreat = 0.3f;
        float kickBuildPassed = 0.3f;
        float kickBuildFailed = -0.3f;
        float kickHardLanding = -0.2f;
        float kickPlayedWell = 0.5f;  // a nuzzle / tag / nap together that went well
        float kickPokedAwake = -0.5f;
        float kickRefused = -0.25f;   // its invitation was turned down
        float kickLeftAlone = -0.12f; // another pet walked off from it

        // mood -> goal utility: score += V * valence + A * arousal
        float moodPatrolV = 0.05f, moodPatrolA = 0.15f;
        float moodExploreV = 0.10f, moodExploreA = 0.35f;
        float moodCozyV = 0.25f, moodCozyA = -0.10f;
        float moodSleepV = 0.0f, moodSleepA = -0.45f;
        float moodQuirkV = 0.10f, moodQuirkA = 0.0f;
        float moodTeaseV = 0.15f, moodTeaseA = 0.30f;
        float moodSocialV = 0.20f, moodSocialA = 0.15f;

        // --- other pets: interactions picked by both moods (see SocialDirector::propose) ---
        float wNuzzle = 1.0f;    // happy + happy: snuggle, hearts between them
        float wPoke = 1.0f;      // lively + playful vs a tired / sleeping one
        float wCurlUp = 1.0f;    // both tired: nap side by side
        float wTag = 1.0f;       // both lively: chase
        float wStepAway = 1.0f;  // grumpy with someone too close: leaves
        float socialRangePx = 380.0f; // how far it looks for a partner
        float refuseBias = 0.15f;     // how readily it turns down an invitation
        float likingBaseline = 0.2f;  // where liking drifts back to (-1..1)
        float likingGain = 0.12f;     // after a good time together
        float likingLoss = 0.18f;     // after being poked awake, refused, left
        float likingTauSec = 900.0f;  // drift back to baseline
        float wLiking = 0.5f;         // liked pets attract destination picks, disliked repel

        // --- places it remembers (grid over the window; good things +, bad things -) ---
        float wPlace = 0.6f;            // pull of a remembered spot in destination picks
        float placeHalfLifeSec = 1800.0f;
        float placeSigma = 0.06f;       // spread of a memory (fraction of the window)
        float placePetted = 0.25f;      // per second of petting
        float placeSlept = 0.02f;       // per second of sleep
        float placeTreat = 0.3f;
        float placeShooed = -0.6f;
        float placeHardLanding = -0.3f;
        float placeSleepBoost = 2.0f;   // how much more the bed choice cares about it
    };

    // Kinds of emote a pet can show (the brain decides; EmoteSystem only draws).
    enum class EmoteKind : std::uint8_t
    {
        None = 0,
        Hearts,
        Zzz,
        Puff,
        Spark,
        Note,
        Count
    };

    // Shape of the emote animations (shared by all species). Sizes / distances are fractions of
    // the pet's display size. Rates and overall scale are per species (PetPersonality).
    struct EmoteTuning
    {
        float heartSize = 0.24f;
        float heartGrowSec = 0.26f;
        float heartHoldSec = 0.60f;
        float heartPopSec = 0.20f;
        float heartRise = 0.32f;
        float heartSpread = 0.14f;
        float heartTiltDeg = 14.0f;
        float heartStartX = 0.10f;
        float heartStartY = 0.12f;

        float zSize = 0.22f;
        float zStartScale = 0.35f;
        float zStaggerSec = 0.40f;
        float zLifeSec = 1.55f;
        float zPopSec = 0.18f;
        float zRise = 0.42f;
        float zDrift = 0.14f;
        float zSway = 0.035f;
        float zTiltDeg = -12.0f;
        float zStartX = 0.10f;
        float zStartY = 0.08f;

        float puffSize = 0.22f;   // annoyed huff: puffs out from the face, swells, fades
        float puffLifeSec = 0.9f;
        float puffDrift = 0.22f;
        float puffRise = 0.06f;

        float sparkSize = 0.24f;  // irritated spark: snaps in, spins, pops
        float sparkLifeSec = 0.6f;
        float sparkSpinDeg = 140.0f;
        float sparkRise = 0.10f;

        float noteSize = 0.20f;   // happy hum: floats up with a sway
        float noteLifeSec = 1.7f;
        float noteRise = 0.45f;
        float noteSway = 0.05f;
        float noteTiltDeg = 12.0f;

        float popRingScale = 1.7f;
        float endFadeSec = 0.2f;  // when the reason for an emote ends, live ones fade this fast
    };

    // Shared rules of pet-to-pet interactions (distances in px, times in seconds).
    struct SocialTuning
    {
        float utilityScale = 1.0f;     // social utility vs idle goals
        float acceptSharpness = 6.0f;  // partner's yes/no: sigmoid steepness
        float sessionCooldownSec = 45.0f;
        float partnerCooldownSec = 6.0f;
        float nuzzleGapPx = 30.0f;
        float nuzzleSec = 4.0f;
        float napSidePx = 48.0f;
        float pokeApproachPx = 40.0f;
        float tagTouchPx = 46.0f;
        float tagChaseSec = 3.5f;
        float fleeAvoidPx = 120.0f;
        float stepAwayPx = 90.0f;
        float stepAwayTriggerMul = 2.5f; // "too close" = this many personal spaces
        float approachTimeoutSec = 10.0f;
        float inviteTimeoutSec = 2.0f;   // waits this long for an answer
        float moodMatchGain = 2.5f;      // scales the mood products in the interaction utilities
    };

    PetPersonality defaultPersonality(PetSpecies s);
    const char *speciesModelFile(PetSpecies s);
} // namespace xell::pets
