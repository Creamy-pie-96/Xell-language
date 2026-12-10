#include "Environment/WaterSystem.hpp"
#include "Object/WaterComponents.hpp"
#include "Object/ComponentRegistry.hpp"
#include "Physics/Buoyancy/BuoyancySystem.hpp"
#include "Physics/Components/PhysicsComponents.hpp"
#include "Scene.hpp"
#include "GameObject.hpp"

#include <algorithm>
#include <cmath>

namespace HuntEngine {

Scene::Scene()
{
    m_PhysicsWorld = std::make_unique<PhysicsWorld>();
    m_PhysicsWorld->Init();
    m_BuoyancySystem = std::make_unique<BuoyancySystem>();
}

Scene::~Scene() = default;

GameObject Scene::CreateGameObject(const std::string& name)
{
    entt::entity handle = m_Registry.create();
    GameObject obj(handle, this);
    
    obj.AddComponent<TransformComponent>();
    obj.AddComponent<TagComponent>(name);
    obj.AddComponent<RelationshipComponent>();
    
    return obj;
}

void Scene::DestroyGameObject(GameObject object)
{
    if (!object) return;
    
    // Delete children recursively
    for (auto child : object.GetChildren()) {
        DestroyGameObject(child);
    }
    
    // Remove from parent
    SetEntityParent(object, GameObject{});

    if (m_PhysicsWorld && m_PhysicsWorld->IsInitialized() && object.HasComponent<RigidBodyComponent>()) {
        auto& rb = object.GetComponent<RigidBodyComponent>();
        if (rb.BodyHandle.IsValid()) {
            m_PhysicsWorld->DestroyBody(rb.BodyHandle);
            rb.BodyHandle = {};
        }
    }

    m_Registry.destroy(object);
}

void Scene::Clear()
{
    if (m_BuoyancySystem) {
        m_BuoyancySystem->ClearCache();
    }
    if (m_PhysicsWorld) {
        m_PhysicsWorld->Shutdown();
        m_PhysicsWorld->Init();
    }
    m_PhysicsAccumulator = 0.0f;
    m_Registry.clear();
}

void Scene::SetEntityParent(GameObject child, GameObject parent)
{
    if (!child) return;
    
    auto& childRel = child.GetComponent<RelationshipComponent>();
    
    // Disconnect from current parent
    if (childRel.Parent != entt::null) {
        auto& oldParentRel = m_Registry.get<RelationshipComponent>(childRel.Parent);
        if (oldParentRel.FirstChild == child) {
            oldParentRel.FirstChild = childRel.NextSibling;
        }
        if (childRel.PrevSibling != entt::null) {
            auto& prevRel = m_Registry.get<RelationshipComponent>(childRel.PrevSibling);
            prevRel.NextSibling = childRel.NextSibling;
        }
        if (childRel.NextSibling != entt::null) {
            auto& nextRel = m_Registry.get<RelationshipComponent>(childRel.NextSibling);
            nextRel.PrevSibling = childRel.PrevSibling;
        }
        oldParentRel.ChildrenCount--;
    }
    
    childRel.Parent = parent ? (entt::entity)parent : entt::null;
    childRel.NextSibling = entt::null;
    childRel.PrevSibling = entt::null;
    
    // Connect to new parent
    if (parent) {
        auto& parentRel = parent.GetComponent<RelationshipComponent>();
        if (parentRel.FirstChild != entt::null) {
            auto& firstChildRel = m_Registry.get<RelationshipComponent>(parentRel.FirstChild);
            firstChildRel.PrevSibling = child;
            childRel.NextSibling = parentRel.FirstChild;
        }
        parentRel.FirstChild = child;
        parentRel.ChildrenCount++;
    }
}


void Scene::Update(float deltaTime)
{
    if (deltaTime <= 0.0f) return;

    StepPhysics(deltaTime);
}

void Scene::StepPhysics(float deltaTime)
{
    if (!m_PhysicsWorld || !m_PhysicsWorld->IsInitialized() || deltaTime <= 0.0f) {
        return;
    }

    // Create Jolt bodies for newly added physics entities
    bool createdAny = false;
    auto createView = m_Registry.view<TransformComponent, RigidBodyComponent, ColliderComponent>();
    for (auto entity : createView) {
        auto& transform = createView.get<TransformComponent>(entity);
        auto& rb = createView.get<RigidBodyComponent>(entity);
        const auto& col = createView.get<ColliderComponent>(entity);
        if (rb.BodyHandle.IsValid()) {
            continue;
        }

        const glm::vec3 pos = transform.LocalTransform.GetPosition();
        const glm::quat rot = transform.LocalTransform.GetRotation();
        const glm::vec3 scale = transform.LocalTransform.GetScale();

        rb.BodyHandle = m_PhysicsWorld->CreateBody(
            pos,
            rot,
            scale,
            rb,
            col,
            static_cast<uint64_t>(static_cast<uint32_t>(entity))
        );

        if (rb.BodyHandle.IsValid()) {
            rb.PrevPosition = pos;
            rb.PrevRotation = rot;
            rb.CurrPosition = pos;
            rb.CurrRotation = rot;
            rb.HasSyncedPose = true;
            createdAny = true;
        }
    }

    if (createdAny) {
        m_PhysicsWorld->OptimizeBroadPhase();
    }

    if (m_BuoyancySystem) {
        m_BuoyancySystem->SampleFrameWater(*this);
    }

    const float fixedDt = m_PhysicsSettings.FixedDt;
    if (fixedDt <= 0.0f) {
        return;
    }

    m_PhysicsAccumulator += deltaTime;
    int substeps = 0;

    auto bodyView = m_Registry.view<RigidBodyComponent>();
    while (m_PhysicsAccumulator >= fixedDt && substeps < m_PhysicsSettings.MaxSubsteps) {
        for (auto entity : bodyView) {
            auto& rb = bodyView.get<RigidBodyComponent>(entity);
            if (rb.Type != MotionType::Static && rb.BodyHandle.IsValid()) {
                rb.PrevPosition = rb.CurrPosition;
                rb.PrevRotation = rb.CurrRotation;
            }
        }

        if (m_BuoyancySystem) {
            m_BuoyancySystem->ApplyFixedStep(*this, *m_PhysicsWorld, fixedDt);
        }

        m_PhysicsWorld->Step(fixedDt);

        for (auto entity : bodyView) {
            auto& rb = bodyView.get<RigidBodyComponent>(entity);
            if (rb.Type != MotionType::Static && rb.BodyHandle.IsValid()) {
                m_PhysicsWorld->GetBodyTransform(rb.BodyHandle, rb.CurrPosition, rb.CurrRotation);
                rb.HasSyncedPose = true;
            }
        }

        m_PhysicsAccumulator -= fixedDt;
        ++substeps;
    }

    // Clamp excess accumulator after hitting MaxSubsteps to avoid spiral-of-death lag.
    if (substeps == m_PhysicsSettings.MaxSubsteps && m_PhysicsAccumulator >= fixedDt) {
        m_PhysicsAccumulator = 0.0f;
    }

    const float alpha = glm::clamp(m_PhysicsAccumulator / fixedDt, 0.0f, 1.0f);
    auto interpView = m_Registry.view<TransformComponent, RigidBodyComponent>();
    for (auto entity : interpView) {
        auto& transform = interpView.get<TransformComponent>(entity);
        const auto& rb = interpView.get<RigidBodyComponent>(entity);
        if (rb.Type == MotionType::Dynamic && rb.BodyHandle.IsValid() && rb.HasSyncedPose) {
            const glm::vec3 interpPos = glm::mix(rb.PrevPosition, rb.CurrPosition, alpha);
            const glm::quat interpRot = glm::normalize(glm::slerp(rb.PrevRotation, rb.CurrRotation, alpha));
            transform.LocalTransform.SetPosition(interpPos);
            transform.LocalTransform.SetRotation(interpRot);
            transform.IsDirty = true;
        }
    }
}

void Scene::UpdateTransforms()
{
    auto view = m_Registry.view<TransformComponent, RelationshipComponent>();
    for (auto entity : view) {
        auto& rel = view.get<RelationshipComponent>(entity);
        if (rel.Parent == entt::null) {
            // Root entity
            UpdateTransformHierarchy(entity, glm::mat4(1.0f), false);
        }
    }
}

void Scene::UpdateTransformHierarchy(entt::entity entity, const glm::mat4& parentTransform, bool parentDirty)
{
    auto& transform = m_Registry.get<TransformComponent>(entity);
    bool dirty = transform.IsDirty || parentDirty;
    
    if (dirty) {
        transform.PrevWorldMatrix = transform.WorldMatrix;
        transform.WorldMatrix = parentTransform * transform.LocalTransform.GetLocalMatrix();
        transform.IsDirty = false;
    }
    
    auto& rel = m_Registry.get<RelationshipComponent>(entity);
    entt::entity current = rel.FirstChild;
    while (current != entt::null) {
        UpdateTransformHierarchy(current, transform.WorldMatrix, dirty);
        current = m_Registry.get<RelationshipComponent>(current).NextSibling;
    }
}

void Scene::Render(const Camera& camera, float deltaTime)
{
    UpdateTransforms();
    
    CameraEnvData envData = {};
    std::vector<PointLightData> pointLights;
    std::vector<SpotLightData> spotLights;

    auto lightView = m_Registry.view<TransformComponent, LightComponent>();
    for (auto entity : lightView) {
        auto [transform, lightComp] = lightView.get<TransformComponent, LightComponent>(entity);
        if (!lightComp.LightData) continue;
        
        auto light = lightComp.LightData;
        if (glm::length(light->Diffuse) < 0.001f) continue;
        
        glm::vec3 worldPos = glm::vec3(transform.WorldMatrix[3]);
        // Forward vector from rotation matrix
        glm::vec3 worldDir = glm::normalize(glm::vec3(-transform.WorldMatrix[2][0], -transform.WorldMatrix[2][1], -transform.WorldMatrix[2][2]));

        if (light->Type == LightType::Directional) {
            envData.dirLight.direction = glm::vec4(worldDir, 1.0f);
            envData.dirLight.ambient = glm::vec4(light->Ambient, 0.0f);
            envData.dirLight.diffuse = glm::vec4(light->Diffuse, 0.0f);
            envData.dirLight.specular = glm::vec4(light->Specular, 0.0f);
        } else if (light->Type == LightType::Point) {
            PointLightData p = {};
            
            // Calculate light radius based on attenuation
            float maxBrightness = std::fmax(std::fmax(light->Diffuse.r, light->Diffuse.g), light->Diffuse.b);
            // Threshold for light intensity to be considered 0 (e.g., 5/256)
            float radius = (-light->Linear + std::sqrt(light->Linear * light->Linear - 4.0f * light->Quadratic * (light->Constant - (256.0f / 5.0f) * maxBrightness))) / (2.0f * light->Quadratic);
            if (std::isnan(radius)) radius = 50.0f; // fallback

            p.position = glm::vec4(worldPos, radius);
            p.ambient = glm::vec4(light->Ambient, 0.0f);
            p.diffuse = glm::vec4(light->Diffuse, 0.0f);
            p.specular = glm::vec4(light->Specular, 0.0f);
            p.attenuation = glm::vec4(light->Constant, light->Linear, light->Quadratic, 0.0f);
            p.shadowParams = glm::vec4(0.0f);
            pointLights.push_back(p);
        } else if (light->Type == LightType::Spot) {
            SpotLightData s = {};
            s.position = glm::vec4(worldPos, 1.0f);
            s.direction = glm::vec4(worldDir, 0.0f);
            s.ambient = glm::vec4(light->Ambient, 0.0f);
            s.diffuse = glm::vec4(light->Diffuse, 0.0f);
            s.specular = glm::vec4(light->Specular, 0.0f);
            s.attenuation = glm::vec4(light->Constant, light->Linear, light->Quadratic, 0.0f);
            s.cutoffs = glm::vec4(glm::cos(glm::radians(light->CutOff)), glm::cos(glm::radians(light->OuterCutOff)), 0.0f, 0.0f);
            s.shadowParams = glm::vec4(0.0f);
            spotLights.push_back(s);
        }
    }
    
    envData.LightCounts = glm::ivec4(pointLights.size(), spotLights.size(), 0, 0);

    // Environment updates
    if (m_Environment) {
        m_Environment->Update(deltaTime, camera);
        envData.dirLight = m_Environment->GetDirectionalLight();
        envData.EnvironmentParams = m_Environment->GetEnvironmentParams();
        envData.WindDirection = m_Environment->GetWindData();
        if (m_SkyboxMaterial) {
            m_Environment->ApplyToSkybox(m_SkyboxMaterial);
        }
    } else {
        if (envData.dirLight.direction.w < 0.5f) {
            envData.dirLight.direction = glm::vec4(0.0f, -1.0f, 0.0f, 1.0f);
            envData.dirLight.ambient = glm::vec4(0.2f, 0.2f, 0.2f, 0.0f);
            envData.dirLight.diffuse = glm::vec4(0.5f, 0.5f, 0.5f, 0.0f);
            envData.dirLight.specular = glm::vec4(0.1f, 0.1f, 0.1f, 0.0f);
        }
        envData.EnvironmentParams = glm::vec4(0.0f);
        envData.WindDirection = glm::vec4(0.0f);
    }

    Renderer::BeginScene(camera, envData, pointLights, spotLights);
    
    auto isExcludedFromWaterDepth = [&](entt::entity e, const MeshRendererComponent& r) -> bool {
        if (r.ExcludeFromWaterDepth) return true;
        entt::entity curr = e;
        while (curr != entt::null && m_Registry.valid(curr)) {
            if (m_Registry.any_of<BuoyancyComponent>(curr)) {
                return true;
            }
            if (auto* rel = m_Registry.try_get<RelationshipComponent>(curr)) {
                curr = rel->Parent;
            } else {
                break;
            }
        }
        return false;
    };

    auto renderView = m_Registry.view<TransformComponent, MeshRendererComponent>();
    for (auto entity : renderView) {
        auto& transform = renderView.get<TransformComponent>(entity);
        auto& renderer = renderView.get<MeshRendererComponent>(entity);
        if (renderer.Active && renderer.MeshData && renderer.MaterialData) {
            if (renderer.MaterialIndex == (uint32_t)-1 && !renderer.MaterialData->IsTransparent()) {
                renderer.MaterialIndex = Renderer::RegisterMaterial(renderer.MaterialData);
            }
            bool excludeWaterDepth = isExcludedFromWaterDepth(entity, renderer);
            Renderer::Submit(renderer.MaterialData, renderer.MaterialIndex, renderer.MeshData, transform.WorldMatrix, transform.PrevWorldMatrix, renderer.ExcludeFromSceneAABB, excludeWaterDepth);
        }
    }
    
    Renderer::EndScene();
    
    if (m_SkyboxMaterial) {
        Renderer::DrawSkybox(m_SkyboxMaterial, camera);
    }
    if (m_Environment) {
        m_Environment->RenderLightning(camera);
    }

    Renderer::SetWaterDrawCallback([this, &camera]() {
        HuntEngine::WaterSystem::Draw(this, &camera);
    });
    Renderer::SetUnderwaterCallback([this, &camera](uint32_t colorTex, uint32_t depthTex, uint32_t width, uint32_t height) {
        HuntEngine::WaterSystem::DrawUnderwaterPostProcess(&camera, colorTex, depthTex, width, height);
    });
    
    Renderer::DrawTransparentQueue();
    
    Renderer::SetWaterDrawCallback(nullptr);

    
    
    if (m_Environment) {
        m_Environment->UpdateParticles(deltaTime, camera);
        m_Environment->RenderParticles(camera);
    }
    
    Renderer::FinishFrame();
}

std::unique_ptr<Scene> Scene::Clone(const Scene& source)
{
    auto dst = std::make_unique<Scene>();
    dst->m_PhysicsSettings = source.m_PhysicsSettings;
    dst->m_SkyboxMaterial = source.m_SkyboxMaterial;

    if (source.m_Environment) {
        auto env = std::make_unique<EnvironmentSystem>();
        env->SetSkySettings(source.m_Environment->GetSkySettings());
        dst->SetEnvironment(std::move(env));
    }

    const auto& srcReg = source.m_Registry;
    auto& dstReg = dst->m_Registry;

    std::unordered_map<entt::entity, entt::entity> entityMap;
    const auto* storage = srcReg.storage<entt::entity>();
    if (storage) {
        for (auto srcEntity : *storage) {
            if (!srcReg.valid(srcEntity)) continue;
            entityMap[srcEntity] = dstReg.create();
        }
    }

    auto remapEntity = [&entityMap](entt::entity e) -> entt::entity {
        if (e == entt::null) return entt::null;
        auto it = entityMap.find(e);
        return (it != entityMap.end()) ? it->second : entt::null;
    };

    // Copy RelationshipComponent with remapped entity handles
    auto relView = srcReg.view<const RelationshipComponent>();
    for (auto srcEntity : relView) {
        auto it = entityMap.find(srcEntity);
        if (it == entityMap.end()) continue;
        RelationshipComponent rel = relView.get<const RelationshipComponent>(srcEntity);
        rel.Parent = remapEntity(rel.Parent);
        rel.FirstChild = remapEntity(rel.FirstChild);
        rel.PrevSibling = remapEntity(rel.PrevSibling);
        rel.NextSibling = remapEntity(rel.NextSibling);
        dstReg.emplace_or_replace<RelationshipComponent>(it->second, rel);
    }

    // Copy all registered components from the single centralized ComponentGroup
    CopyComponentGroupForClone(AllSceneComponents{}, srcReg, dstReg, entityMap);
    dst->UpdateTransforms();
    return dst;
}

} // namespace HuntEngine