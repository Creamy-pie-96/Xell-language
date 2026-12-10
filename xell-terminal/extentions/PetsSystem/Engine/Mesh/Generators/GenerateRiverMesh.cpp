#include "GenerateRiverMesh.hpp"
#include <glm/gtc/constants.hpp>

namespace HuntEngine {

std::shared_ptr<Mesh> GenerateRiverMesh(const RiverSplineComponent& spline, float tessellationFactor) {
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;

    // Simple implementation for phase 2.1
    // A more advanced one would evaluate a cubic spline (Catmull-Rom or Bezier).
    // For now, we will just use linear segments between the points if tessellationFactor is 1.
    // Let's assume points are just connected linearly for the mesh footprint.

    if (spline.Points.size() < 2) return nullptr;

    float totalLength = 0.0f;
    std::vector<float> accumLength(spline.Points.size(), 0.0f);
    for (size_t i = 1; i < spline.Points.size(); ++i) {
        totalLength += glm::distance(spline.Points[i].Position, spline.Points[i-1].Position);
        accumLength[i] = totalLength;
    }

    // Number of steps per segment can be improved
    for (size_t i = 0; i < spline.Points.size(); ++i) {
        const auto& pt = spline.Points[i];
        
        // Calculate tangent
        glm::vec3 tangent;
        if (i == 0) {
            tangent = glm::normalize(spline.Points[i+1].Position - pt.Position);
        } else if (i == spline.Points.size() - 1) {
            tangent = glm::normalize(pt.Position - spline.Points[i-1].Position);
        } else {
            tangent = glm::normalize(spline.Points[i+1].Position - spline.Points[i-1].Position);
        }

        glm::vec3 up(0.0f, 1.0f, 0.0f);
        glm::vec3 right = glm::normalize(glm::cross(tangent, up));
        
        // Fix up vector to be strictly normal to right and tangent
        glm::vec3 normal = glm::normalize(glm::cross(right, tangent));

        float v = accumLength[i] / (totalLength > 0.0f ? totalLength : 1.0f);
        
        // Transition fade at ends (e.g., 5 meters)
        float distToStart = accumLength[i];
        float distToEnd = totalLength - accumLength[i];
        float fade = glm::clamp(glm::min(distToStart, distToEnd) / 5.0f, 0.0f, 1.0f);

        // Left vertex
        Vertex vLeft;
        vLeft.Position = pt.Position - right * (pt.Width * 0.5f);
        vLeft.Normal = normal;
        vLeft.TexCoord = glm::vec2(-0.5f, v);
        vLeft.Color = glm::vec4(1.0f, pt.FlowSpeed, pt.Depth, fade);
        vLeft.Tangent = tangent;

        // Right vertex
        Vertex vRight;
        vRight.Position = pt.Position + right * (pt.Width * 0.5f);
        vRight.Normal = normal;
        vRight.TexCoord = glm::vec2(0.5f, v);
        vRight.Color = glm::vec4(1.0f, pt.FlowSpeed, pt.Depth, fade);
        vRight.Tangent = tangent;

        vertices.push_back(vLeft);
        vertices.push_back(vRight);
    }

    // Indices (Counter-Clockwise)
    for (size_t i = 0; i < spline.Points.size() - 1; ++i) {
        uint32_t currentLeft = i * 2;
        uint32_t currentRight = i * 2 + 1;
        uint32_t nextLeft = (i + 1) * 2;
        uint32_t nextRight = (i + 1) * 2 + 1;

        indices.push_back(currentLeft);
        indices.push_back(nextLeft);
        indices.push_back(currentRight);

        indices.push_back(currentRight);
        indices.push_back(nextLeft);
        indices.push_back(nextRight);
    }

    return std::make_shared<Mesh>(vertices, indices);
}

}

#include <glad/glad.h>
#include <algorithm>

namespace HuntEngine {

// Helper function to find closest point on line segment
static glm::vec3 ClosestPointOnSegment(const glm::vec3& p, const glm::vec3& a, const glm::vec3& b, float& t) {
    glm::vec3 ab = b - a;
    t = glm::dot(p - a, ab) / glm::max(glm::dot(ab, ab), 0.0001f);
    t = glm::clamp(t, 0.0f, 1.0f);
    return a + t * ab;
}

uint32_t GenerateRiverFlowMap(const RiverSplineComponent& spline, int width, int height, glm::vec3 boundsMin, glm::vec3 boundsMax) {
    if (spline.Points.size() < 2) return 0;

    std::vector<float> flowData(width * height * 2, 0.0f);

    glm::vec3 extent = boundsMax - boundsMin;
    if (extent.x <= 0 || extent.z <= 0) return 0; // Invalid bounds

    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            float normX = (float)x / (width - 1);
            float normZ = (float)y / (height - 1);

            glm::vec3 worldPos = boundsMin + glm::vec3(normX * extent.x, 0.0f, normZ * extent.z);

            // Find closest segment
            float minDist = 1e9f;
            glm::vec3 bestTangent(0.0f);
            float bestSpeed = 0.0f;

            for (size_t i = 0; i < spline.Points.size() - 1; ++i) {
                const auto& p1 = spline.Points[i];
                const auto& p2 = spline.Points[i+1];
                
                float t;
                glm::vec3 p1_xz = glm::vec3(p1.Position.x, 0.0f, p1.Position.z);
                glm::vec3 p2_xz = glm::vec3(p2.Position.x, 0.0f, p2.Position.z);
                glm::vec3 closest = ClosestPointOnSegment(worldPos, p1_xz, p2_xz, t);
                
                float dist = glm::distance(worldPos, closest);
                
                // Interpolate width to see if we are inside the river
                float currentWidth = glm::mix(p1.Width, p2.Width, t);
                
                if (dist < minDist && dist < currentWidth) {
                    minDist = dist;
                    bestTangent = glm::normalize(p2_xz - p1_xz);
                    bestSpeed = glm::mix(p1.FlowSpeed, p2.FlowSpeed, t);
                }
            }

            // Output velocity
            glm::vec2 velocity = glm::vec2(bestTangent.x, bestTangent.z) * bestSpeed;
            flowData[(y * width + x) * 2 + 0] = velocity.x;
            flowData[(y * width + x) * 2 + 1] = velocity.y;
        }
    }

    uint32_t texID;
    glGenTextures(1, &texID);
    glBindTexture(GL_TEXTURE_2D, texID);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RG16F, width, height, 0, GL_RG, GL_FLOAT, flowData.data());
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    
    return texID;
}

}
