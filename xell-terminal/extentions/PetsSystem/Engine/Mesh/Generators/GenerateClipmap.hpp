#pragma once
#include "Mesh/Mesh.hpp"
#include <memory>

std::shared_ptr<HuntEngine::Mesh> GenerateClipmap(int levels = 6, int resolution = 64, float baseGridSize = 0.5f);
