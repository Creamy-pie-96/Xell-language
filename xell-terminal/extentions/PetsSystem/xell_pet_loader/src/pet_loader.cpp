#include "xell/pets/pet_loader.hpp"

// Xell currently uses OpenGL 4.6. If your GL loader header differs, change
// this include only; the public pet headers do not expose GL types.
#include <glad/glad.h>

#include <tiny_gltf.h>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtx/matrix_decompose.hpp>
#include <glm/gtx/norm.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <fstream>
#include <iostream>
#include <limits>
#include <sstream>
#include <utility>

namespace xell::pets {
namespace {

constexpr double kWeightEpsilon = 1.0e-8;
constexpr float kNormalEpsilon = 1.0e-12f;
constexpr std::size_t kMaxAccessorElements = 2'000'000;
constexpr std::size_t kMaxTextureUploadBytes = 64u * 1024u * 1024u;

[[noreturn]] void Fail(const std::string& message) {
    throw PetLoadError(message);
}

std::string WithPath(const std::filesystem::path& path, const std::string& message) {
    return path.string() + ": " + message;
}

bool IsFinite(double value) noexcept {
    return std::isfinite(value);
}

bool IsFinite(const glm::vec3& value) noexcept {
    return IsFinite(value.x) && IsFinite(value.y) && IsFinite(value.z);
}

bool IsFinite(const glm::vec4& value) noexcept {
    return IsFinite(value.x) && IsFinite(value.y) && IsFinite(value.z) && IsFinite(value.w);
}

bool IsFinite(const glm::mat4& value) noexcept {
    for (int column = 0; column < 4; ++column) {
        for (int row = 0; row < 4; ++row) {
            if (!std::isfinite(value[column][row])) return false;
        }
    }
    return true;
}

std::size_t ComponentSize(int componentType) {
    switch (componentType) {
        case TINYGLTF_COMPONENT_TYPE_BYTE:
        case TINYGLTF_COMPONENT_TYPE_UNSIGNED_BYTE:
            return 1;
        case TINYGLTF_COMPONENT_TYPE_SHORT:
        case TINYGLTF_COMPONENT_TYPE_UNSIGNED_SHORT:
            return 2;
        case TINYGLTF_COMPONENT_TYPE_INT:
        case TINYGLTF_COMPONENT_TYPE_UNSIGNED_INT:
        case TINYGLTF_COMPONENT_TYPE_FLOAT:
            return 4;
        case TINYGLTF_COMPONENT_TYPE_DOUBLE:
            return 8;
        default:
            Fail("unsupported glTF accessor component type " + std::to_string(componentType));
    }
}

std::size_t ComponentCount(int type) {
    switch (type) {
        case TINYGLTF_TYPE_SCALAR: return 1;
        case TINYGLTF_TYPE_VEC2: return 2;
        case TINYGLTF_TYPE_VEC3: return 3;
        case TINYGLTF_TYPE_VEC4: return 4;
        case TINYGLTF_TYPE_MAT2: return 4;
        case TINYGLTF_TYPE_MAT3: return 9;
        case TINYGLTF_TYPE_MAT4: return 16;
        default:
            Fail("unsupported glTF accessor type " + std::to_string(type));
    }
}

const unsigned char* GetBufferViewData(const tinygltf::Model& model,
                                       int bufferViewIndex,
                                       std::size_t& byteLength) {
    if (bufferViewIndex < 0 || static_cast<std::size_t>(bufferViewIndex) >= model.bufferViews.size()) {
        Fail("accessor references an invalid bufferView");
    }

    const tinygltf::BufferView& view = model.bufferViews[static_cast<std::size_t>(bufferViewIndex)];
    if (view.buffer < 0 || static_cast<std::size_t>(view.buffer) >= model.buffers.size()) {
        Fail("bufferView references an invalid buffer");
    }

    const tinygltf::Buffer& buffer = model.buffers[static_cast<std::size_t>(view.buffer)];
    if (view.byteOffset > buffer.data.size() ||
        view.byteLength > buffer.data.size() - view.byteOffset) {
        Fail("bufferView range exceeds its backing buffer");
    }

    byteLength = view.byteLength;
    return buffer.data.data() + view.byteOffset;
}

const unsigned char* ElementAddress(const tinygltf::Model& model,
                                    const tinygltf::Accessor& accessor,
                                    std::size_t elementIndex,
                                    std::size_t elementSize) {
    if (accessor.bufferView < 0) {
        return nullptr; // Legal for sparse accessors; initial values are zero.
    }
    if (elementIndex >= accessor.count) {
        Fail("accessor element index is out of range");
    }

    std::size_t viewLength = 0;
    const unsigned char* viewData = GetBufferViewData(model, accessor.bufferView, viewLength);
    const tinygltf::BufferView& view = model.bufferViews[static_cast<std::size_t>(accessor.bufferView)];
    const int strideValue = accessor.ByteStride(view);
    if (strideValue < 0) {
        Fail("accessor has an invalid byte stride");
    }

    const std::size_t stride = static_cast<std::size_t>(strideValue);
    if (stride < elementSize) {
        Fail("accessor stride is smaller than its element size");
    }
    if (accessor.byteOffset > viewLength) {
        Fail("accessor byteOffset exceeds its bufferView");
    }

    // Subtraction-based checks avoid overflow in offset + index * stride.
    const std::size_t available = viewLength - accessor.byteOffset;
    if (elementIndex > 0 && stride > (std::numeric_limits<std::size_t>::max() / elementIndex)) {
        Fail("accessor byte offset overflow");
    }
    const std::size_t relative = elementIndex * stride;
    if (relative > available || elementSize > available - relative) {
        Fail("accessor element exceeds its bufferView");
    }
    return viewData + accessor.byteOffset + relative;
}

template <typename T>
T ReadUnaligned(const unsigned char* data) {
    T value{};
    std::memcpy(&value, data, sizeof(T));
    return value;
}

double ReadComponentAsDouble(const unsigned char* data,
                             int componentType,
                             bool normalized) {
    switch (componentType) {
        case TINYGLTF_COMPONENT_TYPE_BYTE: {
            const auto value = ReadUnaligned<std::int8_t>(data);
            return normalized ? std::max(-1.0, static_cast<double>(value) / 127.0)
                              : static_cast<double>(value);
        }
        case TINYGLTF_COMPONENT_TYPE_UNSIGNED_BYTE: {
            const auto value = ReadUnaligned<std::uint8_t>(data);
            return normalized ? static_cast<double>(value) / 255.0
                              : static_cast<double>(value);
        }
        case TINYGLTF_COMPONENT_TYPE_SHORT: {
            const auto value = ReadUnaligned<std::int16_t>(data);
            return normalized ? std::max(-1.0, static_cast<double>(value) / 32767.0)
                              : static_cast<double>(value);
        }
        case TINYGLTF_COMPONENT_TYPE_UNSIGNED_SHORT: {
            const auto value = ReadUnaligned<std::uint16_t>(data);
            return normalized ? static_cast<double>(value) / 65535.0
                              : static_cast<double>(value);
        }
        case TINYGLTF_COMPONENT_TYPE_INT: {
            const auto value = ReadUnaligned<std::int32_t>(data);
            return normalized ? std::max(-1.0, static_cast<double>(value) / 2147483647.0)
                              : static_cast<double>(value);
        }
        case TINYGLTF_COMPONENT_TYPE_UNSIGNED_INT: {
            const auto value = ReadUnaligned<std::uint32_t>(data);
            return normalized ? static_cast<double>(value) / 4294967295.0
                              : static_cast<double>(value);
        }
        case TINYGLTF_COMPONENT_TYPE_FLOAT:
            return static_cast<double>(ReadUnaligned<float>(data));
        case TINYGLTF_COMPONENT_TYPE_DOUBLE:
            return ReadUnaligned<double>(data);
        default:
            Fail("unsupported accessor component type " + std::to_string(componentType));
    }
}

std::uint32_t ReadSparseIndex(const unsigned char* data, int componentType) {
    switch (componentType) {
        case TINYGLTF_COMPONENT_TYPE_UNSIGNED_BYTE:
            return ReadUnaligned<std::uint8_t>(data);
        case TINYGLTF_COMPONENT_TYPE_UNSIGNED_SHORT:
            return ReadUnaligned<std::uint16_t>(data);
        case TINYGLTF_COMPONENT_TYPE_UNSIGNED_INT:
            return ReadUnaligned<std::uint32_t>(data);
        default:
            Fail("sparse accessor indices must be unsigned byte, short, or int");
    }
}

std::vector<double> ReadAccessorDoubles(const tinygltf::Model& model, int accessorIndex) {
    if (accessorIndex < 0 || static_cast<std::size_t>(accessorIndex) >= model.accessors.size()) {
        Fail("primitive or animation references an invalid accessor");
    }

    const tinygltf::Accessor& accessor = model.accessors[static_cast<std::size_t>(accessorIndex)];
    if (accessor.count > kMaxAccessorElements) {
        Fail("accessor element count exceeds the pet loader safety limit");
    }
    if (accessor.bufferView < 0 && !accessor.sparse.isSparse) {
        Fail("accessor has neither a bufferView nor sparse values");
    }
    const std::size_t components = ComponentCount(accessor.type);
    const std::size_t componentSize = ComponentSize(accessor.componentType);
    if (accessor.count > (std::numeric_limits<std::size_t>::max() / components)) {
        Fail("accessor is too large");
    }

    const std::size_t valueCount = accessor.count * components;
    std::vector<double> result(valueCount, 0.0);
    const std::size_t elementSize = components * componentSize;

    // Dense base data. Accessors without a bufferView are initialized to zero.
    if (accessor.bufferView >= 0) {
        for (std::size_t element = 0; element < accessor.count; ++element) {
            const unsigned char* src = ElementAddress(model, accessor, element, elementSize);
            for (std::size_t component = 0; component < components; ++component) {
                result[element * components + component] =
                    ReadComponentAsDouble(src + component * componentSize,
                                          accessor.componentType,
                                          accessor.normalized);
            }
        }
    }

    // Apply sparse overrides, if any.
    if (accessor.sparse.isSparse) {
        if (accessor.sparse.count < 0 ||
            static_cast<std::size_t>(accessor.sparse.count) > accessor.count) {
            Fail("sparse accessor count is invalid");
        }

        std::size_t indexViewLength = 0;
        const unsigned char* indexViewData =
            GetBufferViewData(model, accessor.sparse.indices.bufferView, indexViewLength);
        const tinygltf::BufferView& indexView =
            model.bufferViews[static_cast<std::size_t>(accessor.sparse.indices.bufferView)];
        const std::size_t indexSize = ComponentSize(accessor.sparse.indices.componentType);
        if (accessor.sparse.indices.componentType != TINYGLTF_COMPONENT_TYPE_UNSIGNED_BYTE &&
            accessor.sparse.indices.componentType != TINYGLTF_COMPONENT_TYPE_UNSIGNED_SHORT &&
            accessor.sparse.indices.componentType != TINYGLTF_COMPONENT_TYPE_UNSIGNED_INT) {
            Fail("sparse accessor uses an invalid index component type");
        }
        if (accessor.sparse.indices.byteOffset > indexViewLength) {
            Fail("sparse index offset exceeds its bufferView");
        }

        std::size_t valueViewLength = 0;
        const unsigned char* valueViewData =
            GetBufferViewData(model, accessor.sparse.values.bufferView, valueViewLength);
        const tinygltf::BufferView& valueView =
            model.bufferViews[static_cast<std::size_t>(accessor.sparse.values.bufferView)];
        if (accessor.sparse.values.byteOffset > valueViewLength) {
            Fail("sparse value offset exceeds its bufferView");
        }

        const std::size_t sparseCount = static_cast<std::size_t>(accessor.sparse.count);
        const std::size_t indexStart = accessor.sparse.indices.byteOffset;
        const std::size_t valueStart = accessor.sparse.values.byteOffset;

        // glTF sparse index/value bufferViews are tightly packed. Reject a
        // byteStride rather than accidentally walking beyond the checked range.
        if (indexView.byteStride != 0 || valueView.byteStride != 0) {
            Fail("sparse accessor bufferViews must not define byteStride");
        }
        if (sparseCount > 0 && indexSize > (indexViewLength - indexStart) / sparseCount) {
            Fail("sparse indices exceed their bufferView");
        }
        if (sparseCount > 0 && elementSize > (valueViewLength - valueStart) / sparseCount) {
            Fail("sparse values exceed their bufferView");
        }

        const std::size_t indexStride = indexSize;
        const std::size_t valueStride = elementSize;
        std::uint32_t previousDestination = 0;
        for (std::size_t i = 0; i < sparseCount; ++i) {
            const std::uint32_t destination = ReadSparseIndex(
                indexViewData + indexStart + i * indexStride,
                accessor.sparse.indices.componentType);
            if (destination >= accessor.count) {
                Fail("sparse accessor index is out of range");
            }
            if (i > 0 && destination <= previousDestination) {
                Fail("sparse accessor indices must be strictly increasing");
            }
            previousDestination = destination;
            const unsigned char* src = valueViewData + valueStart + i * valueStride;
            for (std::size_t component = 0; component < components; ++component) {
                result[static_cast<std::size_t>(destination) * components + component] =
                    ReadComponentAsDouble(src + component * componentSize,
                                          accessor.componentType,
                                          accessor.normalized);
            }
        }
    }

    for (double value : result) {
        if (!IsFinite(value)) {
            Fail("accessor contains NaN or infinity");
        }
    }
    return result;
}

void RequireAccessorType(const tinygltf::Model& model,
                         int accessorIndex,
                         int expectedType,
                         const char* semantic) {
    if (accessorIndex < 0 || static_cast<std::size_t>(accessorIndex) >= model.accessors.size()) {
        Fail(std::string("missing or invalid ") + semantic + " accessor");
    }
    if (model.accessors[static_cast<std::size_t>(accessorIndex)].type != expectedType) {
        Fail(std::string(semantic) + " accessor has the wrong shape");
    }
}

void RequirePositionFormat(const tinygltf::Model& model, int accessorIndex) {
    RequireAccessorType(model, accessorIndex, TINYGLTF_TYPE_VEC3, "POSITION");
    const auto& accessor = model.accessors[static_cast<std::size_t>(accessorIndex)];
    if (accessor.componentType != TINYGLTF_COMPONENT_TYPE_FLOAT || accessor.normalized) {
        Fail("POSITION must be non-normalized FLOAT VEC3 data");
    }
}

void RequireNormalFormat(const tinygltf::Model& model, int accessorIndex) {
    RequireAccessorType(model, accessorIndex, TINYGLTF_TYPE_VEC3, "NORMAL");
    const auto& accessor = model.accessors[static_cast<std::size_t>(accessorIndex)];
    const bool validFloat = accessor.componentType == TINYGLTF_COMPONENT_TYPE_FLOAT && !accessor.normalized;
    const bool validNormalizedInteger = accessor.normalized &&
        (accessor.componentType == TINYGLTF_COMPONENT_TYPE_BYTE ||
         accessor.componentType == TINYGLTF_COMPONENT_TYPE_SHORT);
    if (!validFloat && !validNormalizedInteger) {
        Fail("NORMAL must be FLOAT or normalized BYTE/SHORT VEC3 data");
    }
}

void RequireTexCoordFormat(const tinygltf::Model& model, int accessorIndex) {
    RequireAccessorType(model, accessorIndex, TINYGLTF_TYPE_VEC2, "TEXCOORD_0");
    const auto& accessor = model.accessors[static_cast<std::size_t>(accessorIndex)];
    const bool validFloat = accessor.componentType == TINYGLTF_COMPONENT_TYPE_FLOAT && !accessor.normalized;
    const bool validNormalizedInteger = accessor.normalized &&
        (accessor.componentType == TINYGLTF_COMPONENT_TYPE_UNSIGNED_BYTE ||
         accessor.componentType == TINYGLTF_COMPONENT_TYPE_UNSIGNED_SHORT);
    if (!validFloat && !validNormalizedInteger) {
        Fail("TEXCOORD_0 must be FLOAT or normalized UNSIGNED_BYTE/UNSIGNED_SHORT VEC2 data");
    }
}

void RequireWeightFormat(const tinygltf::Model& model, int accessorIndex) {
    RequireAccessorType(model, accessorIndex, TINYGLTF_TYPE_VEC4, "WEIGHTS_0");
    const auto& accessor = model.accessors[static_cast<std::size_t>(accessorIndex)];
    const bool validFloat = accessor.componentType == TINYGLTF_COMPONENT_TYPE_FLOAT && !accessor.normalized;
    const bool validNormalizedInteger = accessor.normalized &&
        (accessor.componentType == TINYGLTF_COMPONENT_TYPE_UNSIGNED_BYTE ||
         accessor.componentType == TINYGLTF_COMPONENT_TYPE_UNSIGNED_SHORT);
    if (!validFloat && !validNormalizedInteger) {
        Fail("WEIGHTS_0 must be FLOAT or normalized UNSIGNED_BYTE/UNSIGNED_SHORT VEC4 data");
    }
}

std::vector<glm::vec3> ReadVec3Accessor(const tinygltf::Model& model,
                                       int accessorIndex,
                                       const char* semantic) {
    RequireAccessorType(model, accessorIndex, TINYGLTF_TYPE_VEC3, semantic);
    const auto values = ReadAccessorDoubles(model, accessorIndex);
    std::vector<glm::vec3> result;
    result.reserve(values.size() / 3);
    for (std::size_t i = 0; i < values.size(); i += 3) {
        result.emplace_back(static_cast<float>(values[i]),
                            static_cast<float>(values[i + 1]),
                            static_cast<float>(values[i + 2]));
    }
    return result;
}

std::vector<glm::vec2> ReadVec2Accessor(const tinygltf::Model& model,
                                       int accessorIndex,
                                       const char* semantic) {
    RequireAccessorType(model, accessorIndex, TINYGLTF_TYPE_VEC2, semantic);
    const auto values = ReadAccessorDoubles(model, accessorIndex);
    std::vector<glm::vec2> result;
    result.reserve(values.size() / 2);
    for (std::size_t i = 0; i < values.size(); i += 2) {
        result.emplace_back(static_cast<float>(values[i]), static_cast<float>(values[i + 1]));
    }
    return result;
}

std::vector<std::uint32_t> ReadIndexAccessor(const tinygltf::Model& model,
                                             int accessorIndex) {
    RequireAccessorType(model, accessorIndex, TINYGLTF_TYPE_SCALAR, "index");
    const tinygltf::Accessor& accessor = model.accessors[static_cast<std::size_t>(accessorIndex)];
    if (accessor.normalized ||
        (accessor.componentType != TINYGLTF_COMPONENT_TYPE_UNSIGNED_BYTE &&
         accessor.componentType != TINYGLTF_COMPONENT_TYPE_UNSIGNED_SHORT &&
         accessor.componentType != TINYGLTF_COMPONENT_TYPE_UNSIGNED_INT)) {
        Fail("index accessor must use an unsigned integer component type");
    }
    const auto values = ReadAccessorDoubles(model, accessorIndex);
    std::vector<std::uint32_t> result;
    result.reserve(values.size());
    for (double value : values) {
        if (value < 0.0 || value > static_cast<double>(std::numeric_limits<std::uint32_t>::max())) {
            Fail("index accessor contains an out-of-range value");
        }
        result.push_back(static_cast<std::uint32_t>(value));
    }
    return result;
}

std::vector<glm::uvec4> ReadJointAccessor(const tinygltf::Model& model,
                                         int accessorIndex) {
    RequireAccessorType(model, accessorIndex, TINYGLTF_TYPE_VEC4, "JOINTS_0");
    const tinygltf::Accessor& accessor = model.accessors[static_cast<std::size_t>(accessorIndex)];
    if (accessor.normalized ||
        (accessor.componentType != TINYGLTF_COMPONENT_TYPE_UNSIGNED_BYTE &&
         accessor.componentType != TINYGLTF_COMPONENT_TYPE_UNSIGNED_SHORT)) {
        Fail("JOINTS_0 must use UNSIGNED_BYTE or UNSIGNED_SHORT and must not be normalized");
    }
    const auto values = ReadAccessorDoubles(model, accessorIndex);
    std::vector<glm::uvec4> result;
    result.reserve(values.size() / 4);
    for (std::size_t i = 0; i < values.size(); i += 4) {
        result.emplace_back(static_cast<std::uint32_t>(values[i]),
                            static_cast<std::uint32_t>(values[i + 1]),
                            static_cast<std::uint32_t>(values[i + 2]),
                            static_cast<std::uint32_t>(values[i + 3]));
    }
    return result;
}

std::vector<glm::vec4> ReadWeightAccessor(const tinygltf::Model& model,
                                         int accessorIndex) {
    RequireWeightFormat(model, accessorIndex);
    const auto values = ReadAccessorDoubles(model, accessorIndex);
    std::vector<glm::vec4> result;
    result.reserve(values.size() / 4);
    for (std::size_t i = 0; i < values.size(); i += 4) {
        result.emplace_back(static_cast<float>(values[i]),
                            static_cast<float>(values[i + 1]),
                            static_cast<float>(values[i + 2]),
                            static_cast<float>(values[i + 3]));
    }
    return result;
}

glm::mat4 ReadGlmMatrix(const std::vector<double>& values, std::size_t offset) {
    glm::mat4 matrix(1.0f);
    // glTF matrix arrays are column-major, matching GLM's matrix indexing.
    for (int column = 0; column < 4; ++column) {
        for (int row = 0; row < 4; ++row) {
            matrix[column][row] = static_cast<float>(values[offset + static_cast<std::size_t>(column * 4 + row)]);
        }
    }
    return matrix;
}

std::vector<glm::mat4> ReadMat4Accessor(const tinygltf::Model& model, int accessorIndex) {
    RequireAccessorType(model, accessorIndex, TINYGLTF_TYPE_MAT4, "inverseBindMatrices");
    const tinygltf::Accessor& accessor = model.accessors[static_cast<std::size_t>(accessorIndex)];
    if (accessor.componentType != TINYGLTF_COMPONENT_TYPE_FLOAT || accessor.normalized) {
        Fail("inverseBindMatrices must be FLOAT MAT4 data");
    }
    const auto values = ReadAccessorDoubles(model, accessorIndex);
    std::vector<glm::mat4> result;
    result.reserve(accessor.count);
    for (std::size_t i = 0; i < values.size(); i += 16) {
        result.push_back(ReadGlmMatrix(values, i));
    }
    return result;
}

void BuildNodeHierarchy(const tinygltf::Model& source, PetModel& result) {
    result.nodes.resize(source.nodes.size());

    for (std::size_t i = 0; i < source.nodes.size(); ++i) {
        const tinygltf::Node& src = source.nodes[i];
        PetNode& dst = result.nodes[i];
        dst.name = src.name;

        if (!src.matrix.empty() && src.matrix.size() != 16) {
            Fail("node matrix must contain exactly 16 values");
        }
        if (src.matrix.size() == 16) {
            if (!src.translation.empty() || !src.rotation.empty() || !src.scale.empty()) {
                Fail("glTF node must not define matrix and TRS properties together");
            }
            std::vector<double> matrixValues(src.matrix.begin(), src.matrix.end());
            dst.bindLocalTransform = ReadGlmMatrix(matrixValues, 0);
            if (!IsFinite(dst.bindLocalTransform)) {
                Fail("node matrix contains a non-finite value or exceeds float range");
            }

            glm::vec3 skew(0.0f);
            glm::vec4 perspective(0.0f);
            if (!glm::decompose(dst.bindLocalTransform,
                               dst.bindScale,
                               dst.bindRotation,
                               dst.bindTranslation,
                               skew,
                               perspective)) {
                Fail("node " + std::to_string(i) + " has a matrix that cannot be decomposed into TRS");
            }
            if (glm::length(skew) > 1.0e-4f ||
                glm::length(glm::vec3(perspective)) > 1.0e-4f ||
                std::abs(perspective.w - 1.0f) > 1.0e-4f) {
                Fail("node " + std::to_string(i) + " uses shear or perspective, which the pet animator does not support");
            }
            const float rotationLength2 = glm::dot(dst.bindRotation, dst.bindRotation);
            if (!std::isfinite(rotationLength2) || rotationLength2 < 1.0e-12f ||
                !IsFinite(dst.bindTranslation) || !IsFinite(glm::vec4(dst.bindScale, 0.0f))) {
                Fail("node matrix decomposes to an invalid TRS transform");
            }
            dst.bindRotation = glm::normalize(dst.bindRotation);
        } else {
            if (!src.translation.empty()) {
                if (src.translation.size() != 3) Fail("node translation must contain 3 values");
                dst.bindTranslation = glm::vec3(static_cast<float>(src.translation[0]),
                                                static_cast<float>(src.translation[1]),
                                                static_cast<float>(src.translation[2]));
            }
            if (!src.rotation.empty()) {
                if (src.rotation.size() != 4) Fail("node rotation must contain 4 values");
                const glm::quat rotation(
                    static_cast<float>(src.rotation[3]),
                    static_cast<float>(src.rotation[0]),
                    static_cast<float>(src.rotation[1]),
                    static_cast<float>(src.rotation[2]));
                const float rotationLength2 = glm::dot(rotation, rotation);
                if (!std::isfinite(rotationLength2) || rotationLength2 < 1.0e-12f) {
                    Fail("node rotation is not a valid quaternion");
                }
                dst.bindRotation = glm::normalize(rotation);
            }
            if (!src.scale.empty()) {
                if (src.scale.size() != 3) Fail("node scale must contain 3 values");
                dst.bindScale = glm::vec3(static_cast<float>(src.scale[0]),
                                          static_cast<float>(src.scale[1]),
                                          static_cast<float>(src.scale[2]));
            }
            if (!IsFinite(dst.bindTranslation) || !IsFinite(glm::vec4(dst.bindScale, 0.0f)) ||
                !std::isfinite(glm::dot(dst.bindRotation, dst.bindRotation))) {
                Fail("node contains a non-finite transform");
            }
            dst.bindLocalTransform = glm::translate(glm::mat4(1.0f), dst.bindTranslation) *
                                     glm::mat4_cast(dst.bindRotation) *
                                     glm::scale(glm::mat4(1.0f), dst.bindScale);
        }

        dst.children.reserve(src.children.size());
        for (int child : src.children) {
            if (child < 0 || static_cast<std::size_t>(child) >= source.nodes.size()) {
                Fail("node hierarchy contains an invalid child index");
            }
            dst.children.push_back(child);
        }
    }

    // glTF nodes form a forest: each node may have at most one parent.
    for (std::size_t parent = 0; parent < result.nodes.size(); ++parent) {
        for (int child : result.nodes[parent].children) {
            PetNode& childNode = result.nodes[static_cast<std::size_t>(child)];
            if (childNode.parentIndex != -1) {
                Fail("glTF node has more than one parent");
            }
            childNode.parentIndex = static_cast<int>(parent);
        }
    }

    // Generate a deterministic parent-before-child evaluation order and detect cycles.
    std::vector<std::uint8_t> visit(result.nodes.size(), 0);
    auto visitNode = [&](auto&& self, int nodeIndex) -> void {
        auto& state = visit[static_cast<std::size_t>(nodeIndex)];
        if (state == 1) Fail("glTF node hierarchy contains a cycle");
        if (state == 2) return;
        state = 1;
        result.nodeEvaluationOrder.push_back(nodeIndex);
        for (int child : result.nodes[static_cast<std::size_t>(nodeIndex)].children) {
            self(self, child);
        }
        state = 2;
    };

    for (std::size_t i = 0; i < result.nodes.size(); ++i) {
        if (result.nodes[i].parentIndex == -1) visitNode(visitNode, static_cast<int>(i));
    }
    if (result.nodeEvaluationOrder.size() != result.nodes.size()) {
        Fail("glTF node hierarchy contains an unreachable cycle");
    }
}

int FindAttribute(const tinygltf::Primitive& primitive, const char* name) {
    const auto it = primitive.attributes.find(name);
    return it == primitive.attributes.end() ? -1 : it->second;
}

std::vector<std::uint32_t> Triangulate(std::vector<std::uint32_t> indices, int mode) {
    if (mode == -1 || mode == TINYGLTF_MODE_TRIANGLES) {
        if (indices.size() % 3 != 0) Fail("triangle primitive index count is not divisible by 3");
        return indices;
    }

    std::vector<std::uint32_t> triangles;
    if (mode == TINYGLTF_MODE_TRIANGLE_STRIP) {
        if (indices.size() >= 3) triangles.reserve((indices.size() - 2) * 3);
        for (std::size_t i = 2; i < indices.size(); ++i) {
            const std::uint32_t a = indices[i - 2];
            const std::uint32_t b = indices[i - 1];
            const std::uint32_t c = indices[i];
            if (a == b || b == c || a == c) continue;
            if ((i & 1u) == 0u) {
                triangles.insert(triangles.end(), {a, b, c});
            } else {
                triangles.insert(triangles.end(), {b, a, c});
            }
        }
        return triangles;
    }
    if (mode == TINYGLTF_MODE_TRIANGLE_FAN) {
        if (indices.size() >= 3) triangles.reserve((indices.size() - 2) * 3);
        for (std::size_t i = 1; i + 1 < indices.size(); ++i) {
            const auto a = indices[0];
            const auto b = indices[i];
            const auto c = indices[i + 1];
            if (a == b || b == c || a == c) continue;
            triangles.insert(triangles.end(), {a, b, c});
        }
        return triangles;
    }

    Fail("pet loader supports triangle, triangle-strip, and triangle-fan primitives only");
}

void GenerateNormals(std::vector<PetVertex>& vertices,
                     const std::vector<std::uint32_t>& indices) {
    for (auto& vertex : vertices) vertex.normal = glm::vec3(0.0f);

    for (std::size_t i = 0; i + 2 < indices.size(); i += 3) {
        const auto ia = indices[i];
        const auto ib = indices[i + 1];
        const auto ic = indices[i + 2];
        const glm::vec3 edge1 = vertices[ib].position - vertices[ia].position;
        const glm::vec3 edge2 = vertices[ic].position - vertices[ia].position;
        const glm::vec3 faceNormal = glm::cross(edge1, edge2);
        if (glm::length2(faceNormal) > kNormalEpsilon) {
            vertices[ia].normal += faceNormal;
            vertices[ib].normal += faceNormal;
            vertices[ic].normal += faceNormal;
        }
    }

    for (auto& vertex : vertices) {
        const float lengthSquared = glm::length2(vertex.normal);
        vertex.normal = lengthSquared > kNormalEpsilon
            ? vertex.normal * glm::inversesqrt(lengthSquared)
            : glm::vec3(0.0f, 1.0f, 0.0f);
    }
}

PetGpuPrimitive UploadPrimitive(const std::vector<PetVertex>& vertices,
                                const std::vector<std::uint32_t>& indices,
                                int materialIndex) {
    if (vertices.empty() || indices.empty()) Fail("cannot upload an empty pet primitive");
    if (vertices.size() > static_cast<std::size_t>(std::numeric_limits<GLsizeiptr>::max()) / sizeof(PetVertex) ||
        indices.size() > static_cast<std::size_t>(std::numeric_limits<GLsizeiptr>::max()) / sizeof(std::uint32_t)) {
        Fail("pet primitive is too large for OpenGL buffer sizes");
    }
    if (indices.size() > static_cast<std::size_t>(std::numeric_limits<GLsizei>::max())) {
        Fail("pet primitive index count exceeds GLsizei");
    }

    PetGpuPrimitive gpu;
    gpu.indexCount = static_cast<std::uint32_t>(indices.size());
    gpu.materialIndex = materialIndex;

    glCreateVertexArrays(1, &gpu.vao);
    glCreateBuffers(1, &gpu.vbo);
    glCreateBuffers(1, &gpu.ebo);
    if (gpu.vao == 0 || gpu.vbo == 0 || gpu.ebo == 0) {
        Fail("OpenGL failed to allocate pet mesh objects");
    }

    glNamedBufferData(gpu.vbo,
                      static_cast<GLsizeiptr>(vertices.size() * sizeof(PetVertex)),
                      vertices.data(),
                      GL_STATIC_DRAW);
    glNamedBufferData(gpu.ebo,
                      static_cast<GLsizeiptr>(indices.size() * sizeof(std::uint32_t)),
                      indices.data(),
                      GL_STATIC_DRAW);

    glVertexArrayVertexBuffer(gpu.vao, 0, gpu.vbo, 0, static_cast<GLsizei>(sizeof(PetVertex)));
    glVertexArrayElementBuffer(gpu.vao, gpu.ebo);

    glEnableVertexArrayAttrib(gpu.vao, 0);
    glVertexArrayAttribFormat(gpu.vao, 0, 3, GL_FLOAT, GL_FALSE,
                              static_cast<GLuint>(offsetof(PetVertex, position)));
    glVertexArrayAttribBinding(gpu.vao, 0, 0);

    glEnableVertexArrayAttrib(gpu.vao, 1);
    glVertexArrayAttribFormat(gpu.vao, 1, 3, GL_FLOAT, GL_FALSE,
                              static_cast<GLuint>(offsetof(PetVertex, normal)));
    glVertexArrayAttribBinding(gpu.vao, 1, 0);

    glEnableVertexArrayAttrib(gpu.vao, 2);
    glVertexArrayAttribFormat(gpu.vao, 2, 2, GL_FLOAT, GL_FALSE,
                              static_cast<GLuint>(offsetof(PetVertex, texCoord)));
    glVertexArrayAttribBinding(gpu.vao, 2, 0);

    glEnableVertexArrayAttrib(gpu.vao, 3);
    glVertexArrayAttribIFormat(gpu.vao, 3, 4, GL_UNSIGNED_INT,
                               static_cast<GLuint>(offsetof(PetVertex, joints)));
    glVertexArrayAttribBinding(gpu.vao, 3, 0);

    glEnableVertexArrayAttrib(gpu.vao, 4);
    glVertexArrayAttribFormat(gpu.vao, 4, 4, GL_FLOAT, GL_FALSE,
                              static_cast<GLuint>(offsetof(PetVertex, weights)));
    glVertexArrayAttribBinding(gpu.vao, 4, 0);

    return gpu;
}

GLenum ToGLWrap(int wrap) {
    switch (wrap) {
        case TINYGLTF_TEXTURE_WRAP_CLAMP_TO_EDGE: return GL_CLAMP_TO_EDGE;
        case TINYGLTF_TEXTURE_WRAP_MIRRORED_REPEAT: return GL_MIRRORED_REPEAT;
        case TINYGLTF_TEXTURE_WRAP_REPEAT:
        default: return GL_REPEAT;
    }
}

GLenum ToGLMinFilter(int filter) {
    switch (filter) {
        case TINYGLTF_TEXTURE_FILTER_NEAREST: return GL_NEAREST;
        case TINYGLTF_TEXTURE_FILTER_LINEAR: return GL_LINEAR;
        case TINYGLTF_TEXTURE_FILTER_NEAREST_MIPMAP_NEAREST: return GL_NEAREST_MIPMAP_NEAREST;
        case TINYGLTF_TEXTURE_FILTER_LINEAR_MIPMAP_NEAREST: return GL_LINEAR_MIPMAP_NEAREST;
        case TINYGLTF_TEXTURE_FILTER_NEAREST_MIPMAP_LINEAR: return GL_NEAREST_MIPMAP_LINEAR;
        case TINYGLTF_TEXTURE_FILTER_LINEAR_MIPMAP_LINEAR:
        default: return GL_LINEAR_MIPMAP_LINEAR;
    }
}

GLenum ToGLMagFilter(int filter) {
    return filter == TINYGLTF_TEXTURE_FILTER_NEAREST ? GL_NEAREST : GL_LINEAR;
}

bool UsesMipmaps(int filter) {
    return filter == -1 ||
           filter == TINYGLTF_TEXTURE_FILTER_NEAREST_MIPMAP_NEAREST ||
           filter == TINYGLTF_TEXTURE_FILTER_LINEAR_MIPMAP_NEAREST ||
           filter == TINYGLTF_TEXTURE_FILTER_NEAREST_MIPMAP_LINEAR ||
           filter == TINYGLTF_TEXTURE_FILTER_LINEAR_MIPMAP_LINEAR;
}

PetTexture UploadBaseColorTexture(const tinygltf::Model& source, int textureIndex) {
    if (textureIndex < 0 || static_cast<std::size_t>(textureIndex) >= source.textures.size()) {
        Fail("material references an invalid base-color texture");
    }
    const tinygltf::Texture& texture = source.textures[static_cast<std::size_t>(textureIndex)];
    if (texture.source < 0 || static_cast<std::size_t>(texture.source) >= source.images.size()) {
        Fail("base-color texture references an invalid image");
    }
    const tinygltf::Image& image = source.images[static_cast<std::size_t>(texture.source)];
    if (image.width <= 0 || image.height <= 0 || image.component < 1 || image.component > 4) {
        Fail("base-color image has invalid dimensions or channel count");
    }
    GLint maxTextureSize = 0;
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxTextureSize);
    if (maxTextureSize <= 0 || image.width > maxTextureSize || image.height > maxTextureSize) {
        Fail("base-color image exceeds GL_MAX_TEXTURE_SIZE");
    }
    if (image.bits != 8 || image.pixel_type != TINYGLTF_COMPONENT_TYPE_UNSIGNED_BYTE) {
        Fail("pet loader currently expects 8-bit decoded base-color images");
    }

