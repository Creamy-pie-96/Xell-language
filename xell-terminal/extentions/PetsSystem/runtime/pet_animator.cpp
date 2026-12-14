#include "pet_animator.hpp"

#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <cmath>

namespace xell::pets
{
    namespace
    {
        const std::string kEmptyName;

        glm::quat vec4ToQuat(const glm::vec4 &v)
        {
            // glTF stores quaternions as (x, y, z, w); glm::quat constructor is (w, x, y, z).
            return glm::normalize(glm::quat(v.w, v.x, v.y, v.z));
        }

        glm::vec3 sampleVec3(const AnimSampler &s, float t)
        {
            if (s.times.empty() || s.values.empty())
                return glm::vec3(0.0f);

            const bool isCubic = (s.interpolation == AnimationInterpolation::CubicSpline);
            const std::size_t stride = isCubic ? 3 : 1;
            const std::size_t valIdxOffset = isCubic ? 1 : 0;

            if (t <= s.times.front() || s.times.size() == 1)
                return glm::vec3(s.values[valIdxOffset]);
            if (t >= s.times.back())
                return glm::vec3(s.values[(s.times.size() - 1) * stride + valIdxOffset]);

            auto it = std::upper_bound(s.times.begin(), s.times.end(), t);
            std::size_t k1 = static_cast<std::size_t>(it - s.times.begin());
            std::size_t k0 = k1 - 1;

            if (s.interpolation == AnimationInterpolation::Step)
                return glm::vec3(s.values[k0 * stride + valIdxOffset]);

            float dt = s.times[k1] - s.times[k0];
            float alpha = (dt > 1e-6f) ? (t - s.times[k0]) / dt : 0.0f;

            if (!isCubic)
            {
                return glm::mix(glm::vec3(s.values[k0]), glm::vec3(s.values[k1]), alpha);
            }

            // glTF 2.0 cubic spline Hermite interpolation
            glm::vec3 p0(s.values[k0 * 3 + 1]);
            glm::vec3 m0 = dt * glm::vec3(s.values[k0 * 3 + 2]);
            glm::vec3 p1(s.values[k1 * 3 + 1]);
            glm::vec3 m1 = dt * glm::vec3(s.values[k1 * 3 + 0]);

            float u2 = alpha * alpha;
            float u3 = u2 * alpha;
            return (2.0f * u3 - 3.0f * u2 + 1.0f) * p0 +
                   (u3 - 2.0f * u2 + alpha) * m0 +
                   (-2.0f * u3 + 3.0f * u2) * p1 +
                   (u3 - u2) * m1;
        }

        glm::quat sampleQuat(const AnimSampler &s, float t)
        {
            if (s.times.empty() || s.values.empty())
                return glm::quat(1.0f, 0.0f, 0.0f, 0.0f);

            const bool isCubic = (s.interpolation == AnimationInterpolation::CubicSpline);
            const std::size_t stride = isCubic ? 3 : 1;
            const std::size_t valIdxOffset = isCubic ? 1 : 0;

            if (t <= s.times.front() || s.times.size() == 1)
                return vec4ToQuat(s.values[valIdxOffset]);
            if (t >= s.times.back())
                return vec4ToQuat(s.values[(s.times.size() - 1) * stride + valIdxOffset]);

            auto it = std::upper_bound(s.times.begin(), s.times.end(), t);
            std::size_t k1 = static_cast<std::size_t>(it - s.times.begin());
            std::size_t k0 = k1 - 1;

            if (s.interpolation == AnimationInterpolation::Step)
                return vec4ToQuat(s.values[k0 * stride + valIdxOffset]);

            float dt = s.times[k1] - s.times[k0];
            float alpha = (dt > 1e-6f) ? (t - s.times[k0]) / dt : 0.0f;

            if (!isCubic)
            {
                return glm::normalize(glm::slerp(
                    vec4ToQuat(s.values[k0]),
                    vec4ToQuat(s.values[k1]),
                    alpha));
            }

            glm::vec4 p0 = s.values[k0 * 3 + 1];
            glm::vec4 m0 = dt * s.values[k0 * 3 + 2];
            glm::vec4 p1 = s.values[k1 * 3 + 1];
            glm::vec4 m1 = dt * s.values[k1 * 3 + 0];

            float u2 = alpha * alpha;
            float u3 = u2 * alpha;
            glm::vec4 res = (2.0f * u3 - 3.0f * u2 + 1.0f) * p0 +
                            (u3 - 2.0f * u2 + alpha) * m0 +
                            (-2.0f * u3 + 3.0f * u2) * p1 +
                            (u3 - u2) * m1;
            return vec4ToQuat(res);
        }
    } // namespace

