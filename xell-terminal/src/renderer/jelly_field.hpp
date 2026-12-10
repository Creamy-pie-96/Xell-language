#pragma once

#include "ui/extension_overlay.hpp"
#include <algorithm>
#include <cmath>
#include <vector>

namespace xterm
{
    /// Lightweight GPU-friendly 2D spring-wave + resting-weight field for Jelly UI deformation.
    class JellyField
    {
    public:
        void setEnabled(bool enabled)
        {
            enabled_ = enabled;
            if (!enabled_)
            {
                springs_.clear();
                weights_.clear();
            }
        }
        void setTextEnabled(bool enabled) { textEnabled_ = enabled; }
        void setWobbliness(float scale) { wobbliness_ = std::clamp(scale, 0.1f, 2.5f); }
        bool isEnabled() const { return enabled_; }
        bool isTextEnabled() const { return enabled_ && textEnabled_; }
        bool hasActiveSprings() const { return enabled_ && (!springs_.empty() || !weights_.empty()); }

        void clearWeights() { weights_.clear(); }
        void addWeight(float x, float y, float sagPx = 4.5f, float radiusPx = 76.0f)
        {
            if (!enabled_)
                return;
            weights_.push_back({x, y, sagPx, std::max(24.0f, radiusPx)});
        }

        void addImpulse(const SurfaceImpulse &imp, float forceX = 0.0f)
        {
            if (!enabled_ || (std::abs(imp.force) < 0.1f && std::abs(forceX) < 0.1f))
                return;

            for (auto &s : springs_)
            {
                float dx = s.x - imp.x;
                float dy = s.y - imp.y;
                if (dx * dx + dy * dy < 44.0f * 44.0f)
                {
                    s.velX = std::clamp(s.velX + forceX * 36.0f, -640.0f, 640.0f);
                    s.velY = std::clamp(s.velY + imp.force * 36.0f, -640.0f, 640.0f);
                    return;
                }
            }

            if (springs_.size() >= kMaxSprings)
                springs_.erase(springs_.begin());

            Spring s;
            s.x = imp.x;
            s.y = imp.y;
            s.radius = std::max(36.0f, imp.radiusPx * 1.25f);
            s.velX = std::clamp(forceX * 36.0f, -640.0f, 640.0f);
            s.velY = std::clamp(imp.force * 36.0f, -640.0f, 640.0f);
            springs_.push_back(s);
        }

        void update(float dtSeconds)
        {
            if (!enabled_ || springs_.empty())
                return;

            const float dt = std::min(dtSeconds, 0.033f);
            constexpr float kStiffness = 180.0f;
            constexpr float kDamping = 7.5f;

            for (auto &s : springs_)
            {
                float ax = -kStiffness * s.dispX - kDamping * s.velX;
                s.velX += ax * dt;
                s.dispX = std::clamp(s.dispX + s.velX * dt, -22.0f, 22.0f);

                float ay = -kStiffness * s.dispY - kDamping * s.velY;
                s.velY += ay * dt;
                s.dispY = std::clamp(s.dispY + s.velY * dt, -22.0f, 22.0f);
            }

            springs_.erase(
                std::remove_if(springs_.begin(), springs_.end(), [](const Spring &s) {
                    return std::abs(s.dispX) < 0.08f && std::abs(s.velX) < 0.5f &&
                           std::abs(s.dispY) < 0.08f && std::abs(s.velY) < 0.5f;
                }),
                springs_.end());
        }

        float sampleX(float px, float py) const
        {
            if (!enabled_ || springs_.empty())
                return 0.0f;

            float total = 0.0f;
            for (const auto &s : springs_)
            {
                float dx = px - s.x;
                float dy = py - s.y;
                float r2 = s.radius * s.radius;
                float dist2 = (dx * 1.2f) * (dx * 1.2f) + dy * dy;
                if (dist2 < r2)
                {
                    float t = 1.0f - dist2 / r2;
                    total += s.dispX * (t * t);
                }
            }
            return std::clamp(total * wobbliness_, -24.0f, 24.0f);
        }

        /// Sample vertical displacement (pixels) at screen position (px, py).
        float sampleY(float px, float py) const
        {
            if (!enabled_ || (springs_.empty() && weights_.empty()))
                return 0.0f;

            float total = 0.0f;
            for (const auto &s : springs_)
            {
                float dx = px - s.x;
                float dy = py - s.y;
                float r2 = s.radius * s.radius;
                float dist2 = dx * dx + (dy * 1.2f) * (dy * 1.2f);
                if (dist2 < r2)
                {
                    float t = 1.0f - dist2 / r2;
                    total += s.dispY * (t * t);
                }
            }
            for (const auto &w : weights_)
            {
                float dx = px - w.x;
                float dy = py - w.y;
                float r2 = w.radius * w.radius;
                float dist2 = dx * dx + (dy * 1.2f) * (dy * 1.2f);
                if (dist2 < r2)
                {
                    float t = 1.0f - dist2 / r2;
                    total += w.sagPx * t;
                }
            }
            return std::clamp(total * wobbliness_, -24.0f, 24.0f);
        }

    private:
        struct Spring
        {
            float x = 0.0f;
            float y = 0.0f;
            float radius = 90.0f;
            float dispX = 0.0f;
            float velX = 0.0f;
            float dispY = 0.0f;
            float velY = 0.0f;
        };

        struct WeightPoint
        {
            float x = 0.0f;
            float y = 0.0f;
            float sagPx = 4.5f;
            float radius = 76.0f;
        };

        static constexpr std::size_t kMaxSprings = 16;
        std::vector<Spring> springs_;
        std::vector<WeightPoint> weights_;
        bool enabled_ = false;
        bool textEnabled_ = true;
        float wobbliness_ = 1.0f;
    };
} // namespace xterm