    const std::size_t width = static_cast<std::size_t>(image.width);
    const std::size_t height = static_cast<std::size_t>(image.height);
    const std::size_t channels = static_cast<std::size_t>(image.component);
    if (width > std::numeric_limits<std::size_t>::max() / height ||
        width * height > std::numeric_limits<std::size_t>::max() / channels) {
        Fail("base-color image dimensions overflow");
    }
    const std::size_t sourceBytes = width * height * channels;
    if (image.image.size() < sourceBytes) {
        Fail("decoded base-color image data is truncated");
    }
    if (width * height > std::numeric_limits<std::size_t>::max() / 4) {
        Fail("base-color image is too large");
    }
    const std::size_t rgbaBytes = width * height * 4;
    if (rgbaBytes > kMaxTextureUploadBytes) {
        Fail("base-color image exceeds the 64 MiB texture upload limit");
    }

    // Avoid a second full-image allocation for the common RGBA8 case.
    std::vector<std::uint8_t> rgba;
    const std::uint8_t* texturePixels = image.image.data();
    if (channels != 4) {
        rgba.resize(rgbaBytes);
        for (std::size_t pixel = 0; pixel < width * height; ++pixel) {
            const std::uint8_t* src = image.image.data() + pixel * channels;
            std::uint8_t* dst = rgba.data() + pixel * 4;
            switch (channels) {
                case 1:
                    dst[0] = dst[1] = dst[2] = src[0];
                    dst[3] = 255;
                    break;
                case 2: // glTF decoded gray + alpha.
                    dst[0] = dst[1] = dst[2] = src[0];
                    dst[3] = src[1];
                    break;
                case 3:
                    dst[0] = src[0]; dst[1] = src[1]; dst[2] = src[2]; dst[3] = 255;
                    break;
            }
        }
        texturePixels = rgba.data();
    }