    void PetAnimator::bindModel(const PetModel *model)
    {
        model_ = model;
        currentClip_ = -1;
        prevClip_ = -1;
        currentTime_ = 0.0f;
        prevTime_ = 0.0f;
        blendElapsed_ = 0.0f;
        blendDuration_ = 0.0f;
        finished_ = false;

        if (!model_)
        {
            headNodeIdx_ = -1;
            boneOverrides_.clear();
            nodeWorld_.clear();
            jointMatrices_.clear();
            return;
        }

        boneOverrides_.clear();
        clipPoseBlends_.clear();
        modelRotations_.clear();
        headNodeIdx_ = findBoneNodeIndex("head");
        if (headNodeIdx_ < 0)
            headNodeIdx_ = findBoneNodeIndex("neck");

        const std::size_t nNodes = model_->nodes.size();
        poseA_.resize(nNodes);
        poseB_.resize(nNodes);
        nodeWorld_.assign(nNodes, glm::mat4(1.0f));
        jointMatrices_.assign(std::min(model_->joints.size(), kMaxSkinJoints), glm::mat4(1.0f));

        if (!model_->clips.empty())
        {
            if (!play("idle", true, 0.0f))
                play(model_->clips[0].name, true, 0.0f);
        }
        update(0.0f);
    }

    int PetAnimator::findBoneNodeIndex(const std::string &nameSubstring) const
    {
        if (!model_ || nameSubstring.empty())
            return -1;
        auto toLower = [](std::string s) {
            for (char &c : s)
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            return s;
        };
        const std::string needle = toLower(nameSubstring);
        for (std::size_t i = 0; i < model_->nodes.size(); ++i)
        {
            if (toLower(model_->nodes[i].name).find(needle) != std::string::npos)
                return static_cast<int>(i);
        }
        return -1;
    }

    void PetAnimator::setBoneRotationOffset(int nodeIdx, const glm::quat &rot, float weight)
    {
        if (nodeIdx < 0)
            return;
        boneOverrides_[nodeIdx] = BoneOverride{glm::normalize(rot), std::clamp(weight, 0.0f, 1.0f)};
    }

    void PetAnimator::setBoneRotationOffset(const std::string &boneName, const glm::quat &rot, float weight)
    {
        setBoneRotationOffset(findBoneNodeIndex(boneName), rot, weight);
    }

    void PetAnimator::clearBoneOverride(int nodeIdx)
    {
        boneOverrides_.erase(nodeIdx);
    }

    void PetAnimator::clearAllBoneOverrides()
    {
        boneOverrides_.clear();
    }

    bool PetAnimator::headModelPosition(glm::vec3 &out) const
    {
        if (headNodeIdx_ < 0 || headNodeIdx_ >= static_cast<int>(nodeWorld_.size()))
            return false;
        out = glm::vec3(nodeWorld_[static_cast<std::size_t>(headNodeIdx_)][3]);
        return true;
    }

    void PetAnimator::setBoneModelRotation(const std::string &boneName, const glm::vec3 &eulerDeg, float weight)
    {
        const int node = findBoneNodeIndex(boneName);
        if (node < 0)
            return;
        if (weight <= 0.001f)
        {
            modelRotations_.erase(node);
            return;
        }
        const glm::quat full = glm::quat(glm::radians(eulerDeg));
        modelRotations_[node] = glm::slerp(glm::quat(1.0f, 0.0f, 0.0f, 0.0f), full, std::min(1.0f, weight));
    }

    void PetAnimator::clearBoneModelRotations()
    {
        modelRotations_.clear();
    }

    void PetAnimator::clearHeadOverride()
    {
        if (headNodeIdx_ >= 0)
            boneOverrides_.erase(headNodeIdx_);
    }

    void PetAnimator::setNodePoseFromClip(const std::string &nodeName, const std::string &clipName, float weight)
    {
        const int node = findBoneNodeIndex(nodeName);
        if (node < 0)
            return;
        if (weight <= 0.001f)
        {
            clipPoseBlends_.erase(node);
            return;
        }
        const int clip = findClipIndex(clipName);
        if (clip < 0)
            return;
        clipPoseBlends_[node] = ClipPoseBlend{clip, std::min(1.0f, weight)};
    }

