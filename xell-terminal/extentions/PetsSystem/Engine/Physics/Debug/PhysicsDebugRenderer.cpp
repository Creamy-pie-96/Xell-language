#include <Jolt/Jolt.h>

#include <Jolt/Renderer/DebugRendererSimple.h>

#include "Physics/Debug/PhysicsDebugRenderer.hpp"
#include "Renderer/DebugDraw.hpp"

JPH_SUPPRESS_WARNINGS

namespace HuntEngine {

namespace {

glm::vec3 ToGlmVec3(JPH::RVec3Arg v)
{
    return glm::vec3(static_cast<float>(v.GetX()), static_cast<float>(v.GetY()), static_cast<float>(v.GetZ()));
}

glm::vec4 ToGlmColor(JPH::ColorArg c)
{
    const JPH::Vec4 v = c.ToVec4();
    return glm::vec4(v.GetX(), v.GetY(), v.GetZ(), v.GetW());
}

} // namespace

struct PhysicsDebugRenderer::Impl final : public JPH::DebugRendererSimple
{
    void DrawLine(JPH::RVec3Arg inFrom, JPH::RVec3Arg inTo, JPH::ColorArg inColor) override
    {
        DebugDraw::DrawLine(ToGlmVec3(inFrom), ToGlmVec3(inTo), ToGlmColor(inColor));
    }

    void DrawTriangle(
        JPH::RVec3Arg inV1,
        JPH::RVec3Arg inV2,
        JPH::RVec3Arg inV3,
        JPH::ColorArg inColor,
        ECastShadow inCastShadow) override
    {
        (void)inCastShadow;
        const glm::vec3 v1 = ToGlmVec3(inV1);
        const glm::vec3 v2 = ToGlmVec3(inV2);
        const glm::vec3 v3 = ToGlmVec3(inV3);
        const glm::vec4 color = ToGlmColor(inColor);
        DebugDraw::DrawLine(v1, v2, color);
        DebugDraw::DrawLine(v2, v3, color);
        DebugDraw::DrawLine(v3, v1, color);
    }

    void DrawText3D(
        JPH::RVec3Arg inPosition,
        const JPH::string_view& inString,
        JPH::ColorArg inColor,
        float inHeight) override
    {
        (void)inPosition;
        (void)inString;
        (void)inColor;
        (void)inHeight;
    }
};

PhysicsDebugRenderer::PhysicsDebugRenderer()
    : m_Impl(std::make_unique<Impl>())
{
}

PhysicsDebugRenderer::~PhysicsDebugRenderer() = default;

void PhysicsDebugRenderer::SetCameraPos(const glm::vec3& cameraPos)
{
    m_Impl->SetCameraPos(JPH::RVec3(cameraPos.x, cameraPos.y, cameraPos.z));
}

JPH::DebugRenderer* PhysicsDebugRenderer::GetJoltRenderer()
{
    return m_Impl.get();
}

} // namespace HuntEngine
