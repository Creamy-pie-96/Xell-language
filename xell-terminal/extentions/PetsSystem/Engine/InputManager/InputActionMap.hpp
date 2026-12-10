#pragma once
#include <string>
#include <vector>
#include <memory>
#include <unordered_map>
#include <iostream>
#include <cmath>

#include "InputManager.hpp"
#include "InputTypes.hpp"

namespace HuntEngine {

// Raw source enum describing where a scalar comes from
enum class RawSourceType {
    Key,
    MouseKey,
    JoyPadButton,
    JoyPadAxis,
    MouseDeltaX,
    MouseDeltaY,
    MouseScrollX,
    MouseScrollY
};

struct RawSource {
    RawSourceType type;
    union {
        Key key;
        MouseKey mouseKey;
        JoyPadButton joyButton;
        JoyPadAxis joyAxis;
    };

    RawSource(Key k) : type(RawSourceType::Key), key(k) {}
    RawSource(MouseKey m) : type(RawSourceType::MouseKey), mouseKey(m) {}
    RawSource(JoyPadButton j) : type(RawSourceType::JoyPadButton), joyButton(j) {}
    RawSource(JoyPadAxis a) : type(RawSourceType::JoyPadAxis), joyAxis(a) {}
    RawSource(RawSourceType t) : type(t) {}
};

struct ActionBinding {
    RawSource source;
    std::vector<std::shared_ptr<IModifier>> modifiers;

    ActionBinding(RawSource s) : source(s) {}
    
    template<typename T, typename... Args>
    ActionBinding& AddModifier(Args&&... args) {
        modifiers.push_back(std::make_shared<T>(std::forward<Args>(args)...));
        return *this;
    }
};

struct ActionDefinition {
    ValueType type;
    float pressThreshold = 0.5f;
    bool clampOrNormalize = true;

    ActionDefinition() : type(ValueType::Bool) {}
    ActionDefinition(ValueType t, float threshold = 0.5f, bool clamp = true) : type(t), pressThreshold(threshold), clampOrNormalize(clamp) {}
};

class InputActionMap
{
public:
    explicit InputActionMap(InputManager& inputManager) : m_InputManager(inputManager) {}

    // Define the type of action (and threshold for bools)
    void DefineAction(const std::string& action, ValueType type, float threshold = 0.5f, bool clampOrNormalize = true) {
        m_Actions[action] = ActionDefinition(type, threshold, clampOrNormalize);
    }

    // Add a binding to an action
    ActionBinding& BindAction(const std::string& action, RawSource source) {
        if (m_Actions.find(action) == m_Actions.end()) {
            // Default to boolean if undefined
            DefineAction(action, ValueType::Bool);
        }
        m_Bindings[action].push_back(ActionBinding(source));
        return m_Bindings[action].back();
    }

    InputManager& GetInputManager() const { return m_InputManager; }