    int minFilter = -1;
    int magFilter = -1;
    int wrapS = TINYGLTF_TEXTURE_WRAP_REPEAT;
    int wrapT = TINYGLTF_TEXTURE_WRAP_REPEAT;
    if (texture.sampler >= 0) {
        if (static_cast<std::size_t>(texture.sampler) >= source.samplers.size()) {
            Fail("texture references an invalid sampler");
        }
        const tinygltf::Sampler& sampler = source.samplers[static_cast<std::size_t>(texture.sampler)];
        minFilter = sampler.minFilter;
        magFilter = sampler.magFilter;
        wrapS = sampler.wrapS;
        wrapT = sampler.wrapT;
    }

    const bool validMinFilter = minFilter == -1 ||
        minFilter == TINYGLTF_TEXTURE_FILTER_NEAREST ||
        minFilter == TINYGLTF_TEXTURE_FILTER_LINEAR ||
        minFilter == TINYGLTF_TEXTURE_FILTER_NEAREST_MIPMAP_NEAREST ||
        minFilter == TINYGLTF_TEXTURE_FILTER_LINEAR_MIPMAP_NEAREST ||
        minFilter == TINYGLTF_TEXTURE_FILTER_NEAREST_MIPMAP_LINEAR ||
        minFilter == TINYGLTF_TEXTURE_FILTER_LINEAR_MIPMAP_LINEAR;
    const bool validMagFilter = magFilter == -1 ||
        magFilter == TINYGLTF_TEXTURE_FILTER_NEAREST ||
        magFilter == TINYGLTF_TEXTURE_FILTER_LINEAR;
    const auto validWrap = [](int value) {
        return value == TINYGLTF_TEXTURE_WRAP_CLAMP_TO_EDGE ||
               value == TINYGLTF_TEXTURE_WRAP_MIRRORED_REPEAT ||
               value == TINYGLTF_TEXTURE_WRAP_REPEAT;
    };
    if (!validMinFilter || !validMagFilter || !validWrap(wrapS) || !validWrap(wrapT)) {
        Fail("texture sampler contains an invalid glTF filter or wrap mode");
    }

