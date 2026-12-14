#pragma once
// The one list of every tunable pet characteristic.
//
// Each entry: F(member, "Group", "Label", min, max, ui)
//   member  - field of the struct (PetPersonality / EmoteTuning / SocialTuning) and the JSON key
//   Group   - JSON sub-object and settings heading
//   min/max - values outside are clamped on load (and bound the settings sliders)
//   ui      - 1: has a slider in Settings > Pet; 0: JSON only
//
// pets.json, the settings page and the reload path are all generated from these tables,
// so adding a field here is all it takes to make it configurable.
// (baseAwarenessPx / headLookInnerPx are app settings shared by all pets: Settings > Pet, settings.json.)

// clang-format off
#define XELL_PET_PERSONALITY_FIELDS(F) \
    F(curiosityBase,       "Temperament", "Curiosity",                 0.0, 3.0, 1) \
    F(sociability,         "Temperament", "Sociability",               0.0, 1.0, 1) \
    F(playfulness,         "Temperament", "Playfulness",               0.0, 1.0, 1) \
    F(laziness,            "Temperament", "Laziness",                  0.0, 1.0, 1) \
    F(patrolTendency,      "Temperament", "Patrol tendency",           0.0, 1.0, 0) \
    F(mischiefGain,        "Temperament", "Mischief gain",             0.0, 3.0, 0) \
    F(awakeDrain,          "Energy",      "Tiring while awake (/s)",   0.0, 0.05, 1) \
    F(moveDrain,           "Energy",      "Tiring while moving (/s)",  0.0, 0.1, 0) \
    F(sleepRecharge,       "Energy",      "Recharge while asleep (/s)",0.0, 0.5, 0) \
    F(wPatrol,             "Goals",       "Patrol",                    0.0, 3.0, 0) \
    F(wExplore,            "Goals",       "Explore",                   0.0, 3.0, 1) \
    F(wCozy,               "Goals",       "Sit near your work",        0.0, 3.0, 1) \
    F(wSleep,              "Goals",       "Sleep",                     0.0, 3.0, 1) \
    F(wQuirk,              "Goals",       "Idle quirks",               0.0, 3.0, 0) \
    F(wTease,              "Goals",       "Chase a teasing cursor",    0.0, 3.0, 0) \
    F(goalBoredomSec,      "Goals",       "Gets bored of a goal (s)",  2.0, 600.0, 1) \
    F(goalRecoverySec,     "Goals",       "Goal appeal returns (s)",   2.0, 600.0, 0) \
    F(goalStickiness,      "Goals",       "Stickiness",                0.0, 1.0, 0) \
    F(moodTauSec,          "Mood",        "Mood follows inputs (s)",   0.5, 120.0, 0) \
    F(moodKickTauSec,      "Mood",        "Events linger (s)",         1.0, 300.0, 0) \
    F(valBaseline,         "Mood",        "Base happiness",           -1.0, 1.0, 1) \
    F(valAffection,        "Mood",        "Happiness from affection",  0.0, 3.0, 0) \
    F(valAnnoyance,        "Mood",        "Grumpiness from annoyance", 0.0, 3.0, 1) \
    F(valEnergy,           "Mood",        "Happiness from rest",       0.0, 3.0, 0) \
    F(valPlace,            "Mood",        "Happiness from places",     0.0, 3.0, 0) \
    F(valEvents,           "Mood",        "Happiness from events",     0.0, 3.0, 0) \
    F(aroBaseline,         "Mood",        "Base liveliness",          -1.0, 1.0, 1) \
    F(aroEnergy,           "Mood",        "Liveliness from energy",    0.0, 3.0, 0) \
    F(aroMischief,         "Mood",        "Liveliness from mischief",  0.0, 3.0, 0) \
    F(aroSocial,           "Mood",        "Liveliness from company",   0.0, 3.0, 0) \
    F(aroActivity,         "Mood",        "Liveliness from your work", 0.0, 3.0, 0) \
    F(moodPetGain,         "Mood",        "Mood -> petting pleasure",  0.0, 1.0, 0) \
    F(moodHopGain,         "Mood",        "Mood -> cheer height",      0.0, 1.0, 0) \
    F(humThreshold,        "Mood",        "Hums above happiness",      0.0, 1.0, 0) \
    F(humIntervalSec,      "Mood",        "Hum interval (s)",          1.0, 120.0, 0) \
    F(huffThreshold,       "Mood",        "Huffs below happiness",    -1.0, 0.0, 0) \
    F(huffIntervalSec,     "Mood",        "Huff interval (s)",         1.0, 120.0, 0) \
    F(kickPetted,          "MoodEvents",  "Being petted (/s)",        -2.0, 2.0, 0) \
    F(kickShooed,          "MoodEvents",  "Shooed",                   -2.0, 2.0, 0) \
    F(kickTreat,           "MoodEvents",  "Treat",                    -2.0, 2.0, 0) \
    F(kickBuildPassed,     "MoodEvents",  "Build passed",             -2.0, 2.0, 0) \
    F(kickBuildFailed,     "MoodEvents",  "Build failed",             -2.0, 2.0, 0) \
    F(kickHardLanding,     "MoodEvents",  "Hard landing",             -2.0, 2.0, 0) \
    F(kickPlayedWell,      "MoodEvents",  "Played well together",     -2.0, 2.0, 0) \
    F(kickPokedAwake,      "MoodEvents",  "Poked awake",              -2.0, 2.0, 0) \
    F(kickRefused,         "MoodEvents",  "Invitation refused",       -2.0, 2.0, 0) \
    F(kickLeftAlone,       "MoodEvents",  "Another pet walked off",   -2.0, 2.0, 0) \
    F(moodPatrolV,         "MoodGoals",   "Patrol: happiness",        -2.0, 2.0, 0) \
    F(moodPatrolA,         "MoodGoals",   "Patrol: liveliness",       -2.0, 2.0, 0) \
    F(moodExploreV,        "MoodGoals",   "Explore: happiness",       -2.0, 2.0, 0) \
    F(moodExploreA,        "MoodGoals",   "Explore: liveliness",      -2.0, 2.0, 0) \
    F(moodCozyV,           "MoodGoals",   "Cozy: happiness",          -2.0, 2.0, 0) \
    F(moodCozyA,           "MoodGoals",   "Cozy: liveliness",         -2.0, 2.0, 0) \
    F(moodSleepV,          "MoodGoals",   "Sleep: happiness",         -2.0, 2.0, 0) \
    F(moodSleepA,          "MoodGoals",   "Sleep: liveliness",        -2.0, 2.0, 0) \
    F(moodQuirkV,          "MoodGoals",   "Quirk: happiness",         -2.0, 2.0, 0) \
    F(moodQuirkA,          "MoodGoals",   "Quirk: liveliness",        -2.0, 2.0, 0) \
    F(moodTeaseV,          "MoodGoals",   "Tease: happiness",         -2.0, 2.0, 0) \
    F(moodTeaseA,          "MoodGoals",   "Tease: liveliness",        -2.0, 2.0, 0) \
    F(moodSocialV,         "MoodGoals",   "Social: happiness",        -2.0, 2.0, 0) \
    F(moodSocialA,         "MoodGoals",   "Social: liveliness",       -2.0, 2.0, 0) \
    F(wNuzzle,             "Social",      "Nuzzles",                   0.0, 3.0, 1) \
    F(wPoke,               "Social",      "Pokes",                     0.0, 3.0, 1) \
    F(wCurlUp,             "Social",      "Naps together",             0.0, 3.0, 1) \
    F(wTag,                "Social",      "Plays tag",                 0.0, 3.0, 1) \
    F(wStepAway,           "Social",      "Leaves when grumpy",        0.0, 3.0, 1) \
    F(socialRangePx,       "Social",      "Looks for company within",  50.0, 1500.0, 0) \
    F(refuseBias,          "Social",      "Turns down invitations",   -1.0, 1.0, 0) \
    F(likingBaseline,      "Social",      "Likes others by default",  -1.0, 1.0, 1) \
    F(likingGain,          "Social",      "Liking gain",               0.0, 1.0, 0) \
    F(likingLoss,          "Social",      "Liking loss",               0.0, 1.0, 0) \
    F(likingTauSec,        "Social",      "Liking fades (s)",          10.0, 7200.0, 0) \
    F(wLiking,             "Social",      "Seeks friends / avoids rivals", 0.0, 3.0, 0) \
    F(wPlace,              "Places",      "Returns to loved spots",    0.0, 3.0, 1) \
    F(placeHalfLifeSec,    "Places",      "Place memory half-life (s)",10.0, 86400.0, 0) \
    F(placeSigma,          "Places",      "Place memory spread",       0.01, 0.5, 0) \
    F(placePetted,         "Places",      "Petted here (/s)",         -1.0, 1.0, 0) \
    F(placeSlept,          "Places",      "Slept here (/s)",          -1.0, 1.0, 0) \
    F(placeTreat,          "Places",      "Treat here",               -1.0, 1.0, 0) \
    F(placeShooed,         "Places",      "Shooed here",              -1.0, 1.0, 0) \
    F(placeHardLanding,    "Places",      "Hard landing here",        -1.0, 1.0, 0) \
    F(placeSleepBoost,     "Places",      "Bed choice uses places",    0.0, 5.0, 0) \
    F(walkSpeed,           "Movement",    "Walk speed (px/s)",         20.0, 600.0, 1) \
    F(runSpeed,            "Movement",    "Run speed (px/s)",          40.0, 900.0, 1) \
    F(turnRateDegPerSec,   "Movement",    "Turn speed (deg/s)",        60.0, 1440.0, 0) \
    F(jumpMaxRisePx,       "Movement",    "Max jump rise (px)",        40.0, 600.0, 0) \
    F(jumpMaxGapPx,        "Movement",    "Max jump gap (px)",         40.0, 800.0, 0) \
    F(canGlide,            "Movement",    "Can glide",                 0.0, 1.0, 0) \
    F(glideMaxFallSpeed,   "Movement",    "Glide fall speed",          20.0, 400.0, 0) \
    F(hopPx,               "Hops",        "Cheer hop height (px)",     0.0, 200.0, 1) \
    F(hopArcPx,            "Hops",        "Hop arc (px)",              0.0, 200.0, 0) \
    F(hopDropArcPx,        "Hops",        "Drop hop arc (px)",         0.0, 100.0, 0) \
    F(hopMinArcPx,         "Hops",        "Smallest hop (px)",         0.0, 60.0, 0) \
    F(hopDriftPx,          "Hops",        "Drop hop drift (px)",       0.0, 200.0, 0) \
    F(hopMaxVx,            "Hops",        "Max hop speed",             50.0, 1500.0, 0) \
    F(evadeHopPx,          "Hops",        "Shoo spring (px)",          0.0, 400.0, 0) \
    F(bodyHalfWidthFrac,   "Body",        "Fallback half width",       0.05, 0.6, 0) \
    F(personalSpacePx,     "Body",        "Personal space (px)",       0.0, 200.0, 1) \
    F(separationSpeed,     "Body",        "Make-room speed (px/s)",    0.0, 300.0, 0) \
    F(obstacleWait,        "Obstacles",   "Waits",                     0.0, 1.0, 0) \
    F(obstacleHop,         "Obstacles",   "Hops over",                 0.0, 1.0, 0) \
    F(obstacleDetour,      "Obstacles",   "Goes around",               0.0, 1.0, 0) \
    F(obstaclePatienceSec, "Obstacles",   "Patience (s)",              0.0, 10.0, 0) \
    F(obstacleLearnRate,   "Obstacles",   "Learn rate",                0.0, 1.0, 0) \
    F(petWindowSec,        "Petting",     "Stroke window (s)",         0.2, 3.0, 0) \
    F(petMinStrokes,       "Petting",     "Strokes needed",            1.0, 8.0, 0) \
    F(petInsideFraction,   "Petting",     "Must be on the body",       0.0, 1.0, 0) \
    F(petPleasure,         "Petting",     "Enjoys petting",            0.0, 1.0, 1) \
    F(petToleranceSec,     "Petting",     "Petting tolerance (s)",     0.0, 3600.0, 1) \
    F(purrHz,              "Petting",     "Purr speed (Hz)",           0.0, 30.0, 0) \
    F(purrAmp,             "Petting",     "Purr strength",             0.0, 0.05, 0) \
    F(breatheHz,           "Petting",     "Breathing (Hz)",            0.0, 3.0, 0) \
    F(breatheAmp,          "Petting",     "Breathing depth",           0.0, 0.1, 0) \
    F(petLeanDeg,          "Petting",     "Leans into the hand (deg)", 0.0, 30.0, 0) \
    F(petEyeClose,         "Petting",     "Closes eyes",               0.0, 1.0, 0) \
    F(petEyeFlutterHz,     "Petting",     "Eyelid flutter (Hz)",       0.0, 8.0, 0) \
    F(petEyeFlutter,       "Petting",     "Eyelid flutter depth",      0.0, 1.0, 0) \
    F(petHeadTiltDeg,      "Petting",     "Head tilt (deg)",           0.0, 40.0, 0) \
    F(petNuzzleDeg,        "Petting",     "Nuzzle into hand (deg)",    0.0, 40.0, 0) \
    F(petEarBackDeg,       "Petting",     "Ears back (deg)",           0.0, 60.0, 0) \
    F(petEarSplayDeg,      "Petting",     "Ears out (deg)",            0.0, 60.0, 0) \
    F(petTailWagHz,        "Petting",     "Tail wag (Hz)",             0.0, 8.0, 0) \
    F(petTailWagDeg,       "Petting",     "Tail wag width (deg)",      0.0, 90.0, 0) \
    F(petTailLiftDeg,      "Petting",     "Tail lift (deg)",           0.0, 90.0, 0) \
    F(petWingDeg,          "Petting",     "Wings loosen (deg)",        0.0, 50.0, 0) \
    F(petWingFlutterHz,    "Petting",     "Wing ruffle (Hz)",          0.0, 12.0, 0) \
    F(petPuff,             "Petting",     "Fluff up",                  0.0, 0.3, 0) \
    F(emoteScale,          "Emotes",      "Emote size",                0.2, 3.0, 1) \
    F(heartIntervalSec,    "Emotes",      "Heart interval (s)",        0.05, 5.0, 0) \
    F(zzzIntervalSec,      "Emotes",      "Zzz interval (s)",          0.5, 10.0, 0) \
    F(innerLookWeight,     "Cursor",      "Looks at a close cursor",   0.0, 1.0, 0) \
    F(zoneHysteresisPx,    "Cursor",      "Zone hysteresis (px)",      0.0, 60.0, 0) \
    F(perchPawRadiusPx,    "Cursor",      "Perch: paw radius (px)",    2.0, 60.0, 0) \
    F(perchDwellSec,       "Cursor",      "Perch: dwell (s)",          0.02, 3.0, 0) \
    F(perchMaxCursorSpeed, "Cursor",      "Perch: max cursor speed",   5.0, 500.0, 0) \
    F(perchBreakDist,      "Cursor",      "Perch: let go distance",    5.0, 200.0, 0) \
    F(perchBreakSpeed,     "Cursor",      "Perch: let go speed",       50.0, 3000.0, 0) \
    F(perchCooldown,       "Cursor",      "Perch: cooldown (s)",       0.0, 30.0, 0) \
    F(perchBoredSec,       "Cursor",      "Perch: gets bored (s)",     2.0, 600.0, 0) \
    F(shooAvoidSec,        "Cursor",      "Avoids you after a shoo (s)", 0.0, 120.0, 0) \
    F(lowEnergyAloofness,  "Cursor",      "Ignores you when tired",    0.0, 3.0, 0) \
    F(muY,                 "Where",       "Preferred height (0 top..1 bottom)", 0.0, 1.0, 1) \
    F(sigmaY,              "Where",       "Height tolerance",          0.02, 1.0, 0) \
    F(dPref,               "Where",       "Distance from your work (px)", 0.0, 1500.0, 0) \
    F(sigmaD,              "Where",       "Distance tolerance (px)",   10.0, 1000.0, 0) \
    F(wHeight,             "Where",       "Cares about height",        0.0, 3.0, 0) \
    F(wMind,               "Where",       "Cares about your focus",    0.0, 3.0, 0) \
    F(wOpen,               "Where",       "Likes open space",          0.0, 3.0, 0) \
    F(wInteract,           "Where",       "Likes events",              0.0, 3.0, 0) \
    F(wBoredom,            "Where",       "Avoids recent spots",       0.0, 3.0, 0) \
    F(tauMemSec,           "Where",       "Recent-spot memory (s)",    1.0, 600.0, 0) \
    F(temperature,         "Where",       "Restlessness",              0.02, 3.0, 1) \
    F(moodPhase,           "Where",       "Mood cycle phase",          0.0, 6.3, 0) \
    F(crowdAversion,       "Where",       "Avoids clutter",            0.0, 3.0, 0) \
    F(wFocus,              "Where",       "Pull to points of interest",0.0, 3.0, 0)

