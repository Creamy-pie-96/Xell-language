#pragma once

#include <string>
#include <vector>
#include <memory>
#include <cstdint>

namespace HuntEngine {

class CubemapTexture
{
public:
    // Expects exactly 6 file paths in order: Right, Left, Top, Bottom, Front, Back
    CubemapTexture(const std::vector<std::string>& faces);
    ~CubemapTexture();

    // Disable copying
    CubemapTexture(const CubemapTexture&) = delete;
    CubemapTexture& operator=(const CubemapTexture&) = delete;
    
    // Enable moving
    CubemapTexture(CubemapTexture&& other) noexcept;
    CubemapTexture& operator=(CubemapTexture&& other) noexcept;

    void Bind(uint32_t slot = 0) const;
    void Unbind() const;

    uint32_t GetRendererID() const { return m_RendererID; }

    static std::shared_ptr<CubemapTexture> Create(const std::vector<std::string>& faces);

private:
    uint32_t m_RendererID = 0;
};

} // namespace HuntEngine
