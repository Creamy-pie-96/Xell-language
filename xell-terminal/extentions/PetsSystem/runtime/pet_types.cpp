#include "pet_types.hpp"

namespace xell::pets
{
    Tier tierOf(Behaviour b)
    {
        switch (b)
        {
        case Behaviour::HardLanding:
        case Behaviour::ShooedEvade:
        case Behaviour::Perched:
            return Tier::Reflex;
        case Behaviour::Petted:
        case Behaviour::BuildWatch:
        case Behaviour::BuildCelebrate:
        case Behaviour::BuildParty:
        case Behaviour::BuildFail:
        case Behaviour::BuildComfort:
        case Behaviour::BreakpointFreeze:
        case Behaviour::InspectDiagnostic:
        case Behaviour::TreatSnack:
        case Behaviour::LayoutStartle:
            return Tier::Reactive;
        case Behaviour::Social:
            return Tier::Social;
        case Behaviour::Patrol:
        case Behaviour::Explore:
        case Behaviour::CozySupervise:
        case Behaviour::Sleep:
        case Behaviour::IdleQuirk:
        case Behaviour::CursorTease:
        case Behaviour::ClearCaretLine:
            return Tier::Goal;
        case Behaviour::None:
        case Behaviour::Count:
            break;
        }
        return Tier::None;
    }

    int urgencyOf(Behaviour b)
    {
        switch (b)
        {
        // Tier 0
        case Behaviour::ShooedEvade: return 3;
        case Behaviour::HardLanding: return 2;
        case Behaviour::Perched: return 1;
        // Tier 1
        case Behaviour::BreakpointFreeze: return 9;
        case Behaviour::BuildParty: return 8;
        case Behaviour::BuildFail: return 7;
        case Behaviour::BuildCelebrate: return 7;
        case Behaviour::BuildComfort: return 6;
        case Behaviour::Petted: return 5;
        case Behaviour::BuildWatch: return 4;
        case Behaviour::InspectDiagnostic: return 4;
        case Behaviour::LayoutStartle: return 3;
        case Behaviour::TreatSnack: return 1;
        default: return 0;
        }
    }

    const char *behaviourName(Behaviour b)
    {
        switch (b)
        {
        case Behaviour::None: return "None";
        case Behaviour::HardLanding: return "HardLanding";
        case Behaviour::ShooedEvade: return "ShooedEvade";
        case Behaviour::Perched: return "Perched";
        case Behaviour::Petted: return "Petted";
        case Behaviour::BuildWatch: return "BuildWatch";
        case Behaviour::BuildCelebrate: return "BuildCelebrate";
        case Behaviour::BuildParty: return "BuildParty";
        case Behaviour::BuildFail: return "BuildFail";
        case Behaviour::BuildComfort: return "BuildComfort";
        case Behaviour::BreakpointFreeze: return "BreakpointFreeze";
        case Behaviour::InspectDiagnostic: return "InspectDiagnostic";
        case Behaviour::TreatSnack: return "TreatSnack";
        case Behaviour::LayoutStartle: return "LayoutStartle";
        case Behaviour::Social: return "Social";
        case Behaviour::Patrol: return "Patrol";
        case Behaviour::Explore: return "Explore";
        case Behaviour::CozySupervise: return "CozySupervise";
        case Behaviour::Sleep: return "Sleep";
        case Behaviour::IdleQuirk: return "IdleQuirk";
        case Behaviour::CursorTease: return "CursorTease";
        case Behaviour::ClearCaretLine: return "ClearCaretLine";
        case Behaviour::Count: break;
        }
        return "?";
    }

    bool isGoalThatMoves(Behaviour b)
    {
        return b == Behaviour::Patrol || b == Behaviour::Explore || b == Behaviour::CursorTease ||
               b == Behaviour::ClearCaretLine || b == Behaviour::ShooedEvade;
    }

    const char *speciesModelFile(PetSpecies s)
    {
        switch (s)
        {
        case PetSpecies::Cat: return "animal_cat.glb";
        case PetSpecies::Fox: return "animal_fox.glb";
        case PetSpecies::Owl: return "animal_owl.glb";
        }
        return "animal_cat.glb";
    }