#define XELL_PET_EMOTE_FIELDS(F) \
    F(heartSize,     "Hearts", "Size",            0.02, 1.0, 0) \
    F(heartGrowSec,  "Hearts", "Grow (s)",        0.01, 2.0, 0) \
    F(heartHoldSec,  "Hearts", "Hold (s)",        0.0, 3.0, 0) \
    F(heartPopSec,   "Hearts", "Pop (s)",         0.01, 2.0, 0) \
    F(heartRise,     "Hearts", "Rise",            0.0, 2.0, 0) \
    F(heartSpread,   "Hearts", "Spread",          0.0, 1.0, 0) \
    F(heartTiltDeg,  "Hearts", "Tilt (deg)",      -60.0, 60.0, 0) \
    F(heartStartX,   "Hearts", "Start beside head", -1.0, 1.0, 0) \
    F(heartStartY,   "Hearts", "Start above head",  -1.0, 1.0, 0) \
    F(zSize,         "Zzz",    "Size",            0.02, 1.0, 0) \
    F(zStartScale,   "Zzz",    "Start scale",     0.0, 1.0, 0) \
    F(zStaggerSec,   "Zzz",    "Stagger (s)",     0.0, 2.0, 0) \
    F(zLifeSec,      "Zzz",    "Life (s)",        0.1, 6.0, 0) \
    F(zPopSec,       "Zzz",    "Pop (s)",         0.01, 2.0, 0) \
    F(zRise,         "Zzz",    "Rise",            0.0, 2.0, 0) \
    F(zDrift,        "Zzz",    "Drift",           -1.0, 1.0, 0) \
    F(zSway,         "Zzz",    "Sway",            0.0, 0.5, 0) \
    F(zTiltDeg,      "Zzz",    "Tilt (deg)",      -60.0, 60.0, 0) \
    F(zStartX,       "Zzz",    "Start beside head", -1.0, 1.0, 0) \
    F(zStartY,       "Zzz",    "Start above head",  -1.0, 1.0, 0) \
    F(puffSize,      "Puff",   "Size",            0.02, 1.0, 0) \
    F(puffLifeSec,   "Puff",   "Life (s)",        0.1, 4.0, 0) \
    F(puffDrift,     "Puff",   "Drift",           0.0, 1.0, 0) \
    F(puffRise,      "Puff",   "Rise",            -1.0, 1.0, 0) \
    F(sparkSize,     "Spark",  "Size",            0.02, 1.0, 0) \
    F(sparkLifeSec,  "Spark",  "Life (s)",        0.1, 4.0, 0) \
    F(sparkSpinDeg,  "Spark",  "Spin (deg)",      -720.0, 720.0, 0) \
    F(sparkRise,     "Spark",  "Rise",            -1.0, 1.0, 0) \
    F(noteSize,      "Note",   "Size",            0.02, 1.0, 0) \
    F(noteLifeSec,   "Note",   "Life (s)",        0.1, 6.0, 0) \
    F(noteRise,      "Note",   "Rise",            0.0, 2.0, 0) \
    F(noteSway,      "Note",   "Sway",            0.0, 0.5, 0) \
    F(noteTiltDeg,   "Note",   "Tilt (deg)",      -60.0, 60.0, 0) \
    F(popRingScale,  "Common", "Pop ring size",   0.5, 4.0, 0) \
    F(endFadeSec,    "Common", "Fade when done (s)", 0.02, 2.0, 0)