    void PetAnimator::aimHeadAt(const glm::vec2 &petPos, const glm::vec2 &targetPos, float bodyYawDeg, float weight)
    {
        if (headNodeIdx_ < 0)
            return;
        glm::vec2 delta = targetPos - petPos;
        float dist = std::sqrt(delta.x * delta.x + delta.y * delta.y);
        if (dist < 1.0f)
            return;

        // Desired world yaw in [-45, +45] deg, pitch in [-35, +35] deg
        float desiredYaw = std::clamp(delta.x / 110.0f, -1.0f, 1.0f) * 45.0f - bodyYawDeg * 0.35f;
        desiredYaw = std::clamp(desiredYaw, -48.0f, 48.0f);
        float desiredPitch = std::clamp(delta.y / 110.0f, -1.0f, 1.0f) * 35.0f;

        glm::quat targetQ = glm::quat(glm::vec3(glm::radians(desiredPitch), glm::radians(desiredYaw), 0.0f));
        smoothedHeadRot_ = glm::normalize(glm::slerp(smoothedHeadRot_, targetQ, 0.35f));
        setBoneRotationOffset(headNodeIdx_, smoothedHeadRot_, weight);
    }

    int PetAnimator::findClipIndex(const std::string &name) const
    {
        if (!model_)
            return -1;
        for (std::size_t i = 0; i < model_->clips.size(); ++i)
        {
            if (model_->clips[i].name == name)
                return static_cast<int>(i);
        }
        return -1;
    }

    bool PetAnimator::play(const std::string &clipName, bool loop, float blendSeconds)
    {
        int idx = findClipIndex(clipName);
        if (idx < 0)
            return false;

        if (loop && idx == currentClip_ && loop_ == loop && !finished_)
            return true;

        if (currentClip_ >= 0 && blendSeconds > 0.0f)
        {
            prevClip_ = currentClip_;
            prevTime_ = currentTime_;
            blendDuration_ = blendSeconds;
            blendElapsed_ = 0.0f;
        }
        else
        {
            prevClip_ = -1;
            blendDuration_ = 0.0f;
        }

        currentClip_ = idx;
        currentTime_ = 0.0f;
        loop_ = loop;
        finished_ = false;
        return true;
    }

    const std::string &PetAnimator::currentClipName() const
    {
        if (!model_ || currentClip_ < 0 || currentClip_ >= static_cast<int>(model_->clips.size()))
            return kEmptyName;
        return model_->clips[currentClip_].name;
    }

    bool PetAnimator::isFinished() const
    {
        return finished_;
    }

    void PetAnimator::evaluateClip(int clipIdx, float time, std::vector<NodePose> &outPoses) const
    {
        const std::size_t nNodes = model_->nodes.size();
        for (std::size_t i = 0; i < nNodes; ++i)
        {
            outPoses[i].t = model_->nodes[i].bindTranslation;
            outPoses[i].r = model_->nodes[i].bindRotation;
            outPoses[i].s = model_->nodes[i].bindScale;
        }

        if (clipIdx < 0 || clipIdx >= static_cast<int>(model_->clips.size()))
            return;

        const AnimationClip &clip = model_->clips[clipIdx];
        for (const AnimChannel &ch : clip.channels)
        {
            if (ch.targetNodeIndex < 0 || ch.targetNodeIndex >= static_cast<int>(nNodes))
                continue;
            if (ch.samplerIndex < 0 || ch.samplerIndex >= static_cast<int>(clip.samplers.size()))
                continue;

            const AnimSampler &samp = clip.samplers[ch.samplerIndex];
            NodePose &pose = outPoses[ch.targetNodeIndex];
            switch (ch.path)
            {
            case AnimationPath::Translation:
                pose.t = sampleVec3(samp, time);
                break;
            case AnimationPath::Rotation:
                pose.r = sampleQuat(samp, time);
                break;
            case AnimationPath::Scale:
                pose.s = sampleVec3(samp, time);
                break;
            }
        }
    }