    InputValue GetValue(const std::string& action) const {
        auto actionIt = m_Actions.find(action);
        if (actionIt == m_Actions.end()) {
            return InputValue(false);
        }

        const ActionDefinition& def = actionIt->second;
        InputValue accumulated;
        
        switch (def.type) {
            case ValueType::Bool: accumulated = InputValue(false); break;
            case ValueType::Float: accumulated = InputValue(0.0f); break;
            case ValueType::Vec2: accumulated = InputValue(glm::vec2(0.0f)); break;
            case ValueType::Vec3: accumulated = InputValue(glm::vec3(0.0f)); break;
        }

        auto bindingsIt = m_Bindings.find(action);
        if (bindingsIt != m_Bindings.end()) {
            for (const auto& binding : bindingsIt->second) {
                float rawValue = 0.0f;
                switch (binding.source.type) {
                    case RawSourceType::Key:
                        rawValue = m_InputManager.IsKeyHeld(binding.source.key) ? 1.0f : 0.0f;
                        break;
                    case RawSourceType::MouseKey:
                        rawValue = m_InputManager.IsMouseHeld(binding.source.mouseKey) ? 1.0f : 0.0f;
                        break;
                    case RawSourceType::JoyPadButton:
                        rawValue = m_InputManager.IsJoyPadButtonHeld(binding.source.joyButton) ? 1.0f : 0.0f;
                        break;
                    case RawSourceType::JoyPadAxis:
                        rawValue = m_InputManager.GetJoyPadAxis(binding.source.joyAxis);
                        break;
                    case RawSourceType::MouseDeltaX:
                        rawValue = static_cast<float>(m_InputManager.GetMouseDelta().x);
                        break;
                    case RawSourceType::MouseDeltaY:
                        rawValue = static_cast<float>(m_InputManager.GetMouseDelta().y);
                        break;
                    case RawSourceType::MouseScrollX:
                        rawValue = static_cast<float>(m_InputManager.GetScrollDelta().x);
                        break;
                    case RawSourceType::MouseScrollY:
                        rawValue = static_cast<float>(m_InputManager.GetScrollDelta().y);
                        break;
                }

                InputValue modified(rawValue);
                for (const auto& modifier : binding.modifiers) {
                    modified = modifier->Apply(modified);
                }
                
                accumulated.Accumulate(modified, def.pressThreshold);
            }
        }

        // Clamp or normalize
        if (def.clampOrNormalize) {
            if (def.type == ValueType::Float) {
                float v = std::get<float>(accumulated.value);
                accumulated.value = glm::clamp(v, -1.0f, 1.0f);
            } else if (def.type == ValueType::Vec2) {
                glm::vec2 v = std::get<glm::vec2>(accumulated.value);
                if (glm::length(v) > 1.0f) accumulated.value = glm::normalize(v);
            } else if (def.type == ValueType::Vec3) {
                glm::vec3 v = std::get<glm::vec3>(accumulated.value);
                if (glm::length(v) > 1.0f) accumulated.value = glm::normalize(v);
            }
        }

        return accumulated;
    }

    void Update() {
        for (const auto& [actionName, def] : m_Actions) {
            auto& state = m_ActionStates[actionName];
            state.previous = state.current;
            state.current = IsActionHeld(actionName);
        }
    }

    // Helper wrappers
    bool IsActionHeld(const std::string& action) const {
        auto val = GetValue(action);
        if (std::holds_alternative<bool>(val.value)) return std::get<bool>(val.value);
        auto actionIt = m_Actions.find(action);
        float threshold = actionIt != m_Actions.end() ? actionIt->second.pressThreshold : 0.5f;
        return val.GetMagnitude() >= threshold;
    }
    
    bool IsActionPressed(const std::string& action) const {
        auto it = m_ActionStates.find(action);
        if (it != m_ActionStates.end()) return it->second.current && !it->second.previous;
        return false;
    }

    bool IsActionReleased(const std::string& action) const {
        auto it = m_ActionStates.find(action);
        if (it != m_ActionStates.end()) return !it->second.current && it->second.previous;
        return false;
    }

    // Getting analog vectors
    float GetAxisValue(const std::string& action) const {
        auto val = GetValue(action);
        if (std::holds_alternative<float>(val.value)) return std::get<float>(val.value);
        return val.GetMagnitude();
    }
    
    glm::vec2 GetAxis2DValue(const std::string& action) const {
        auto val = GetValue(action);
        if (std::holds_alternative<glm::vec2>(val.value)) return std::get<glm::vec2>(val.value);
        if (std::holds_alternative<float>(val.value)) return glm::vec2(std::get<float>(val.value), 0.0f);
        return glm::vec2(0.0f);
    }
    
    glm::vec3 GetAxis3DValue(const std::string& action) const {
        auto val = GetValue(action);
        if (std::holds_alternative<glm::vec3>(val.value)) return std::get<glm::vec3>(val.value);
        if (std::holds_alternative<glm::vec2>(val.value)) {
            glm::vec2 v = std::get<glm::vec2>(val.value);
            return glm::vec3(v.x, v.y, 0.0f);
        }
        if (std::holds_alternative<float>(val.value)) return glm::vec3(std::get<float>(val.value), 0.0f, 0.0f);
        return glm::vec3(0.0f);
    }

private:
    struct ActionState {
        bool previous = false;
        bool current = false;
    };

    InputManager& m_InputManager;
    std::unordered_map<std::string, ActionDefinition> m_Actions;
    std::unordered_map<std::string, std::vector<ActionBinding>> m_Bindings;
    std::unordered_map<std::string, ActionState> m_ActionStates;
};

} // namespace HuntEngine
