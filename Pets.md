## What you'll see

**On their own (when nothing is happening)**
- **Patrol:** pacing back and forth along the current surface.
- **Explore:** hopping to another surface, chosen by species. The Owl heads for the top of the screen, the Fox for wide open panels, and the Cat likes code lines.
- **Cozy supervise:** sitting near your caret or cursor and watching. While you're typing steadily, it sits in the line's left gutter or on a ledge above, never on your text.
- **Sleep:** goes to its favourite surface (learned over time) and curls up. Small cursor twitches don't wake it. A cursor lingering close, or moving fast near it, does.
- **Idle quirks:** sitting, grooming, eating, calling, the odd swat, and rarely playing dead.
- **Cursor tease:** if you wave the cursor around erratically near a pet, it chases. This is mostly the Fox; the Owl never does.
- **Clear the caret line:** when you're typing steadily and a pet is on your line, it moves off.

**When you interact with the cursor**
- **Watch ring:** the head follows the cursor. Inside the inner radius it leaves the cursor alone.
- **Perch:** hold the cursor still at its paw for about 0.2s and it hops on. It rides a slow drag, falls off if you fling the cursor, and gets bored after 40s.
- **Petting:** wiggle the cursor gently over its body and it sits, purrs (soft ripples), and gains affection and energy.
- **Shoo:** flick the cursor fast through it and it hops away, moves to another surface, and avoids your cursor for 15–20s.

**IDE events**
- **Save:** an idle or peckish pet eats. A busy one only glances over. Saves less than 2s apart are ignored.
- **Build started:** pets gather on a panel and sit watching. If the build runs past 5s, the Fox paces and the Cat grooms.
- **Build passed:**
  - Cat: smug hop.
  - Fox: zoomies across the panel with jumps.
  - Owl: hoot, then a short flight.
- **Build passed after 2+ failures:** party mode, where everyone jumps in sync three times with big ripples, then calls.
- **Build failed:**
  - Cat: recoils, or plays dead from the second failure in a row.
  - Fox: recoils, then hops.
  - Owl: slowly turns its head toward you.
- **3+ failures in a row:** comfort mode. Pets quietly sit near your cursor.
- **Diagnostic:** one pet investigates and the others just glance.
  - Cat: swats it.
  - Fox: runs over, hops and barks.
  - Owl: perches above it and stares.
- **Breakpoint:** everyone freezes and stares at it, and the Owl hoots. They stay frozen until the debugger continues.
- **Layout change under a pet:** a startled hop.

**Between pets**
- **Tag:** the Fox taps a pet, which runs to a surface at least two jumps away while the Fox chases. Then both sit facing each other.
- **Nap together:** when you've been idle for 30s or more, a tired pet lies down next to one that's already asleep.
- **Wake-up poke:** a mischievous Fox sneaks up on a sleeping pet and pokes it. The sleeper glares, then either chases the Fox or goes back to sleep.
- **Sympathy:** when a pet lands hard after an unplanned fall, the others glance at it, and the Owl hoots.

## Adding a new behaviour

Say you want a "Stretch" idle goal.

1. **Declare it** in `pet_types.hpp` by adding `Stretch` to `enum Behaviour`, in its tier's section. Then in `pet_types.cpp`:
   - add it to `tierOf()` (e.g. `Tier::Goal`),
   - add its name to `behaviourName()`,
   - give it an `urgencyOf()` value if it's Reflex or Reactive. Urgency decides which wins inside the same tier.
2. **Set it up** in `enter()` in `pet_brain.cpp`. Choose movement (`moveStay`, `moveWalk`, `moveGoTo`, or `moveJump`), a resting animation (`setRest(pet, "idle_alt", true)`), and a duration (`pet.timer`).
3. **Run it each frame** in `tickBehaviour()`. Use `pet.phase` and `pet.phaseTime` for steps within the behaviour, `pet.lastLoco.arrived` and `.failed` to check movement, and `lookAt` / `faceTowards` for the head and body. Return `true` when it's done; the brain then picks the next behaviour.
4. **Decide what triggers it**, based on its tier:
   - **Goal:** add a scored entry to `pickGoal()`, e.g. `{B::Stretch, P.wStretch * (1 - M.energy) * ...}`. Add a weight such as `wStretch` to `PetPersonality` and set it per species in `defaultPersonality()`. That's how species get different tendencies.
   - **Reactive (IDE event):** add a `StimulusType`. Push it from `PetController::onEvent()` (`broadcast` reaches all pets; `pet.inbox.push_back` reaches one). Then handle it in `handleStimulus()` with `tryTransition(...)`. `tryTransition` respects the priority rules automatically.
   - **Gesture:** add a detector to `detectGesture()` in `pet_cursor.cpp`, then react to it near the top of `brain::tick()`.
5. **Clean up** in `exitBehaviour()`, only if the behaviour holds something that needs releasing (a claim, a session, an attachment).

**For a new two-pet script:** add a `Type` in `pet_social.hpp`, a start condition in `SocialDirector::tryStart()`, and a `tickXxx()` that drives both pets by phase. The initiator advances the phases and the partner reacts to them. Call `finish()` with a cooldown when it ends.

**For a new IDE event:** add the event type on the IDE side, a case in `PetController::onEvent()`, and any shared state it needs in `SessionMemory`.

**Debugging:** compile with `-DXELL_PETS_TRACE` to log every behaviour change.