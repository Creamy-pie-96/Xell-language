#include "ModelLoader.hpp"
#include "GameObject.hpp"
#include "Scene.hpp"
#include "Texture/Texture.hpp"
#include "Shaders/Shader.hpp"
#include "Materials/Material.hpp"
#include "Mesh/Mesh.hpp"
#include "Resource/ResourceManager.hpp"
#include <iostream>

namespace HuntEngine {

ModelData ModelLoader::LoadModel(const std::string& path, bool flipUVs)
{
    Assimp::Importer importer;
    unsigned int flags = aiProcess_Triangulate | 
                         aiProcess_GenSmoothNormals | 
                         aiProcess_CalcTangentSpace | 
                         aiProcess_PreTransformVertices;
    if (flipUVs) {
        flags |= aiProcess_FlipUVs;
    }

    const aiScene* ai_scene = importer.ReadFile(path, flags);

    ModelData data;
    if (!ai_scene || (ai_scene->mFlags & AI_SCENE_FLAGS_INCOMPLETE) || !ai_scene->mRootNode) {
        std::cerr << "Assimp Error: " << importer.GetErrorString() << std::endl;
        return data;
    }

    size_t lastSlash = path.find_last_of("/\\");
    if (lastSlash != std::string::npos) {
        data.Directory = path.substr(0, lastSlash + 1);
    } else {
        data.Directory = "";
    }
    
    // Using ProcessNode properly to traverse the hierarchy and collect meshes
    ProcessNode(nullptr, GameObject{}, ai_scene->mRootNode, ai_scene, data);

    return data;
}

GameObject ModelLoader::LoadToScene(Scene* scene, const std::string& path, bool flipUVs, const std::string& rootName)
{
    ModelData data = LoadModel(path, flipUVs);
    return CreateInScene(scene, data, rootName);
}

GameObject ModelLoader::CreateInScene(Scene* scene, const ModelData& data, const std::string& rootName)
{
    GameObject root = scene->CreateGameObject(rootName);

    for (size_t i = 0; i < data.Submeshes.size(); ++i) {
        const auto& submesh = data.Submeshes[i];
        std::string childName = rootName + "_Mesh" + std::to_string(i);
        
        GameObject child = scene->CreateGameObject(childName);
        child.AddComponent<MeshRendererComponent>(submesh.MeshData, submesh.MaterialData);
        
        child.SetParent(root);
    }

    return root;
}

void ModelLoader::ProcessNode(Scene* scene, GameObject parent, aiNode* node, const aiScene* ai_scene, ModelData& data)
{
    for (unsigned int i = 0; i < node->mNumMeshes; i++) {
        aiMesh* mesh = ai_scene->mMeshes[node->mMeshes[i]];
        data.Submeshes.push_back(ProcessMesh(mesh, ai_scene, data.Directory));
    }

    for (unsigned int i = 0; i < node->mNumChildren; i++) {
        ProcessNode(scene, parent, node->mChildren[i], ai_scene, data);
    }
}

Submesh ModelLoader::ProcessMesh(aiMesh* mesh, const aiScene* scene, const std::string& directory)
{
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;

    // Process vertices
    for (unsigned int i = 0; i < mesh->mNumVertices; i++) {
        Vertex vertex;
        
        vertex.Position = glm::vec3(mesh->mVertices[i].x, mesh->mVertices[i].y, mesh->mVertices[i].z);
        
        if (mesh->HasNormals()) {
            vertex.Normal = glm::vec3(mesh->mNormals[i].x, mesh->mNormals[i].y, mesh->mNormals[i].z);
        } else {
            vertex.Normal = glm::vec3(0.0f);
        }

        if (mesh->mTextureCoords[0]) {
            vertex.TexCoord = glm::vec2(mesh->mTextureCoords[0][i].x, mesh->mTextureCoords[0][i].y);
        } else {
            vertex.TexCoord = glm::vec2(0.0f);
        }
        
        vertex.Color = glm::vec4(1.0f);

        if (mesh->HasTangentsAndBitangents()) {
            vertex.Tangent = glm::vec3(mesh->mTangents[i].x, mesh->mTangents[i].y, mesh->mTangents[i].z);
        } else {
            vertex.Tangent = glm::vec3(0.0f);
        }

        vertices.push_back(vertex);
    }

    // Process indices
    for (unsigned int i = 0; i < mesh->mNumFaces; i++) {
        aiFace face = mesh->mFaces[i];
        for (unsigned int j = 0; j < face.mNumIndices; j++) {
            indices.push_back(face.mIndices[j]);
        }
    }

    auto meshData = std::make_shared<Mesh>(vertices, indices);
    std::shared_ptr<Material> materialData = nullptr;

    if (mesh->mMaterialIndex >= 0) {
        aiMaterial* material = scene->mMaterials[mesh->mMaterialIndex];
        materialData = ProcessMaterial(material, directory);
    } else {
        materialData = std::make_shared<Material>(ResourceManager::GetDefaultShader());
    }

    return { meshData, materialData };
}

std::shared_ptr<Material> ModelLoader::ProcessMaterial(aiMaterial* material, const std::string& directory)
{
    auto mat = std::make_shared<Material>(ResourceManager::GetDefaultShader());
    
    aiString str;
    
    // Albedo Map
    if (material->GetTextureCount(aiTextureType_BASE_COLOR) > 0) {
        material->GetTexture(aiTextureType_BASE_COLOR, 0, &str);
    } else if (material->GetTextureCount(aiTextureType_DIFFUSE) > 0) {
        material->GetTexture(aiTextureType_DIFFUSE, 0, &str);
    }
    
    if (str.length > 0) {
        auto texture = LoadTextureFromPath(str.C_Str(), directory);
        if (texture) {
            mat->SetTexture("u_AlbedoMap", texture);
            mat->SetInt("u_HasAlbedoMap", 1);
        } else {
            mat->SetInt("u_HasAlbedoMap", 0);
        }
    } else {
        mat->SetInt("u_HasAlbedoMap", 0);
    }

    // Metallic/Roughness Map
    str.Clear();
    if (material->GetTextureCount(aiTextureType_UNKNOWN) > 0) {
        material->GetTexture(aiTextureType_UNKNOWN, 0, &str);
    } else if (material->GetTextureCount(aiTextureType_DIFFUSE_ROUGHNESS) > 0) {
        material->GetTexture(aiTextureType_DIFFUSE_ROUGHNESS, 0, &str);
    } else if (material->GetTextureCount(aiTextureType_METALNESS) > 0) {
        material->GetTexture(aiTextureType_METALNESS, 0, &str);
    }

    if (str.length > 0) {
        auto texture = LoadTextureFromPath(str.C_Str(), directory);
        if (texture) {
            mat->SetTexture("u_MetallicRoughnessMap", texture);
            mat->SetInt("u_HasMetallicRoughnessMap", 1);
        } else {
            mat->SetInt("u_HasMetallicRoughnessMap", 0);
        }
    } else {
        mat->SetInt("u_HasMetallicRoughnessMap", 0);
    }

    // Scalars
    aiColor4D color(1.0f, 1.0f, 1.0f, 1.0f);
    if (AI_SUCCESS == material->Get(AI_MATKEY_BASE_COLOR, color)) {
        mat->SetVec4("u_Albedo", glm::vec4(color.r, color.g, color.b, color.a));
    } else if (AI_SUCCESS == material->Get(AI_MATKEY_COLOR_DIFFUSE, color)) {
        mat->SetVec4("u_Albedo", glm::vec4(color.r, color.g, color.b, color.a));
    } else {
        mat->SetVec4("u_Albedo", glm::vec4(1.0f));
    }

    float metallic = 0.0f;
    if (AI_SUCCESS == material->Get(AI_MATKEY_METALLIC_FACTOR, metallic)) {
        mat->SetFloat("u_Metallic", metallic);
    } else {
        mat->SetFloat("u_Metallic", 0.0f);
    }

    float roughness = 0.5f;
    if (AI_SUCCESS == material->Get(AI_MATKEY_ROUGHNESS_FACTOR, roughness)) {
        mat->SetFloat("u_Roughness", roughness);
    } else {
        mat->SetFloat("u_Roughness", 0.5f);
    }

    return mat;
}

std::shared_ptr<Texture2D> ModelLoader::LoadTextureFromPath(const std::string& path, const std::string& directory)
{
    std::string fullPath = directory + path;
    return ResourceManager::LoadTexture(fullPath);
}

} // namespace HuntEngine
