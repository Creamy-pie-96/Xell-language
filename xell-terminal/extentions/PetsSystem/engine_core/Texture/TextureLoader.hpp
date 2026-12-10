#pragma once
#include <string>
#include <vector>
#include <glm/glm.hpp>


namespace HuntEngine {

struct ImageData
{
    std::vector<unsigned char> data;
    int width = 0 ,height = 0 ,channels = 0;
    bool isLoaded() const
    {
        return !data.empty() && width > 0 && height > 0 && channels > 0;
    }
};

class TextureLoader
{
public:
    static ImageData LoadTexture(const std::string& path, bool flipY = true);

    static void FreeImageData(ImageData& imageData);
};
} // namespace HuntEngine