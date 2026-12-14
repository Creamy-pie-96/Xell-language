#include "pet_cursor.hpp"

#include <algorithm>
#include <cmath>

namespace xell::pets
{
    namespace
    {
        float distPointSegment(glm::vec2 p, glm::vec2 a, glm::vec2 b)
        {
            const glm::vec2 ab = b - a;
            const float len2 = glm::dot(ab, ab);
            if (len2 < 1e-6f)
                return glm::length(p - a);
            const float t = std::clamp(glm::dot(p - a, ab) / len2, 0.0f, 1.0f);
            return glm::length(p - (a + ab * t));
        }
    } // namespace

    const CursorSample &CursorTracker::at(std::size_t i) const
    {
        return ring_[(head_ + kCapacity - count_ + i) % kCapacity];
    }

    void CursorTracker::push(glm::vec2 pos, double t)
    {
        if (count_ > 0 && glm::length(pos - pos_) < 0.5f)
            return; // sub-pixel jitter
        ring_[head_] = {pos, t};
        head_ = (head_ + 1) % kCapacity;
        count_ = std::min(count_ + 1, kCapacity);
        pos_ = pos;
        lastMove_ = t;
        activity_ = std::clamp(activity_ + 0.35f, 0.5f, 1.8f);
    }

    void CursorTracker::update(double /*now*/, float dt)
    {
        activity_ = std::max(0.0f, activity_ - dt * 0.25f);
    }

    void CursorTracker::reset()
    {
        head_ = 0;
        count_ = 0;
        activity_ = 0.0f;
        lastMove_ = -1.0e9;
    }

    std::size_t CursorTracker::samplesSince(double since, CursorSample *out, std::size_t maxOut, bool includePrevious) const
    {
        if (count_ == 0 || maxOut == 0)
            return 0;
        std::size_t first = count_;
        for (std::size_t i = count_; i-- > 0;)
        {
            if (at(i).t < since)
                break;
            first = i;
        }
        if (first == count_)
            return 0; // nothing in the window
        if (includePrevious && first > 0)
            --first;
        std::size_t n = 0;
        // keep the newest samples if the window is larger than maxOut
        const std::size_t available = count_ - first;
        if (available > maxOut)
            first = count_ - maxOut;
        for (std::size_t i = first; i < count_; ++i)
            out[n++] = at(i);
        return n;
    }

    float CursorTracker::speed(double now) const
    {
        CursorSample s[kCapacity];
        const std::size_t n = samplesSince(now - 0.12, s, kCapacity, true);
        if (n < 2)
            return 0.0f;
        float path = 0.0f;
        for (std::size_t i = 1; i < n; ++i)
            path += glm::length(s[i].pos - s[i - 1].pos);
        const double span = std::max(now - s[0].t, 1.0 / 120.0);
        return static_cast<float>(path / span);
    }

    GestureResult detectGesture(const CursorTracker &tracker, const GestureQuery &q, double now, const GestureTuning &k)
    {
        CursorSample s[CursorTracker::kCapacity];
        const std::size_t n = tracker.samplesSince(now - std::max(k.teaseWindow, k.petWindow), s, CursorTracker::kCapacity, true);
        if (n < 2)
            return {};

        // --- Shoo: the cursor slices *through* the body at speed ---
        // The stroke must start and end outside the body; a fast approach that stops
        // on the pet (e.g. heading for the paw to perch) is not a shoo.
        {
            std::size_t first = n;
            for (std::size_t i = n; i-- > 0;)
            {
                if (s[i].t < now - k.shooWindow)
                {
                    first = i; // include one sample before the window
                    break;
                }
                first = i;
            }
            const glm::vec2 start = s[first].pos, end = s[n - 1].pos;
            const bool outsideStart = glm::length(start - q.bodyCenter) > q.hitRadius;
            const bool outsideEnd = glm::length(end - q.bodyCenter) > q.hitRadius;
            if (outsideStart && outsideEnd && n - first >= 2)
            {
                for (std::size_t i = first + 1; i < n; ++i)
                {
                    const glm::vec2 a = s[i - 1].pos, b = s[i].pos;
                    const double dt = std::max(s[i].t - s[i - 1].t, 1e-3);
                    const float v = static_cast<float>(glm::length(b - a) / dt);
                    if (v > k.shooMinSpeed && distPointSegment(q.bodyCenter, a, b) < q.hitRadius)
                    {
                        const glm::vec2 stroke = end - start;
                        const float len = glm::length(stroke);
                        return {CursorGesture::Shoo, len > 1e-3f ? stroke / len : glm::vec2(0.0f),
                                std::min(1.0f, v / 3000.0f)};
                    }
                }
            }
        }

        // --- Petting: gentle back-and-forth inside the hitbox ---
        {
            std::size_t first = n;
            for (std::size_t i = n; i-- > 0;)
            {
                if (s[i].t < now - k.petWindow)
                    break;
                first = i;
            }
            const std::size_t m = n - first;
            if (m >= 6 && (now - s[n - 1].t) < 0.25)
            {
                std::size_t inside = 0;
                int flips = 0, lastSign = 0;
                float accum = 0.0f, path = 0.0f;
                for (std::size_t i = first; i < n; ++i)
                {
                    if (glm::length(s[i].pos - q.bodyCenter) <= q.hitRadius * 1.1f)
                        ++inside;
                    if (i == first)
                        continue;
                    const glm::vec2 d = s[i].pos - s[i - 1].pos;
                    path += glm::length(d);
                    accum += d.x;
                    if (std::abs(accum) > 3.0f)
                    {
                        const int sign = accum > 0.0f ? 1 : -1;
                        if (lastSign != 0 && sign != lastSign)
                            ++flips;
                        lastSign = sign;
                        accum = 0.0f;
                    }
                }
                const double dur = std::max(s[n - 1].t - s[first].t, 1e-3);
                const float avg = static_cast<float>(path / dur);
                if (static_cast<float>(inside) >= k.petInsideFraction * static_cast<float>(m) && flips >= k.petMinFlips &&
                    avg > k.petMinSpeed && avg < k.petMaxSpeed)
                    return {CursorGesture::Petting, {0.0f, 0.0f}, std::min(1.0f, static_cast<float>(flips) / 8.0f)};
            }
        }

        // --- Tease / laser pointer: erratic darting within awareness ---
        if ((now - s[n - 1].t) < 0.3)
        {
            std::size_t inAware = 0;
            int turns = 0;
            float path = 0.0f;
            for (std::size_t i = 0; i < n; ++i)
            {
                if (glm::length(s[i].pos - q.bodyCenter) < q.awarenessPx)
                    ++inAware;
                if (i >= 1)
                    path += glm::length(s[i].pos - s[i - 1].pos);
                if (i >= 2)
                {
                    const glm::vec2 v1 = s[i - 1].pos - s[i - 2].pos;
                    const glm::vec2 v2 = s[i].pos - s[i - 1].pos;
                    const float l1 = glm::length(v1), l2 = glm::length(v2);
                    if (l1 > 6.0f && l2 > 6.0f && glm::dot(v1, v2) / (l1 * l2) < -0.2f)
                        ++turns;
                }
            }
            const double dur = std::max(s[n - 1].t - s[0].t, 1e-3);
            const float avg = static_cast<float>(path / dur);
            if (turns >= k.teaseMinTurns && avg > k.teaseMinSpeed &&
                static_cast<float>(inAware) >= 0.7f * static_cast<float>(n))
                return {CursorGesture::Tease, {0.0f, 0.0f}, std::min(1.0f, static_cast<float>(turns) / 8.0f)};
        }
        return {};
    }
} // namespace xell::pets