    const bool mipmapped = UsesMipmaps(minFilter);
    int levels = 1;
    if (mipmapped) {
        levels = 1 + static_cast<int>(std::floor(std::log2(static_cast<double>(std::max(image.width, image.height)))));
    }

    PetTexture result;
    result.width = image.width;
    result.height = image.height;
    glCreateTextures(GL_TEXTURE_2D, 1, &result.id);
    if (result.id == 0) Fail("OpenGL failed to allocate pet texture");

    glTextureStorage2D(result.id, levels, GL_SRGB8_ALPHA8, image.width, image.height);
    // Pixel-unpack state is global OpenGL state. Do not inherit a PBO or row
    // layout configured by another renderer subsystem.
    GLint oldUnpackAlignment = 4;
    GLint oldUnpackRowLength = 0;
    GLint oldUnpackSkipPixels = 0;
    GLint oldUnpackSkipRows = 0;
    GLint oldPixelUnpackBuffer = 0;
    glGetIntegerv(GL_UNPACK_ALIGNMENT, &oldUnpackAlignment);
    glGetIntegerv(GL_UNPACK_ROW_LENGTH, &oldUnpackRowLength);
    glGetIntegerv(GL_UNPACK_SKIP_PIXELS, &oldUnpackSkipPixels);
    glGetIntegerv(GL_UNPACK_SKIP_ROWS, &oldUnpackSkipRows);
    glGetIntegerv(GL_PIXEL_UNPACK_BUFFER_BINDING, &oldPixelUnpackBuffer);
    glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    glPixelStorei(GL_UNPACK_SKIP_PIXELS, 0);
    glPixelStorei(GL_UNPACK_SKIP_ROWS, 0);
    glTextureSubImage2D(result.id, 0, 0, 0, image.width, image.height,
                        GL_RGBA, GL_UNSIGNED_BYTE, texturePixels);
    glPixelStorei(GL_UNPACK_ALIGNMENT, oldUnpackAlignment);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, oldUnpackRowLength);
    glPixelStorei(GL_UNPACK_SKIP_PIXELS, oldUnpackSkipPixels);
    glPixelStorei(GL_UNPACK_SKIP_ROWS, oldUnpackSkipRows);
    glBindBuffer(GL_PIXEL_UNPACK_BUFFER, static_cast<GLuint>(oldPixelUnpackBuffer));

