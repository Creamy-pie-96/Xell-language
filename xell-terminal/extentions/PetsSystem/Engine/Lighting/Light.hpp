#pragma once
#include <glm/glm.hpp>
#include <memory>

namespace HuntEngine {

enum class LightType {
    Directional,
    Point,
    Spot
};

struct Light {
    LightType Type;
    
    // Colors
    glm::vec3 Ambient;
    glm::vec3 Diffuse;
    glm::vec3 Specular;

    // Point & Spot (Attenuation)
    float Constant;
    float Linear;
    float Quadratic;

    // Spot specific (Angles in degrees)
    float CutOff;
    float OuterCutOff;
    
    Light(LightType type = LightType::Directional)
        : Type(type),
          Ambient(0.1f), Diffuse(0.8f), Specular(1.0f),
          Constant(1.0f), Linear(0.09f), Quadratic(0.032f),
          CutOff(12.5f), OuterCutOff(15.0f)
    {
    }

    static std::shared_ptr<Light> CreateDirectional(const glm::vec3& ambient = glm::vec3(0.1f), const glm::vec3& diffuse = glm::vec3(0.8f), const glm::vec3& specular = glm::vec3(1.0f)) {
        auto light = std::make_shared<Light>(LightType::Directional);
        light->Ambient = ambient;
        light->Diffuse = diffuse;
        light->Specular = specular;
        return light;
    }

    static std::shared_ptr<Light> CreatePoint(float constant = 1.0f, float linear = 0.09f, float quadratic = 0.032f, const glm::vec3& ambient = glm::vec3(0.05f), const glm::vec3& diffuse = glm::vec3(0.8f), const glm::vec3& specular = glm::vec3(1.0f)) {
        auto light = std::make_shared<Light>(LightType::Point);
        light->Constant = constant;
        light->Linear = linear;
        light->Quadratic = quadratic;
        light->Ambient = ambient;
        light->Diffuse = diffuse;
        light->Specular = specular;
        return light;
    }

    static std::shared_ptr<Light> CreateSpot(float cutOff = 12.5f, float outerCutOff = 15.0f, float constant = 1.0f, float linear = 0.09f, float quadratic = 0.032f, const glm::vec3& ambient = glm::vec3(0.0f), const glm::vec3& diffuse = glm::vec3(1.0f), const glm::vec3& specular = glm::vec3(1.0f)) {
        auto light = std::make_shared<Light>(LightType::Spot);
        light->CutOff = cutOff;
        light->OuterCutOff = outerCutOff;
        light->Constant = constant;
        light->Linear = linear;
        light->Quadratic = quadratic;
        light->Ambient = ambient;
        light->Diffuse = diffuse;
        light->Specular = specular;
        return light;
    }
};

} // namespace HuntEngine
