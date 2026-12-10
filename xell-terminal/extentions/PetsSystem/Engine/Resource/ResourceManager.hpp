#pragma once
#include <string>
#include <unordered_map>
#include <memory>
#include "Shaders/Shader.hpp"
#include "Texture/Texture.hpp"

namespace HuntEngine {

class ResourceManager
{
public:
    static std::shared_ptr<Shader> LoadShader(const std::string& name, const std::string& vertexPath, const std::string& fragmentPath);
    static std::shared_ptr<Texture2D> LoadTexture(const std::string& path);
    
    // Returns the default engine shader
    static std::shared_ptr<Shader> GetDefaultShader();
    static std::shared_ptr<Shader> GetSkyboxCubemapShader();
    static std::shared_ptr<Shader> GetSkyboxProceduralShader();
    static std::shared_ptr<Shader> GetVolumetricCloudsShader();
    static std::shared_ptr<Shader> GetParticleShader();
    static std::shared_ptr<Shader> GetWaterShader();

    // Cloud noise generation
    static std::shared_ptr<Shader> GetCloudNoiseComputeShader();
    static std::shared_ptr<Texture3D> GetCloudNoiseTexture();

    // 2D weather map generation
    static std::shared_ptr<Shader> GetWeatherMapShader();
    static std::shared_ptr<Texture2D> GetWeatherMapTexture();

    // Cirrus LUT generation
    static std::shared_ptr<Texture2D> GetCirrusLUTTexture();

    // Removes expired weak pointers
    static void CleanUp();

private:
    static std::unordered_map<std::string, std::weak_ptr<Shader>> s_Shaders;
    static std::unordered_map<std::string, std::weak_ptr<Texture2D>> s_Textures;
};

} // namespace HuntEngine