    glTextureParameteri(result.id, GL_TEXTURE_MIN_FILTER, static_cast<GLint>(ToGLMinFilter(minFilter)));
    glTextureParameteri(result.id, GL_TEXTURE_MAG_FILTER, static_cast<GLint>(ToGLMagFilter(magFilter)));
    glTextureParameteri(result.id, GL_TEXTURE_WRAP_S, static_cast<GLint>(ToGLWrap(wrapS)));
    glTextureParameteri(result.id, GL_TEXTURE_WRAP_T, static_cast<GLint>(ToGLWrap(wrapT)));
    glTextureParameteri(result.id, GL_TEXTURE_BASE_LEVEL, 0);
    glTextureParameteri(result.id, GL_TEXTURE_MAX_LEVEL, levels - 1);
    if (mipmapped) glGenerateTextureMipmap(result.id);

    return result;
}

void LoadMaterialsAndTextures(const tinygltf::Model& source,
                              PetModel& result,
                              bool uploadTextures) {
    result.materials.reserve(source.materials.size());
    std::vector<bool> textureUsed(source.textures.size(), false);

    for (const tinygltf::Material& sourceMaterial : source.materials) {
        PetMaterial material;
        const auto& pbr = sourceMaterial.pbrMetallicRoughness;
        if (pbr.baseColorFactor.size() == 4) {
            material.baseColorFactor = glm::vec4(
                static_cast<float>(pbr.baseColorFactor[0]),
                static_cast<float>(pbr.baseColorFactor[1]),
                static_cast<float>(pbr.baseColorFactor[2]),
                static_cast<float>(pbr.baseColorFactor[3]));
            if (!IsFinite(material.baseColorFactor)) {
                Fail("material baseColorFactor contains a non-finite or out-of-range value");
            }
        }
        material.alphaCutoff = static_cast<float>(sourceMaterial.alphaCutoff);
        if (!std::isfinite(material.alphaCutoff)) Fail("material alphaCutoff is not finite");
        if (pbr.baseColorTexture.index >= 0) {
            if (pbr.baseColorTexture.extensions.find("KHR_texture_transform") !=
                pbr.baseColorTexture.extensions.end()) {
                Fail("KHR_texture_transform is not supported for pet base-color textures");
            }
            if (pbr.baseColorTexture.texCoord != 0) {
                Fail("pet loader currently supports TEXCOORD_0 for base-color textures");
            }
            material.baseColorTextureIndex = pbr.baseColorTexture.index;
            if (static_cast<std::size_t>(material.baseColorTextureIndex) >= textureUsed.size()) {
                Fail("material references an invalid texture index");
            }
            textureUsed[static_cast<std::size_t>(material.baseColorTextureIndex)] = true;
        }
        if (sourceMaterial.alphaMode == "MASK") material.alphaMode = PetAlphaMode::Mask;
        else if (sourceMaterial.alphaMode == "BLEND") material.alphaMode = PetAlphaMode::Blend;
        else if (sourceMaterial.alphaMode == "OPAQUE" || sourceMaterial.alphaMode.empty()) {
            material.alphaMode = PetAlphaMode::Opaque;
        } else {
            Fail("material has an unsupported alphaMode: " + sourceMaterial.alphaMode);
        }
        material.doubleSided = sourceMaterial.doubleSided;
        result.materials.push_back(material);
    }

    result.textures.resize(source.textures.size());
    if (!uploadTextures) return;

    for (std::size_t i = 0; i < textureUsed.size(); ++i) {
        if (textureUsed[i]) {
            result.textures[i] = UploadBaseColorTexture(source, static_cast<int>(i));
        }
    }
}

