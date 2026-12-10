#pragma once

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace xell::pets {

enum class AnimationInterpolation : std::uint8_t {
    Linear,
    Step,
    CubicSpline
};

enum class AnimationPath : std::uint8_t {
    Translation,
    Rotation,
    Scale
};

enum class PetAlphaMode : std::uint8_t {
    Opaque,
    Mask,
    Blend
};

// Matches glTF JOINTS_0 / WEIGHTS_0. Joint indices are unsigned in glTF.
struct PetVertex {
    glm::vec3 position{0.0f};
    glm::vec3 normal{0.0f, 1.0f, 0.0f};
    glm::vec2 texCoord{0.0f};
    glm::uvec4 joints{0u};
    glm::vec4 weights{1.0f, 0.0f, 0.0f, 0.0f};
};

struct PetGpuPrimitive {
    std::uint32_t vao = 0;
    std::uint32_t vbo = 0;
    std::uint32_t ebo = 0;
    std::uint32_t indexCount = 0;
    int materialIndex = -1;

    PetGpuPrimitive() = default;
    ~PetGpuPrimitive();
    PetGpuPrimitive(const PetGpuPrimitive&) = delete;
    PetGpuPrimitive& operator=(const PetGpuPrimitive&) = delete;
    PetGpuPrimitive(PetGpuPrimitive&& other) noexcept;
    PetGpuPrimitive& operator=(PetGpuPrimitive&& other) noexcept;

    void Reset() noexcept;
};

struct PetTexture {
    std::uint32_t id = 0;
    int width = 0;
    int height = 0;

    PetTexture() = default;
    ~PetTexture();
    PetTexture(const PetTexture&) = delete;
    PetTexture& operator=(const PetTexture&) = delete;
    PetTexture(PetTexture&& other) noexcept;
    PetTexture& operator=(PetTexture&& other) noexcept;

    void Reset() noexcept;
};

struct PetMaterial {
    glm::vec4 baseColorFactor{1.0f};
    int baseColorTextureIndex = -1; // Index into PetModel::textures.
    PetAlphaMode alphaMode = PetAlphaMode::Opaque;
    float alphaCutoff = 0.5f;
    bool doubleSided = false;
};

// Every glTF node is retained, not only skin joints. This matters because
// non-joint intermediary nodes can contribute transforms to a joint.
struct PetNode {
    int parentIndex = -1;
    std::vector<int> children;

    glm::vec3 bindTranslation{0.0f};
    glm::quat bindRotation{1.0f, 0.0f, 0.0f, 0.0f}; // GLM order: w, x, y, z.
    glm::vec3 bindScale{1.0f};
    glm::mat4 bindLocalTransform{1.0f};

    int jointIndex = -1; // Skin-palette index, or -1 for a non-joint node.
    std::string name;
};

struct Joint {
    int nodeIndex = -1;       // Index into PetModel::nodes / glTF nodes.
    int parentIndex = -1;     // Nearest ancestor joint, or -1.
    glm::mat4 inverseBindMatrix{1.0f};
    glm::mat4 localBindTransform{1.0f};
};

struct AnimSampler {
    std::vector<float> times;

    // LINEAR / STEP: one value per key.
    // CUBICSPLINE: [in-tangent, value, out-tangent] for each key.
    // Translation and scale use xyz (w = 0); rotations use xyzw.
    std::vector<glm::vec4> values;
    std::uint8_t componentCount = 0; // 3 for T/S, 4 for R.
    AnimationInterpolation interpolation = AnimationInterpolation::Linear;
};

struct AnimChannel {
    int targetNodeIndex = -1;
    int targetJointIndex = -1; // -1 when the target is an intermediary node.
    AnimationPath path = AnimationPath::Translation;
    int samplerIndex = -1;
};

struct AnimationClip {
    std::string name;
    float duration = 0.0f;
    std::vector<AnimSampler> samplers;
    std::vector<AnimChannel> channels;
};

struct PetMeshInstance {
    int nodeIndex = -1;
    int skinIndex = -1;
    std::vector<PetGpuPrimitive> primitives;
};

struct PetModel {
    PetModel() = default;
    ~PetModel() = default;
    PetModel(const PetModel&) = delete;
    PetModel& operator=(const PetModel&) = delete;
    PetModel(PetModel&&) noexcept = default;
    PetModel& operator=(PetModel&&) noexcept = default;

    std::vector<PetNode> nodes;
    std::vector<int> nodeEvaluationOrder; // Parent-before-child ordering.

    std::vector<Joint> joints;
    std::unordered_map<int, int> nodeToJoint; // glTF node index -> skin palette index.

    std::vector<PetMeshInstance> meshInstances;
    std::vector<PetMaterial> materials;
    std::vector<PetTexture> textures; // Indexed like glTF textures.
    std::vector<AnimationClip> clips;

    int skinIndex = -1;
    std::string sourcePath;
};

} // namespace xell::pets
