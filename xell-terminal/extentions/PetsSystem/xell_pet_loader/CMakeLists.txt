# Integration snippet for xell-terminal.
# This file is intended to be included with add_subdirectory() after the
# xell-terminal executable/library target and its dependencies are defined.
# Adjust the target name if your actual CMake target differs.

target_sources(xell-terminal PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/src/pet_loader.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/tinygltf_impl.cpp
)

target_include_directories(xell-terminal PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/include
    ${PROJECT_SOURCE_DIR}/third_party/tinygltf
)

# Link only if these are not already linked by xell-terminal.
target_link_libraries(xell-terminal PRIVATE glm::glm OpenGL::GL)
