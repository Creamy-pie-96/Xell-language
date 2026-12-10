#pragma once

#include <variant>
#include <memory>
#include <cmath>
#include <glm/glm.hpp>

namespace HuntEngine {

enum class ValueType {
    Bool,
    Float,
    Vec2,
    Vec3
};

struct InputValue {
    std::variant<bool, float, glm::vec2, glm::vec3> value = false;

    InputValue() = default;
    InputValue(bool v) : value(v) {}
    InputValue(float v) : value(v) {}
    InputValue(glm::vec2 v) : value(v) {}
    InputValue(glm::vec3 v) : value(v) {}

    ValueType GetType() const {
        if (std::holds_alternative<bool>(value)) return ValueType::Bool;
        if (std::holds_alternative<float>(value)) return ValueType::Float;
        if (std::holds_alternative<glm::vec2>(value)) return ValueType::Vec2;
        if (std::holds_alternative<glm::vec3>(value)) return ValueType::Vec3;
        return ValueType::Bool;
    }

    float GetMagnitude() const {
        if (std::holds_alternative<bool>(value)) return std::get<bool>(value) ? 1.0f : 0.0f;
        if (std::holds_alternative<float>(value)) return std::abs(std::get<float>(value));
        if (std::holds_alternative<glm::vec2>(value)) return glm::length(std::get<glm::vec2>(value));
        if (std::holds_alternative<glm::vec3>(value)) return glm::length(std::get<glm::vec3>(value));
        return 0.0f;
    }

    // Accumulates another value into this one, matching the type of THIS value.
    void Accumulate(const InputValue& other, float boolThreshold = 0.5f) {
        if (std::holds_alternative<bool>(value)) {
            value = std::get<bool>(value) || other.GetMagnitude() > boolThreshold; // simple boolean OR
        } else if (std::holds_alternative<float>(value)) {
            float v = std::get<float>(value);
            if (std::holds_alternative<float>(other.value)) v += std::get<float>(other.value);
            else if (std::holds_alternative<bool>(other.value)) v += std::get<bool>(other.value) ? 1.0f : 0.0f;
            value = v;
        } else if (std::holds_alternative<glm::vec2>(value)) {
            glm::vec2 v = std::get<glm::vec2>(value);
            if (std::holds_alternative<glm::vec2>(other.value)) v += std::get<glm::vec2>(other.value);
            else if (std::holds_alternative<float>(other.value)) v.x += std::get<float>(other.value);
            value = v;
        } else if (std::holds_alternative<glm::vec3>(value)) {
            glm::vec3 v = std::get<glm::vec3>(value);
            if (std::holds_alternative<glm::vec3>(other.value)) v += std::get<glm::vec3>(other.value);
            else if (std::holds_alternative<glm::vec2>(other.value)) {
                glm::vec2 o = std::get<glm::vec2>(other.value);
                v.x += o.x; v.y += o.y;
            } else if (std::holds_alternative<float>(other.value)) {
                v.x += std::get<float>(other.value);
            }
            value = v;
        }
    }
};

class IModifier {
public:
    virtual ~IModifier() = default;
    virtual InputValue Apply(const InputValue& input) const = 0;
};

class NegateModifier : public IModifier {
public:
    bool x = true, y = true, z = true;
    NegateModifier(bool nx = true, bool ny = true, bool nz = true) : x(nx), y(ny), z(nz) {}

    InputValue Apply(const InputValue& input) const override {
        if (std::holds_alternative<float>(input.value)) {
            return x ? -std::get<float>(input.value) : std::get<float>(input.value);
        } else if (std::holds_alternative<glm::vec2>(input.value)) {
            glm::vec2 v = std::get<glm::vec2>(input.value);
            if (x) v.x = -v.x;
            if (y) v.y = -v.y;
            return v;
        } else if (std::holds_alternative<glm::vec3>(input.value)) {
            glm::vec3 v = std::get<glm::vec3>(input.value);
            if (x) v.x = -v.x;
            if (y) v.y = -v.y;
            if (z) v.z = -v.z;
            return v;
        }
        return input;
    }
};

class DeadzoneModifier : public IModifier {
public:
    float deadzone;
    DeadzoneModifier(float deadzone = 0.15f) : deadzone(deadzone) {}

    InputValue Apply(const InputValue& input) const override {
        if (std::holds_alternative<float>(input.value)) {
            float v = std::get<float>(input.value);
            return std::abs(v) < deadzone ? 0.0f : v;
        } else if (std::holds_alternative<glm::vec2>(input.value)) {
            glm::vec2 v = std::get<glm::vec2>(input.value);
            return glm::length(v) < deadzone ? glm::vec2(0.0f) : v;
        } else if (std::holds_alternative<glm::vec3>(input.value)) {
            glm::vec3 v = std::get<glm::vec3>(input.value);
            return glm::length(v) < deadzone ? glm::vec3(0.0f) : v;
        }
        return input;
    }
};

class SwizzleModifier : public IModifier {
public:
    enum Axis { None, X, Y, Z };
    Axis order[3];

    SwizzleModifier(Axis oX, Axis oY = None, Axis oZ = None) {
        order[0] = oX; order[1] = oY; order[2] = oZ;
    }

    InputValue Apply(const InputValue& input) const override {
        float inVals[3] = {0, 0, 0};
        
        if (std::holds_alternative<float>(input.value)) {
            inVals[0] = std::get<float>(input.value);
        } else if (std::holds_alternative<glm::vec2>(input.value)) {
            glm::vec2 v = std::get<glm::vec2>(input.value);
            inVals[0] = v.x; inVals[1] = v.y;
        } else if (std::holds_alternative<glm::vec3>(input.value)) {
            glm::vec3 v = std::get<glm::vec3>(input.value);
            inVals[0] = v.x; inVals[1] = v.y; inVals[2] = v.z;
        } else {
            return input;
        }

        auto getAxisVal = [&](Axis a) {
            switch(a) {
                case X: return inVals[0];
                case Y: return inVals[1];
                case Z: return inVals[2];
                default: return 0.0f;
            }
        };

        if (order[2] != None) {
            return glm::vec3(getAxisVal(order[0]), getAxisVal(order[1]), getAxisVal(order[2]));
        } else if (order[1] != None) {
            return glm::vec2(getAxisVal(order[0]), getAxisVal(order[1]));
        } else {
            return getAxisVal(order[0]);
        }
    }
};

} // namespace HuntEngine