void LoadSkin(const tinygltf::Model& source,
              PetModel& result,
              const PetLoadOptions& options,
              std::vector<int>& skinnedMeshNodes) {
    int selectedSkin = -1;
    for (std::size_t i = 0; i < source.nodes.size(); ++i) {
        const tinygltf::Node& node = source.nodes[i];
        if (node.mesh < 0 || node.skin < 0) continue;
        if (static_cast<std::size_t>(node.mesh) >= source.meshes.size() ||
            static_cast<std::size_t>(node.skin) >= source.skins.size()) {
            Fail("skinned mesh node references an invalid mesh or skin");
        }
        if (selectedSkin == -1) selectedSkin = node.skin;
        if (node.skin != selectedSkin) {
            Fail("this pet loader version supports one skin palette per PetModel");
        }
        skinnedMeshNodes.push_back(static_cast<int>(i));
    }

    if (selectedSkin < 0 || skinnedMeshNodes.empty()) {
        Fail("GLB contains no node that references both a mesh and a skin");
    }
    result.skinIndex = selectedSkin;

    const tinygltf::Skin& skin = source.skins[static_cast<std::size_t>(selectedSkin)];
    if (skin.joints.empty()) Fail("skin contains no joints");
    if (skin.joints.size() > options.maxJoints) {
        Fail("skin has " + std::to_string(skin.joints.size()) +
             " joints; configured maximum is " + std::to_string(options.maxJoints));
    }

    std::vector<glm::mat4> inverseBindMatrices(skin.joints.size(), glm::mat4(1.0f));
    if (skin.inverseBindMatrices >= 0) {
        inverseBindMatrices = ReadMat4Accessor(source, skin.inverseBindMatrices);
        if (inverseBindMatrices.size() != skin.joints.size()) {
            Fail("inverseBindMatrices count does not match skin.joints count");
        }
    }

    for (const glm::mat4& matrix : inverseBindMatrices) {
        if (!IsFinite(matrix)) Fail("inverseBindMatrices contains a non-finite or out-of-range value");
    }

    result.joints.reserve(skin.joints.size());
    for (std::size_t jointIndex = 0; jointIndex < skin.joints.size(); ++jointIndex) {
        const int nodeIndex = skin.joints[jointIndex];
        if (nodeIndex < 0 || static_cast<std::size_t>(nodeIndex) >= result.nodes.size()) {
            Fail("skin references an invalid joint node");
        }
        if (result.nodeToJoint.find(nodeIndex) != result.nodeToJoint.end()) {
            Fail("skin contains a duplicate joint node");
        }
        result.nodeToJoint.emplace(nodeIndex, static_cast<int>(jointIndex));
        result.nodes[static_cast<std::size_t>(nodeIndex)].jointIndex = static_cast<int>(jointIndex);

        Joint joint;
        joint.nodeIndex = nodeIndex;
        joint.inverseBindMatrix = inverseBindMatrices[jointIndex];
        joint.localBindTransform = result.nodes[static_cast<std::size_t>(nodeIndex)].bindLocalTransform;

        int ancestor = result.nodes[static_cast<std::size_t>(nodeIndex)].parentIndex;
        while (ancestor >= 0) {
            const auto parentIt = result.nodeToJoint.find(ancestor);
            if (parentIt != result.nodeToJoint.end()) {
                joint.parentIndex = parentIt->second;
                break;
            }
            ancestor = result.nodes[static_cast<std::size_t>(ancestor)].parentIndex;
        }
        result.joints.push_back(joint);
    }

    // Resolve parent joint indices after the full node-to-joint map is known.
    for (Joint& joint : result.joints) {
        int ancestor = result.nodes[static_cast<std::size_t>(joint.nodeIndex)].parentIndex;
        joint.parentIndex = -1;
        while (ancestor >= 0) {
            const auto it = result.nodeToJoint.find(ancestor);
            if (it != result.nodeToJoint.end()) {
                joint.parentIndex = it->second;
                break;
            }
            ancestor = result.nodes[static_cast<std::size_t>(ancestor)].parentIndex;
        }
    }
}

