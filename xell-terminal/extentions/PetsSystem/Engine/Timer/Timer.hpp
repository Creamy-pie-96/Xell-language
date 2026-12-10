#pragma once

#include <GLFW/glfw3.h>
#include <algorithm>
namespace HuntEngine {
class Timer
{
public:
    Timer(float maxDeltaTime = 0.05f) : m_MaxDeltaTime(maxDeltaTime)
    {
        m_LastFrameTime = static_cast<float>(glfwGetTime());
    }

    float Tick()
    {
        float currentFrameTime = static_cast<float>(glfwGetTime());
        float deltaTime = currentFrameTime - m_LastFrameTime;
        m_LastFrameTime = currentFrameTime;
        return std::min(deltaTime, m_MaxDeltaTime);
    }

private:
    float m_LastFrameTime = 0.0f;
    float m_MaxDeltaTime = 0.05f;
};

} // namespace HuntEngine