    PetPersonality defaultPersonality(PetSpecies s)
    {
        PetPersonality p;
        switch (s)
        {
        case PetSpecies::Cat: // The Cozy Supervisor
            p.curiosityBase = 1.25f;
            p.sociability = 0.60f;
            p.playfulness = 0.65f;
            p.patrolTendency = 0.55f;
            p.laziness = 0.45f;
            p.wPatrol = 0.9f;
            p.wExplore = 0.7f;
            p.wCozy = 1.4f;
            p.wSleep = 1.2f;
            p.wQuirk = 1.0f;
            p.wTease = 0.35f;
            p.muY = 0.50f; p.sigmaY = 0.25f;
            p.dPref = 85.0f; p.sigmaD = 55.0f;
            p.wHeight = 0.3f; p.wMind = 1.2f; p.wOpen = 0.4f; p.wInteract = 0.6f;
            p.tauMemSec = 25.0f; p.temperature = 0.35f; p.moodPhase = 0.0f;
            p.lowEnergyAloofness = 1.0f;
            p.shooAvoidSec = 18.0f;
            p.crowdAversion = 0.7f; // likes being near your code, just not buried in it
            p.goalBoredomSec = 40.0f; p.goalRecoverySec = 50.0f;
            p.awakeDrain = 0.006f; // cats nap a lot
            p.turnRateDegPerSec = 330.0f;
            p.hopPx = 26.0f;
            p.obstacleWait = 0.7f; p.obstacleHop = 0.55f; p.obstacleDetour = 0.25f;
            p.obstaclePatienceSec = 2.2f;
            p.petPleasure = 1.0f; // melts
            p.petToleranceSec = 600.0f;
            p.purrHz = 9.5f; p.purrAmp = 0.014f; p.breatheAmp = 0.04f; p.petLeanDeg = 8.0f; p.petEyeClose = 1.0f;
            // slow, melting: eyes shut, head nuzzling in, ears relaxed, a lazy tail swish
            p.petHeadTiltDeg = 10.0f; p.petNuzzleDeg = 8.0f; p.petEarBackDeg = 14.0f; p.petEarSplayDeg = 10.0f;
            p.petTailWagHz = 0.9f; p.petTailWagDeg = 70.0f; p.petTailLiftDeg = 60.0f; p.petPuff = 0.01f;
            p.heartIntervalSec = 0.42f;
            // mood & company: affectionate, naps with friends, a little grumpy when crowded
            p.valBaseline = 0.12f; p.aroBaseline = -0.10f;
            p.wNuzzle = 1.3f; p.wPoke = 0.7f; p.wCurlUp = 1.4f; p.wTag = 0.8f; p.wStepAway = 0.9f;
            p.refuseBias = 0.20f; p.likingBaseline = 0.20f;
            p.wPlace = 0.8f; // creature of habit
            break;
        case PetSpecies::Fox: // The Hyperactive Rubber Duck
            p.curiosityBase = 1.40f;
            p.sociability = 0.80f;
            p.playfulness = 0.80f;
            p.patrolTendency = 0.40f;
            p.laziness = 0.25f;
            p.walkSpeed = 130.0f;
            p.runSpeed = 260.0f;
            p.jumpMaxGapPx = 300.0f;
            p.mischiefGain = 1.4f;
            p.wPatrol = 0.8f;
            p.wExplore = 1.4f;
            p.wCozy = 0.6f;
            p.wSleep = 0.7f;
            p.wQuirk = 0.8f;
            p.wTease = 1.2f;
            p.muY = 0.82f; p.sigmaY = 0.18f;
            p.dPref = 240.0f; p.sigmaD = 100.0f;
            p.wHeight = 0.5f; p.wMind = 0.5f; p.wOpen = 1.0f; p.wInteract = 1.1f;
            p.tauMemSec = 12.0f; p.temperature = 0.50f; p.moodPhase = 2.1f;
            p.shooAvoidSec = 15.0f;
            p.goalBoredomSec = 16.0f; p.goalRecoverySec = 25.0f; // restless
            p.awakeDrain = 0.0035f; p.moveDrain = 0.008f; // runs all day
            p.turnRateDegPerSec = 420.0f;
            p.hopPx = 38.0f;
            p.hopArcPx = 60.0f;
            p.hopDriftPx = 48.0f;
            p.personalSpacePx = 24.0f;
            p.obstacleWait = 0.2f; p.obstacleHop = 0.85f; p.obstacleDetour = 0.45f;
            p.obstaclePatienceSec = 0.9f;
            p.petPleasure = 0.75f; // wiggly and happy, but gets restless
            p.petToleranceSec = 25.0f;
            p.purrHz = 11.0f; p.purrAmp = 0.010f; p.breatheHz = 1.1f; p.breatheAmp = 0.03f; p.petLeanDeg = 10.0f;
            p.petEyeClose = 0.8f;
            // bubbly: eyes flutter happily, ears flat, a fast wide tail wag, head bobbing into the hand
            p.petEyeFlutterHz = 2.2f; p.petEyeFlutter = 0.55f;
            p.petHeadTiltDeg = 14.0f; p.petNuzzleDeg = 10.0f; p.petEarBackDeg = 26.0f; p.petEarSplayDeg = 14.0f;
            p.petTailWagHz = 3.4f; p.petTailWagDeg = 34.0f; p.petTailLiftDeg = 30.0f; p.petPuff = 0.025f;
            p.heartIntervalSec = 0.5f;
            p.zzzIntervalSec = 2.0f;
            // mood & company: bubbly, pokes and chases everyone, rarely says no
            p.valBaseline = 0.18f; p.aroBaseline = 0.15f; p.humThreshold = 0.45f;
            p.wNuzzle = 0.9f; p.wPoke = 1.5f; p.wCurlUp = 0.7f; p.wTag = 1.6f; p.wStepAway = 0.5f;
            p.refuseBias = 0.05f; p.likingBaseline = 0.30f; p.likingLoss = 0.10f; // forgives fast
            p.wPlace = 0.4f;
            p.moodHopGain = 0.7f;
            break;
        case PetSpecies::Owl: // The Stoic Sentinel
            p.curiosityBase = 0.95f;
            p.sociability = 0.50f;
            p.playfulness = 0.45f;
            p.patrolTendency = 0.70f;
            p.laziness = 0.55f;
            p.walkSpeed = 95.0f;
            p.runSpeed = 210.0f;
            p.canGlide = true;
            p.jumpMaxRisePx = 320.0f;
            p.jumpMaxGapPx = 480.0f;
            p.mischiefGain = 0.5f;
            p.wPatrol = 0.6f;
            p.wExplore = 0.9f;
            p.wCozy = 0.5f;
            p.wSleep = 1.0f;
            p.wQuirk = 0.8f;
            p.wTease = 0.0f;
            p.muY = 0.18f; p.sigmaY = 0.14f;
            p.dPref = 380.0f; p.sigmaD = 120.0f;
            p.wHeight = 1.1f; p.wMind = 0.3f; p.wOpen = 0.8f; p.wInteract = 0.1f;
            p.tauMemSec = 45.0f; p.temperature = 0.18f; p.moodPhase = 4.2f;
            p.shooAvoidSec = 20.0f;
            p.wFocus = 1.4f; // the sentinel really wants eyes on the problem
            p.goalBoredomSec = 60.0f; p.goalRecoverySec = 60.0f; // patient
            p.awakeDrain = 0.005f; p.moveDrain = 0.010f;
            p.turnRateDegPerSec = 260.0f;
            p.hopPx = 54.0f; // a short flight
            p.hopArcPx = 44.0f;
            p.hopDropArcPx = 10.0f;
            p.evadeHopPx = 140.0f;
            p.personalSpacePx = 40.0f; // keeps its distance
            p.obstacleWait = 0.6f; p.obstacleHop = 0.4f; p.obstacleDetour = 0.6f;
            p.obstaclePatienceSec = 1.4f;
            p.petPleasure = 0.35f; // tolerates it, briefly
            p.petToleranceSec = 6.0f;
            p.purrAmp = 0.0f; p.breatheHz = 0.5f; p.breatheAmp = 0.025f; p.petLeanDeg = 4.0f; p.petEyeClose = 0.6f;
            // reserved but not unmoved: a slow blink, head cocked, feathers fluffed, wings loosened
            p.petEyeFlutterHz = 0.45f; p.petEyeFlutter = 0.85f;
            p.petHeadTiltDeg = 16.0f; p.petNuzzleDeg = 12.0f;
            p.petTailWagHz = 0.6f; p.petTailWagDeg = 6.0f;
            p.petWingDeg = 16.0f; p.petWingFlutterHz = 5.5f; p.petPuff = 0.07f;
            p.heartIntervalSec = 1.1f;
            p.zzzIntervalSec = 3.2f;
            // mood & company: reserved, prefers its own perch, leaves when crowded
            p.valBaseline = 0.05f; p.aroBaseline = -0.05f; p.huffThreshold = -0.25f;
            p.wNuzzle = 0.5f; p.wPoke = 0.3f; p.wCurlUp = 0.8f; p.wTag = 0.4f; p.wStepAway = 1.4f;
            p.refuseBias = 0.35f; p.likingBaseline = 0.10f; p.likingGain = 0.08f;
            p.wPlace = 1.0f;
            p.moodHopGain = 0.3f;
            break;
        }
        return p;
    }
} // namespace xell::pets
