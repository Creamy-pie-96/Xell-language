#include "TextureLoader.hpp"
#include <stdexcept>
#include <iostream>
#include <algorithm>

#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>

namespace HuntEngine {

    ImageData TextureLoader::LoadTexture(const std::string& path, bool flipY)
    {
        ImageData result;
        // We no longer call stbi_set_flip_vertically_on_load to avoid global state race conditions
        unsigned char * rawData = stbi_load(path.c_str(),&result.width,&result.height,&result.channels,0);
        if (rawData == nullptr) {
            std::cerr << "Failed to load image: " << path << std::endl;
            return result;
        }
        result.data.assign(rawData, rawData + result.width * result.height * result.channels);
        stbi_image_free(rawData);
        
        if (flipY)
        {
            int rowBytes = result.width * result.channels;
            std::vector<unsigned char> tempRow(rowBytes);
            for (int y = 0; y < result.height / 2; ++y)
            {
                int topOffset = y * rowBytes;
                int bottomOffset = (result.height - 1 - y) * rowBytes;
                std::copy(result.data.begin() + topOffset, result.data.begin() + topOffset + rowBytes, tempRow.begin());
                std::copy(result.data.begin() + bottomOffset, result.data.begin() + bottomOffset + rowBytes, result.data.begin() + topOffset);
                std::copy(tempRow.begin(), tempRow.end(), result.data.begin() + bottomOffset);
            }
        }
        
        return result;
    }

    void TextureLoader::FreeImageData(ImageData& imageData)
    {
        imageData.data.clear();
        imageData.width = 0;
        imageData.height = 0;
        imageData.channels = 0;
    }
    
    
}