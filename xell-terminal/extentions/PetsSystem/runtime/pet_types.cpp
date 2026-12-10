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
            p.heightPreference = 0.1f;
            p.codeLineAffinity = 0.6f;
            p.lowEnergyAloofness = 1.0f;
            p.shooAvoidSec = 18.0f;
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
            p.heightPreference = -0.2f;
            p.codeLineAffinity = -0.3f;
            p.openSpaceAffinity = 0.9f;
            p.shooAvoidSec = 15.0f;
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
            p.heightPreference = 1.2f;
            p.codeLineAffinity = -1.0f;
            p.openSpaceAffinity = 0.2f;
            p.shooAvoidSec = 20.0f;
            break;
        }
        return p;
    }
} // namespace xell::pets
