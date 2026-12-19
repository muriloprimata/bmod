#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace bmod {

struct Vertex {
    float pos[3];
    float nrm[3];
    float uv[2];
    uint8_t joints[4];   // só usado em malhas com esqueleto
    float weights[4];
};

struct Material {
    std::string name;
    float base_color[4] = {1, 1, 1, 1};
    int base_color_image = -1;   // índice em Model::images, -1 = sem textura
    bool double_sided = false;
    bool alpha_blend = false;
    bool alpha_mask = false;
};

struct Image {
    std::string name;
    std::string path;               // arquivo externo (vazio se embutida)
    std::vector<uint8_t> embedded;  // bytes PNG/JPG quando embutida
};

struct Primitive {
    int material = -1;
    bool skinned = false;
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;
};

struct Skin {
    std::vector<std::string> joint_names;
    std::vector<int> joint_parent;  // -1 = raiz
    std::vector<float> inverse_bind; // 16 floats por osso, coluna-major
};

struct Model {
    std::vector<Primitive> prims;
    std::vector<Material> materials;
    std::vector<Image> images;
    Skin skin;
    bool has_skin = false;
    float bmin[3] = {0, 0, 0};
    float bmax[3] = {0, 0, 0};
    size_t source_meshes = 0;  // malhas no arquivo
    size_t source_prims = 0;   // primitivas no arquivo (antes de juntar)
    size_t skipped_prims = 0;  // primitivas que não são triângulos
};

// Lê .gltf/.glb. Se merge_static, junta tudo que não tem esqueleto por material
// (aplicando a transformação de cada nó), pra reduzir draw calls.
bool load_gltf(const std::string& path, Model& out, std::string& err, bool merge_static = true);

// Só lê largura/altura (barato, não decodifica).
bool image_info(const Image& img, int& w, int& h);

struct Pixels {
    int w = 0, h = 0;
    std::vector<uint8_t> rgba;
};
bool decode_image(const Image& img, Pixels& out);

}  // namespace bmod