#define XELL_PET_SOCIAL_FIELDS(F) \
    F(utilityScale,       "Rules", "Social vs idle goals",      0.0, 5.0, 0) \
    F(acceptSharpness,    "Rules", "Yes/no decisiveness",       0.5, 30.0, 0) \
    F(sessionCooldownSec, "Rules", "Cooldown after playing (s)",0.0, 600.0, 0) \
    F(partnerCooldownSec, "Rules", "Partner cooldown (s)",      0.0, 600.0, 0) \
    F(nuzzleGapPx,        "Rules", "Nuzzle gap (px)",           0.0, 200.0, 0) \
    F(nuzzleSec,          "Rules", "Nuzzle length (s)",         0.5, 30.0, 0) \
    F(napSidePx,          "Rules", "Nap beside gap (px)",       10.0, 300.0, 0) \
    F(pokeApproachPx,     "Rules", "Poke reach (px)",           10.0, 200.0, 0) \
    F(tagTouchPx,         "Rules", "Tag touch (px)",            10.0, 200.0, 0) \
    F(tagChaseSec,        "Rules", "Chase length (s)",          0.5, 30.0, 0) \
    F(fleeAvoidPx,        "Rules", "Flee from chaser (px)",     0.0, 600.0, 0) \
    F(stepAwayPx,         "Rules", "Step away distance (px)",   10.0, 600.0, 0) \
    F(stepAwayTriggerMul, "Rules", "Too close (x personal space)", 1.0, 10.0, 0) \
    F(approachTimeoutSec, "Rules", "Gives up approaching (s)",  1.0, 60.0, 0) \
    F(inviteTimeoutSec,   "Rules", "Waits for an answer (s)",   0.2, 20.0, 0) \
    F(moodMatchGain,      "Rules", "Mood match strength",       0.0, 10.0, 0)
// clang-format on

namespace xell::pets
{
    struct PetFieldInfo
    {
        const char *key;
        const char *group;
        const char *label;
        double min;
        double max;
        bool ui;
    };

#define XELL_PET_FIELD_INFO(m, g, l, lo, hi, ui) PetFieldInfo{#m, g, l, lo, hi, ui != 0},
    inline constexpr PetFieldInfo kPersonalityFields[] = {XELL_PET_PERSONALITY_FIELDS(XELL_PET_FIELD_INFO)};
    inline constexpr PetFieldInfo kEmoteFields[] = {XELL_PET_EMOTE_FIELDS(XELL_PET_FIELD_INFO)};
    inline constexpr PetFieldInfo kSocialFields[] = {XELL_PET_SOCIAL_FIELDS(XELL_PET_FIELD_INFO)};
#undef XELL_PET_FIELD_INFO
} // namespace xell::pets