void LoadMeshInstances(const tinygltf::Model& source,
                       PetModel& result,
                       const std::vector<int>& skinnedMeshNodes,
                       bool generateMissingNormals) {
    result.meshInstances.reserve(skinnedMeshNodes.size());

    for (int nodeIndex : skinnedMeshNodes) {
        const tinygltf::Node& node = source.nodes[static_cast<std::size_t>(nodeIndex)];
        const tinygltf::Mesh& mesh = source.meshes[static_cast<std::size_t>(node.mesh)];
        PetMeshInstance instance;
        instance.nodeIndex = nodeIndex;
        instance.skinIndex = node.skin;
        instance.primitives.reserve(mesh.primitives.size());

        for (const tinygltf::Primitive& primitive : mesh.primitives) {
            if (!primitive.targets.empty()) {
                Fail("morph targets are not supported by this skeletal pet loader");
            }
            const int positionAccessor = FindAttribute(primitive, "POSITION");
            if (positionAccessor < 0) Fail("mesh primitive is missing POSITION");

            RequirePositionFormat(source, positionAccessor);
            const auto positions = ReadVec3Accessor(source, positionAccessor, "POSITION");
            if (positions.empty()) Fail("mesh primitive has no vertices");

            std::vector<glm::vec3> normals;
            const int normalAccessor = FindAttribute(primitive, "NORMAL");
            if (normalAccessor >= 0) {
                RequireNormalFormat(source, normalAccessor);
                normals = ReadVec3Accessor(source, normalAccessor, "NORMAL");
            }

            std::vector<glm::vec2> uvs;
            const int uvAccessor = FindAttribute(primitive, "TEXCOORD_0");
            if (uvAccessor >= 0) {
                RequireTexCoordFormat(source, uvAccessor);
                uvs = ReadVec2Accessor(source, uvAccessor, "TEXCOORD_0");
            }

            const int jointsAccessor = FindAttribute(primitive, "JOINTS_0");
            const int weightsAccessor = FindAttribute(primitive, "WEIGHTS_0");
            if (jointsAccessor < 0 || weightsAccessor < 0) {
                Fail("skinned mesh primitive must provide both JOINTS_0 and WEIGHTS_0");
            }
            if (FindAttribute(primitive, "JOINTS_1") >= 0 || FindAttribute(primitive, "WEIGHTS_1") >= 0) {
                Fail("mesh uses JOINTS_1 / WEIGHTS_1; this loader currently supports four influences per vertex");
            }

            const auto joints = ReadJointAccessor(source, jointsAccessor);
            const auto weights = ReadWeightAccessor(source, weightsAccessor);
            if (joints.size() != positions.size() || weights.size() != positions.size()) {
                Fail("position, joint, and weight accessor counts do not match");
            }
            if (!normals.empty() && normals.size() != positions.size()) {
                Fail("NORMAL accessor count does not match POSITION");
            }
            if (!uvs.empty() && uvs.size() != positions.size()) {
                Fail("TEXCOORD_0 accessor count does not match POSITION");
            }

            std::vector<std::uint32_t> indices;
            if (primitive.indices >= 0) {
                indices = ReadIndexAccessor(source, primitive.indices);
            } else {
                if (positions.size() > std::numeric_limits<std::uint32_t>::max()) {
                    Fail("mesh has too many vertices for 32-bit indices");
                }
                indices.resize(positions.size());
                for (std::size_t i = 0; i < indices.size(); ++i) {
                    indices[i] = static_cast<std::uint32_t>(i);
                }
            }
            const int mode = primitive.mode;
            indices = Triangulate(std::move(indices), mode);
            if (indices.empty()) Fail("mesh primitive contains no drawable triangles");
            for (std::uint32_t index : indices) {
                if (index >= positions.size()) Fail("mesh index references a vertex outside POSITION");
            }

            std::vector<PetVertex> vertices(positions.size());
            for (std::size_t i = 0; i < vertices.size(); ++i) {
                PetVertex& vertex = vertices[i];
                vertex.position = positions[i];
                if (!IsFinite(vertex.position)) Fail("POSITION contains a non-finite vertex");
                if (!normals.empty()) {
                    vertex.normal = normals[i];
                    const float normalLength2 = glm::length2(vertex.normal);
                    if (!IsFinite(vertex.normal) || normalLength2 < kNormalEpsilon) {
                        vertex.normal = glm::vec3(0.0f, 1.0f, 0.0f);
                    } else {
                        vertex.normal *= glm::inversesqrt(normalLength2);
                    }
                }
                if (!uvs.empty()) {
                    vertex.texCoord = uvs[i];
                    if (!std::isfinite(vertex.texCoord.x) || !std::isfinite(vertex.texCoord.y)) {
                        Fail("TEXCOORD_0 contains a value outside float range");
                    }
                }

                vertex.joints = joints[i];
                vertex.weights = weights[i];
                if (!IsFinite(vertex.weights)) Fail("WEIGHTS_0 contains a non-finite or out-of-range value");

                double weightSum = 0.0;
                for (int influence = 0; influence < 4; ++influence) {
                    float& weight = vertex.weights[influence];
                    if (weight < -1.0e-6f) Fail("WEIGHTS_0 contains a negative weight");
                    weight = std::max(0.0f, weight);
                    if (vertex.joints[influence] >= result.joints.size()) {
                        Fail("JOINTS_0 index exceeds the skin joint palette");
                    }
                    weightSum += static_cast<double>(weight);
                }
                if (weightSum <= kWeightEpsilon) {
                    vertex.joints = glm::uvec4(0u);
                    vertex.weights = glm::vec4(1.0f, 0.0f, 0.0f, 0.0f);
                } else {
                    vertex.weights = glm::vec4(
                        static_cast<float>(static_cast<double>(vertex.weights.x) / weightSum),
                        static_cast<float>(static_cast<double>(vertex.weights.y) / weightSum),
                        static_cast<float>(static_cast<double>(vertex.weights.z) / weightSum),
                        static_cast<float>(static_cast<double>(vertex.weights.w) / weightSum));
                }
            }

            if (normals.empty()) {
                if (!generateMissingNormals) {
                    Fail("mesh primitive has no NORMAL attribute and normal generation is disabled");
                }
                GenerateNormals(vertices, indices);
            }

            if (primitive.material >= 0 &&
                static_cast<std::size_t>(primitive.material) >= source.materials.size()) {
                Fail("mesh primitive references an invalid material");
            }

            instance.primitives.push_back(UploadPrimitive(vertices, indices, primitive.material));
        }

        if (instance.primitives.empty()) Fail("skinned mesh node contains no primitives");
        result.meshInstances.push_back(std::move(instance));
    }
}

AnimationInterpolation ParseInterpolation(const std::string& value) {
    if (value.empty() || value == "LINEAR") return AnimationInterpolation::Linear;
    if (value == "STEP") return AnimationInterpolation::Step;
    if (value == "CUBICSPLINE") return AnimationInterpolation::CubicSpline;
    Fail("unsupported animation interpolation mode: " + value);
}

