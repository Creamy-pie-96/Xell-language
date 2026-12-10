# Xell Pet Loader (TinyGLTF v2.9.7)

This is a standalone starting module for Xell-terminal's first-party 3D pet runtime.
It uses TinyGLTF v2.9.7's C++ API, GLM, and OpenGL 4.5+ Direct State Access.

> Version note: this code intentionally targets TinyGLTF **v2.9.7** because it matches
> the `tinygltf::Model` / `tinygltf::TinyGLTF` C++ API in the supplied pseudocode.
> TinyGLTF's newer v3 mainline has a different C API. Do not mix v2 and v3 headers.

## Files

- `include/xell/pets/pet_model.hpp` - renderer-facing runtime data.
- `include/xell/pets/pet_loader.hpp` - loader API and options.
- `src/pet_loader.cpp` - GLB parsing, hierarchy/skin/animation extraction, accessor validation,
  mesh conversion, texture upload, and DSA mesh upload.
- `src/tinygltf_impl.cpp` - TinyGLTF implementation translation unit.

## Dependencies

1. TinyGLTF **v2.9.7** and its matching `json.hpp`, `stb_image.h`, and `stb_image_write.h`.
2. GLM.
3. Xell's OpenGL function loader. The source currently includes `<glad/glad.h>`.
4. OpenGL 4.5+ (the implementation uses DSA functions such as `glCreateBuffers`,
   `glNamedBufferData`, `glCreateVertexArrays`, and `glTextureStorage2D`).

Vendor the TinyGLTF v2.9.7 files under a directory such as
`xell-terminal/third_party/tinygltf/`.

## CMake integration

Place this folder at `xell-terminal/xell_pet_loader/`, vendor TinyGLTF under
`xell-terminal/third_party/tinygltf/`, and add this after the `xell-terminal` target
has been created:

```cmake
add_subdirectory(xell_pet_loader)
```

The included `CMakeLists.txt` adds the two source files, the public include folder,
and links `glm::glm` plus `OpenGL::GL`. Change the target name there if your executable
target is named differently. If GLM or OpenGL is already linked, the duplicate link is
harmless, but you can remove it.

If your GL loader is not GLAD, change the single GL include in `pet_loader.cpp` to
Xell's existing OpenGL loader header. Do not add a second GL loader.

## Usage

Call this while Xell's OpenGL context is current:

```cpp
#include "xell/pets/pet_loader.hpp"

xell::pets::PetModel cat =
    xell::pets::LoadPetModel("extentions/assets/free-low-poly-animals-cc0/cat.glb");
```

The actual GLB filename depends on the asset you choose.

A basic primitive draw looks like this (the actual renderer must also bind the
material texture/state and upload the skin palette produced by your Animator):

```cpp
for (const auto& instance : cat.meshInstances) {
    for (const auto& primitive : instance.primitives) {
        glBindVertexArray(primitive.vao);
        glDrawElements(GL_TRIANGLES,
                       static_cast<GLsizei>(primitive.indexCount),
                       GL_UNSIGNED_INT,
                       nullptr);
    }
}
```

The vertex attribute locations are:

| Location | Data | GLSL type |
|---:|---|---|
| 0 | position | `vec3` |
| 1 | normal | `vec3` |
| 2 | UV0 | `vec2` |
| 3 | joints | `uvec4` |
| 4 | weights | `vec4` |

For each mesh instance, the final skin matrix for palette joint `j` is:

```cpp
inverse(meshNodeGlobal) * jointNodeGlobal * inverseBindMatrix[j]
```

The world/model transform for that mesh instance includes `meshNodeGlobal`.
The node globals must be evaluated in `cat.nodeEvaluationOrder`, applying animation
channels to the node's local TRS before composing parent transforms.

## Supported subset and deliberate limits

- GLB 2.0 input.
- One skin palette per `PetModel`; multiple mesh nodes using that same skin are supported.
- Multiple primitives per mesh; triangle lists, strips, and fans are converted to triangles.
- Four skin influences per vertex (`JOINTS_0` + `WEIGHTS_0`). `JOINTS_1` / `WEIGHTS_1`
  are rejected rather than silently discarded.
- All glTF nodes are retained, including non-joint intermediary nodes.
- `LINEAR`, `STEP`, and `CUBICSPLINE` animation samplers are retained.
- Base-colour textures using `TEXCOORD_0`; 8-bit decoded images are uploaded as sRGB RGBA.
  Texture uploads are limited to 64 MiB each. Accessors are limited to 2 million elements.
- Morph targets, non-core glTF extensions, non-triangle primitives, texture coordinate
  sets other than UV0, and 16-bit image uploads are not implemented. Required extensions
  are rejected rather than silently ignored.

The loader validates accessor bounds/strides/sparse overrides, vertex/index counts,
vertex attribute formats, node-parent relationships, skin references, joint indices,
material sampler state, and animation key times. It currently converts accessor values
through temporary double-precision arrays; this favors robust format handling over the
fastest possible import path. For small low-poly pet assets, this is a reasonable tradeoff.

## Lifetime and threading

`PetGpuPrimitive` and `PetTexture` own their OpenGL handles and delete them in their
destructors. Therefore, destroy the `PetModel` **before** destroying Xell's OpenGL
context. `LoadPetModel` currently performs parsing and GPU upload in one call and must
run on the render thread with a current context. A later refinement can split this into
`LoadPetModelCPU` and `UploadPetModelGPU` to allow background parsing.

This module loads the data. It does not implement the animator or the pet's behaviour
state machine; those consume `PetModel::nodes`, `joints`, and `clips`.