    void PetAnimator::update(float dtSeconds)
    {
        if (!model_ || model_->nodes.empty())
            return;

        if (currentClip_ >= 0)
        {
            const float dur = model_->clips[currentClip_].duration;
            currentTime_ += dtSeconds;
            if (dur > 1e-6f)
            {
                if (loop_)
                {
                    currentTime_ = std::fmod(currentTime_, dur);
                    if (currentTime_ < 0.0f)
                        currentTime_ += dur;
                }
                else if (currentTime_ >= dur)
                {
                    currentTime_ = dur;
                    finished_ = true;
                }
            }
        }

        evaluateClip(currentClip_, currentTime_, poseA_);

        if (prevClip_ >= 0 && blendDuration_ > 0.0f)
        {
            blendElapsed_ += dtSeconds;
            float alpha = std::clamp(blendElapsed_ / blendDuration_, 0.0f, 1.0f);
            evaluateClip(prevClip_, prevTime_, poseB_);

            for (std::size_t i = 0; i < poseA_.size(); ++i)
            {
                poseA_[i].t = glm::mix(poseB_[i].t, poseA_[i].t, alpha);
                poseA_[i].r = glm::normalize(glm::slerp(poseB_[i].r, poseA_[i].r, alpha));
                poseA_[i].s = glm::mix(poseB_[i].s, poseA_[i].s, alpha);
            }

            if (alpha >= 1.0f)
                prevClip_ = -1;
        }

        // Borrowed node poses from other clips (static per clip: sampled at its start)
        for (const auto &kv : clipPoseBlends_)
        {
            const int idx = kv.first;
            if (idx < 0 || idx >= static_cast<int>(poseA_.size()) || kv.second.weight <= 0.001f)
                continue;
            poseC_.resize(poseA_.size());
            evaluateClip(kv.second.clipIdx, 0.0f, poseC_);
            const float a = kv.second.weight;
            poseA_[idx].t = glm::mix(poseA_[idx].t, poseC_[idx].t, a);
            poseA_[idx].r = glm::normalize(glm::slerp(poseA_[idx].r, poseC_[idx].r, a));
            poseA_[idx].s = glm::mix(poseA_[idx].s, poseC_[idx].s, a);
        }

        // Apply per-bone procedural rotation overrides (e.g. Head cursor tracking)
        for (const auto &kv : boneOverrides_)
        {
            int idx = kv.first;
            const BoneOverride &ov = kv.second;
            if (idx >= 0 && idx < static_cast<int>(poseA_.size()) && ov.weight > 0.001f)
            {
                glm::quat target = glm::normalize(ov.rotationOffset * poseA_[idx].r);
                poseA_[idx].r = glm::normalize(glm::slerp(poseA_[idx].r, target, ov.weight));
            }
        }

        // Compute world transforms in parent-before-child order
        for (int nodeIdx : model_->nodeEvaluationOrder)
        {
            const PetNode &node = model_->nodes[nodeIdx];
            NodePose p = poseA_[nodeIdx];
            if (!modelRotations_.empty())
            {
                auto it = modelRotations_.find(nodeIdx);
                if (it != modelRotations_.end())
                {
                    // R_local' = Rp^-1 * R_model * Rp * R_local: the offset is a rotation of the bone's
                    // world pose about a model axis, whatever the bone's own orientation.
                    glm::quat rp(1.0f, 0.0f, 0.0f, 0.0f);
                    if (node.parentIndex >= 0)
                    {
                        const glm::mat4 &pw = nodeWorld_[node.parentIndex];
                        const glm::mat3 rot(glm::normalize(glm::vec3(pw[0])), glm::normalize(glm::vec3(pw[1])),
                                            glm::normalize(glm::vec3(pw[2]))); // strip the scale
                        rp = glm::normalize(glm::quat_cast(rot));
                    }
                    p.r = glm::normalize(glm::inverse(rp) * it->second * rp * p.r);
                }
            }
            glm::mat4 local = glm::translate(glm::mat4(1.0f), p.t) *
                              glm::mat4_cast(p.r) *
                              glm::scale(glm::mat4(1.0f), p.s);

            if (node.parentIndex >= 0)
                nodeWorld_[nodeIdx] = nodeWorld_[node.parentIndex] * local;
            else
                nodeWorld_[nodeIdx] = local;
        }

        // Compute skinning matrices
        const std::size_t nJoints = std::min(model_->joints.size(), kMaxSkinJoints);
        jointMatrices_.resize(nJoints);
        for (std::size_t j = 0; j < nJoints; ++j)
        {
            const Joint &joint = model_->joints[j];
            if (joint.nodeIndex >= 0 && joint.nodeIndex < static_cast<int>(nodeWorld_.size()))
                jointMatrices_[j] = nodeWorld_[joint.nodeIndex] * joint.inverseBindMatrix;
            else
                jointMatrices_[j] = glm::mat4(1.0f);
        }
    }
} // namespace xell::pets
