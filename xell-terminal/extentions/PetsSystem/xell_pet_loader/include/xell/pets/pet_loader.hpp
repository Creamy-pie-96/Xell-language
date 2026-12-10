#pragma once

#include "xell/pets/pet_model.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <stdexcept>
#include <string>

namespace xell::pets {

class PetLoadError final : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

struct PetLoadOptions {
    std::uint64_t maxFileBytes = 128ull * 1024ull * 1024ull;
    std::uint32_t maxJoints = 128;
    bool generateMissingNormals = true;
    bool uploadBaseColorTextures = true;
};

// Must be called on a thread with Xell's OpenGL 4.5+ context current.
// The returned model owns its GL objects. Destroy it before destroying the GL context.
PetModel LoadPetModel(const std::filesystem::path& glbPath,
                      const PetLoadOptions& options = {});

} // namespace xell::pets
