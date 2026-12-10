#pragma once
#include "Mesh/Mesh.hpp"
#include "Materials/Material.hpp"
#include <assimp/Importer.hpp>
#include <assimp/scene.h>
#include <assimp/postprocess.h>
#include <vector>
#include <string>
#include <memory>

namespace HuntEngine {

class GameObject;
class Texture2D;
class Scene;

struct Submesh
{
    std::shared_ptr<Mesh> MeshData;
    std::shared_ptr<Material> MaterialData;
};

struct ModelData
{
    std::vector<Submesh> Submeshes;
    std::string Directory;
};

class ModelLoader
{
public:
    static ModelData LoadModel(const std::string& path, bool flipUVs = true);
    static GameObject LoadToScene(Scene* scene, const std::string& path, bool flipUVs = true, const std::string& rootName = "Model");
    static GameObject CreateInScene(Scene* scene, const ModelData& data, const std::string& rootName = "Model");

private:
    static void ProcessNode(Scene* scene, GameObject parent, aiNode* node, const aiScene* ai_scene, ModelData& data);
    static Submesh ProcessMesh(aiMesh* mesh, const aiScene* scene, const std::string& directory);
    static std::shared_ptr<Material> ProcessMaterial(aiMaterial* material, const std::string& directory);
    static std::shared_ptr<Texture2D> LoadTextureFromPath(const std::string& path, const std::string& directory);
};

} // namespace HuntEngine