#pragma once

#include "xell/pets/pet_model.hpp"
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <string>
#include <unordered_map>
#include <vector>

namespace xell::pets
{
    static constexpr std::size_t kMaxSkinJoints = 128;

    struct BoneOverride
    {
        glm::quat rotationOffset{1.0f, 0.0f, 0.0f, 0.0f};
        float weight = 0.0f;
    };

    class PetAnimator
    {
    public:
        void bindModel(const PetModel *model);

        bool play(const std::string &clipName, bool loop = true, float blendSeconds = 0.18f);
        void update(float dtSeconds);

        // --- Fine-grained Armature / Bone Control ---
        int findBoneNodeIndex(const std::string &nameSubstring) const;
        void setBoneRotationOffset(int nodeIdx, const glm::quat &rot, float weight = 1.0f);
        void setBoneRotationOffset(const std::string &boneName, const glm::quat &rot, float weight = 1.0f);
        void clearBoneOverride(int nodeIdx);
        void clearAllBoneOverrides();
        void clearHeadOverride();

        /// Procedural rotation of one bone in *model space* (Y up, +Z forward, +X the animal's left),
        /// applied after the clip and the head-look, so it never fights them and needs no knowledge of the
        /// bone's own axes. eulerDeg = (pitch about X, yaw about Y, roll about Z). weight <= 0 removes it.
        void setBoneModelRotation(const std::string &boneName, const glm::vec3 &eulerDeg, float weight = 1.0f);
        void clearBoneModelRotations();
        bool hasBone(const std::string &boneName) const { return findBoneNodeIndex(boneName) >= 0; }

        /// Blend one node's full pose (t/r/s) from another clip on top of whatever is playing,
        /// e.g. the eyelids from "sleep" while purring. weight <= 0 removes it.
        void setNodePoseFromClip(const std::string &nodeName, const std::string &clipName, float weight);

        /// Convenience helper: smoothly aim the Head bone toward a 2D screen target.
        void aimHeadAt(const glm::vec2 &petPos, const glm::vec2 &targetPos, float bodyYawDeg, float weight = 1.0f);

        const std::vector<glm::mat4> &jointMatrices() const { return jointMatrices_; }
        const std::vector<glm::mat4> &nodeWorldTransforms() const { return nodeWorld_; }
        const std::string &currentClipName() const;
        /// Head bone origin in model space (after the last update). false if the model has no head.
        bool headModelPosition(glm::vec3 &out) const;
        bool isFinished() const;

    private:
        struct NodePose
        {
            glm::vec3 t{0.0f};
            glm::quat r{1.0f, 0.0f, 0.0f, 0.0f};
            glm::vec3 s{1.0f};
        };

        void evaluateClip(int clipIdx, float time, std::vector<NodePose> &outPoses) const;
        int findClipIndex(const std::string &name) const;

        const PetModel *model_ = nullptr;
        int headNodeIdx_ = -1;
        int currentClip_ = -1;
        int prevClip_ = -1;
        float currentTime_ = 0.0f;
        float prevTime_ = 0.0f;
        float blendElapsed_ = 0.0f;
        float blendDuration_ = 0.0f;
        bool loop_ = true;
        bool finished_ = false;

        std::vector<NodePose> poseA_;
        std::vector<NodePose> poseB_;
        std::vector<glm::mat4> nodeWorld_;
        std::vector<glm::mat4> jointMatrices_;
        std::unordered_map<int, BoneOverride> boneOverrides_;
        std::unordered_map<int, glm::quat> modelRotations_; // node -> model-space rotation (weight baked in)
        struct ClipPoseBlend
        {
            int clipIdx = -1;
            float weight = 0.0f;
        };
        std::unordered_map<int, ClipPoseBlend> clipPoseBlends_; // node -> clip
        std::vector<NodePose> poseC_;
        glm::quat smoothedHeadRot_{1.0f, 0.0f, 0.0f, 0.0f};
    };
} // namespace xell::pets