void LoadAnimations(const tinygltf::Model& source, PetModel& result) {
    result.clips.reserve(source.animations.size());

    for (std::size_t animationIndex = 0; animationIndex < source.animations.size(); ++animationIndex) {
        const tinygltf::Animation& sourceAnimation = source.animations[animationIndex];
        AnimationClip clip;
        clip.name = sourceAnimation.name.empty()
            ? "Animation_" + std::to_string(animationIndex)
            : sourceAnimation.name;
        clip.samplers.reserve(sourceAnimation.samplers.size());
        clip.channels.reserve(sourceAnimation.channels.size());

        for (const tinygltf::AnimationSampler& sourceSampler : sourceAnimation.samplers) {
            RequireAccessorType(source, sourceSampler.input, TINYGLTF_TYPE_SCALAR, "animation input");
            const tinygltf::Accessor& inputAccessor = source.accessors[static_cast<std::size_t>(sourceSampler.input)];
            if (inputAccessor.componentType != TINYGLTF_COMPONENT_TYPE_FLOAT || inputAccessor.normalized) {
                Fail("animation input timestamps must use non-normalized FLOAT components");
            }
            const auto input = ReadAccessorDoubles(source, sourceSampler.input);
            if (input.empty()) Fail("animation sampler has no keyframes");
            AnimSampler sampler;
            sampler.interpolation = ParseInterpolation(sourceSampler.interpolation);
            sampler.times.reserve(input.size());
            for (double time : input) {
                if (time < 0.0 || time > std::numeric_limits<float>::max()) {
                    Fail("animation contains an invalid keyframe timestamp");
                }
                sampler.times.push_back(static_cast<float>(time));
            }
            for (std::size_t i = 1; i < sampler.times.size(); ++i) {
                if (!(sampler.times[i] > sampler.times[i - 1])) {
                    Fail("animation input timestamps must be strictly increasing");
                }
            }

            if (sourceSampler.output < 0 ||
                static_cast<std::size_t>(sourceSampler.output) >= source.accessors.size()) {
                Fail("animation sampler references an invalid output accessor");
            }
            const tinygltf::Accessor& outputAccessor =
                source.accessors[static_cast<std::size_t>(sourceSampler.output)];
            if (outputAccessor.componentType != TINYGLTF_COMPONENT_TYPE_FLOAT || outputAccessor.normalized) {
                Fail("animation outputs must use non-normalized FLOAT components");
            }
            const std::size_t componentCount = ComponentCount(outputAccessor.type);
            if (componentCount < 1 || componentCount > 4) {
                Fail("animation output must be SCALAR, VEC2, VEC3, or VEC4");
            }
            sampler.componentCount = static_cast<std::uint8_t>(componentCount);
            const auto output = ReadAccessorDoubles(source, sourceSampler.output);
            const std::size_t expectedValues = sampler.times.size() *
                (sampler.interpolation == AnimationInterpolation::CubicSpline ? 3u : 1u);
            if (outputAccessor.count != expectedValues) {
                Fail("animation sampler output count does not match input timestamps and interpolation mode");
            }
            sampler.values.reserve(expectedValues);
            for (std::size_t i = 0; i < output.size(); i += componentCount) {
                glm::vec4 value(0.0f);
                for (std::size_t c = 0; c < componentCount; ++c) {
                    const double component = output[i + c];
                    if (std::abs(component) > static_cast<double>(std::numeric_limits<float>::max())) {
                        Fail("animation output exceeds float range");
                    }
                    value[static_cast<glm::length_t>(c)] = static_cast<float>(component);
                }
                sampler.values.push_back(value);
            }
            if (!sampler.times.empty()) clip.duration = std::max(clip.duration, sampler.times.back());
            clip.samplers.push_back(std::move(sampler));
        }

        for (const tinygltf::AnimationChannel& sourceChannel : sourceAnimation.channels) {
            if (sourceChannel.target_node < 0 ||
                static_cast<std::size_t>(sourceChannel.target_node) >= result.nodes.size()) {
                // A target without a node is not useful for a pet TRS animator.
                continue;
            }
            if (sourceChannel.sampler < 0 ||
                static_cast<std::size_t>(sourceChannel.sampler) >= clip.samplers.size()) {
                Fail("animation channel references an invalid sampler");
            }

            AnimationPath path;
            std::size_t requiredComponents = 3;
            if (sourceChannel.target_path == "translation") {
                path = AnimationPath::Translation;
            } else if (sourceChannel.target_path == "rotation") {
                path = AnimationPath::Rotation;
                requiredComponents = 4;
            } else if (sourceChannel.target_path == "scale") {
                path = AnimationPath::Scale;
            } else {
                // Morph-weight animation is intentionally outside this loader's scope.
                continue;
            }

            const AnimSampler& sampler = clip.samplers[static_cast<std::size_t>(sourceChannel.sampler)];
            if (sampler.componentCount != requiredComponents) {
                Fail("animation channel output has the wrong vector size for its target path");
            }

            AnimChannel channel;
            channel.targetNodeIndex = sourceChannel.target_node;
            channel.path = path;
            channel.samplerIndex = sourceChannel.sampler;
            const auto jointIt = result.nodeToJoint.find(channel.targetNodeIndex);
            if (jointIt != result.nodeToJoint.end()) channel.targetJointIndex = jointIt->second;
            clip.channels.push_back(channel);
        }

        result.clips.push_back(std::move(clip));
    }
}

void ValidateRequiredExtensions(const tinygltf::Model& source) {
    // This loader implements the glTF 2.0 core subset only. Fail closed instead
    // of silently rendering a required extension incorrectly.
    for (const std::string& extension : source.extensionsRequired) {
        Fail("GLB requires unsupported extension " + extension);
    }
}

} // namespace

PetGpuPrimitive::~PetGpuPrimitive() { Reset(); }

PetGpuPrimitive::PetGpuPrimitive(PetGpuPrimitive&& other) noexcept
    : vao(std::exchange(other.vao, 0)),
      vbo(std::exchange(other.vbo, 0)),
      ebo(std::exchange(other.ebo, 0)),
      indexCount(std::exchange(other.indexCount, 0)),
      materialIndex(std::exchange(other.materialIndex, -1)) {}

PetGpuPrimitive& PetGpuPrimitive::operator=(PetGpuPrimitive&& other) noexcept {
    if (this != &other) {
        Reset();
        vao = std::exchange(other.vao, 0);
        vbo = std::exchange(other.vbo, 0);
        ebo = std::exchange(other.ebo, 0);
        indexCount = std::exchange(other.indexCount, 0);
        materialIndex = std::exchange(other.materialIndex, -1);
    }
    return *this;
}

void PetGpuPrimitive::Reset() noexcept {
    if (ebo) glDeleteBuffers(1, &ebo);
    if (vbo) glDeleteBuffers(1, &vbo);
    if (vao) glDeleteVertexArrays(1, &vao);
    vao = vbo = ebo = 0;
    indexCount = 0;
    materialIndex = -1;
}

PetTexture::~PetTexture() { Reset(); }

PetTexture::PetTexture(PetTexture&& other) noexcept
    : id(std::exchange(other.id, 0)),
      width(std::exchange(other.width, 0)),
      height(std::exchange(other.height, 0)) {}

PetTexture& PetTexture::operator=(PetTexture&& other) noexcept {
    if (this != &other) {
        Reset();
        id = std::exchange(other.id, 0);
        width = std::exchange(other.width, 0);
        height = std::exchange(other.height, 0);
    }
    return *this;
}

void PetTexture::Reset() noexcept {
    if (id) glDeleteTextures(1, &id);
    id = 0;
    width = height = 0;
}

PetModel LoadPetModel(const std::filesystem::path& glbPath,
                      const PetLoadOptions& options) {
    if (glbPath.empty()) Fail("GLB path is empty");
    if (options.maxFileBytes == 0) Fail("maxFileBytes must be greater than zero");
    if (options.maxJoints == 0) Fail("maxJoints must be greater than zero");

    std::uint64_t fileSize = 0;
    try {
        if (!std::filesystem::exists(glbPath)) {
            Fail(WithPath(glbPath, "file does not exist"));
        }
        if (!std::filesystem::is_regular_file(glbPath)) {
            Fail(WithPath(glbPath, "path is not a regular file"));
        }
        fileSize = std::filesystem::file_size(glbPath);
    } catch (const PetLoadError&) {
        throw;
    } catch (const std::filesystem::filesystem_error& error) {
        Fail(WithPath(glbPath, std::string("filesystem error: ") + error.what()));
    }
    if (fileSize == 0) Fail(WithPath(glbPath, "file is empty"));
    if (fileSize > options.maxFileBytes) {
        Fail(WithPath(glbPath, "file exceeds configured size limit"));
    }

    tinygltf::Model source;
    tinygltf::TinyGLTF importer;
    std::string error;
    std::string warning;
    if (!importer.LoadBinaryFromFile(&source, &error, &warning, glbPath.string())) {
        std::ostringstream message;
        message << glbPath.string() << ": TinyGLTF failed to load GLB";
        if (!error.empty()) message << "\nError: " << error;
        if (!warning.empty()) message << "\nWarning: " << warning;
        Fail(message.str());
    }

    if (!warning.empty()) {
        // Replace with Xell's logger when integrating.
        // Warnings are non-fatal, but should not be silently discarded.
        std::clog << "[PetLoader] " << glbPath.string() << ": " << warning << '\n';
    }

    ValidateRequiredExtensions(source);

    PetModel result;
    result.sourcePath = glbPath.string();

    BuildNodeHierarchy(source, result);

    std::vector<int> skinnedMeshNodes;
    LoadSkin(source, result, options, skinnedMeshNodes);

    LoadMaterialsAndTextures(source, result, options.uploadBaseColorTextures);
    LoadMeshInstances(source, result, skinnedMeshNodes, options.generateMissingNormals);
    LoadAnimations(source, result);

    if (result.meshInstances.empty()) Fail("GLB produced no skinned mesh instances");
    return result;
}

} // namespace xell::pets
