#pragma once
// Layer 1 perception: timestamped cursor history + gesture detection.

#include "pet_types.hpp"

#include <glm/glm.hpp>

#include <array>
#include <cstddef>

namespace xell::pets
{
    struct CursorSample
    {
        glm::vec2 pos{0.0f};
        double t = 0.0;
    };

    // Ring buffer of mouse samples. Speed is derived from real timestamps, so it
    // no longer depends on how often the IDE emits CursorMoved.
    class CursorTracker
    {
    public:
        static constexpr std::size_t kCapacity = 128;

        void push(glm::vec2 pos, double t);
        void update(double now, float dt);
        void reset();

        glm::vec2 pos() const { return pos_; }
        bool hasPosition() const { return count_ > 0; }
        float speed(double now) const; // px/s over the last ~120 ms
        float activity() const { return activity_; }
        bool active() const { return activity_ > 0.02f; }
        double lastMoveTime() const { return lastMove_; }

        // Copies samples with t >= since (oldest first). With includePrevious, the
        // sample just before the window is prepended (needed for the first segment).
        std::size_t samplesSince(double since, CursorSample *out, std::size_t maxOut, bool includePrevious) const;

    private:
        const CursorSample &at(std::size_t i) const; // 0 = oldest

        std::array<CursorSample, kCapacity> ring_{};
        std::size_t head_ = 0;
        std::size_t count_ = 0;
        glm::vec2 pos_{-1.0e4f};
        float activity_ = 0.0f;
        double lastMove_ = -1.0e9;
    };

    struct GestureQuery
    {
        glm::vec2 bodyCenter{0.0f};
        float hitRadius = 40.0f;
        float awarenessPx = 140.0f;
    };

    struct GestureResult
    {
        CursorGesture gesture = CursorGesture::None;
        glm::vec2 dir{0.0f};   // Shoo: direction of the flick
        float intensity = 0.0f; // 0..1
    };

    struct GestureTuning
    {
        float shooMinSpeed = 1400.0f;  // px/s for a segment crossing the pet
        double shooWindow = 0.15;
        double petWindow = 0.8;
        int petMinFlips = 3;
        float petMinSpeed = 30.0f;
        float petMaxSpeed = 700.0f;
        float petInsideFraction = 0.8f;
        double teaseWindow = 1.2;
        int teaseMinTurns = 4;
        float teaseMinSpeed = 250.0f;
    };

    GestureResult detectGesture(const CursorTracker &tracker, const GestureQuery &q, double now,
                                const GestureTuning &tuning = {});
} // namespace xell::pets
