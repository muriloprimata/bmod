#include "gltf_loader.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>

#define CGLTF_IMPLEMENTATION
#include "cgltf.h"
#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"

namespace bmod {
namespace {

std::string dir_of(const std::string& p) {
    size_t s = p.find_last_of("/\\");
    return s == std::string::npos ? std::string() : p.substr(0, s + 1);
}

void cross3(const float* a, const float* b, float* o) {
    o[0] = a[1] * b[2] - a[2] * b[1];
    o[1] = a[2] * b[0] - a[0] * b[2];
    o[2] = a[0] * b[1] - a[1] * b[0];
}

struct Xform {
    float m[16];
    float n[9];  // cofatores: colunas n0, n1, n2
    bool flip;   // escala negativa inverte o sentido dos triângulos
};

Xform make_xform(const float* m) {
    Xform x;
    memcpy(x.m, m, sizeof(float) * 16);
    cross3(m + 4, m + 8, x.n);
    cross3(m + 8, m, x.n + 3);
    cross3(m, m + 4, x.n + 6);
    float det = m[0] * x.n[0] + m[1] * x.n[1] + m[2] * x.n[2];
    x.flip = det < 0;
    return x;
}

void xf_point(const Xform& x, const float* p, float* o) {
    o[0] = x.m[0] * p[0] + x.m[4] * p[1] + x.m[8] * p[2] + x.m[12];
    o[1] = x.m[1] * p[0] + x.m[5] * p[1] + x.m[9] * p[2] + x.m[13];
    o[2] = x.m[2] * p[0] + x.m[6] * p[1] + x.m[10] * p[2] + x.m[14];
}

void xf_normal(const Xform& x, const float* n, float* o) {
    float s = x.flip ? -1.f : 1.f;
    float a = (x.n[0] * n[0] + x.n[3] * n[1] + x.n[6] * n[2]) * s;
    float b = (x.n[1] * n[0] + x.n[4] * n[1] + x.n[7] * n[2]) * s;
    float c = (x.n[2] * n[0] + x.n[5] * n[1] + x.n[8] * n[2]) * s;
    float l = std::sqrt(a * a + b * b + c * c);
    if (l < 1e-12f) { o[0] = 0; o[1] = 1; o[2] = 0; return; }
    o[0] = a / l; o[1] = b / l; o[2] = c / l;
}

const float kIdentity[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};

}  // namespace

bool load_gltf(const std::string& path, Model& out, std::string& err, bool merge_static) {
    out = Model();
    cgltf_options opt = {};
    cgltf_data* data = nullptr;
    cgltf_result r = cgltf_parse_file(&opt, path.c_str(), &data);
    if (r != cgltf_result_success) {
        err = (r == cgltf_result_file_not_found) ? "arquivo não encontrado" : "arquivo glTF inválido";
        return false;
    }
    r = cgltf_load_buffers(&opt, data, path.c_str());
    if (r != cgltf_result_success) {
        err = "não achei o .bin (ou outro buffer) ao lado do .gltf";
        cgltf_free(data);
        return false;
    }
    const std::string base_dir = dir_of(path);

    // materiais
    for (cgltf_size i = 0; i < data->materials_count; i++) {
        const cgltf_material& gm = data->materials[i];
        Material m;
        m.name = gm.name ? gm.name : "";
        m.double_sided = gm.double_sided;
        m.alpha_blend = gm.alpha_mode == cgltf_alpha_mode_blend;
        m.alpha_mask = gm.alpha_mode == cgltf_alpha_mode_mask;
        if (gm.has_pbr_metallic_roughness) {
            const auto& p = gm.pbr_metallic_roughness;
            for (int k = 0; k < 4; k++) m.base_color[k] = p.base_color_factor[k];
            if (p.base_color_texture.texture && p.base_color_texture.texture->image)
                m.base_color_image = (int)(p.base_color_texture.texture->image - data->images);
        }
        out.materials.push_back(m);
    }

    // imagens
    for (cgltf_size i = 0; i < data->images_count; i++) {
        const cgltf_image& gi = data->images[i];
        Image im;
        im.name = gi.name ? gi.name : "";
        if (gi.uri && strncmp(gi.uri, "data:", 5) == 0) {
            const char* comma = strchr(gi.uri, ',');
            if (comma) {
                const char* b64 = comma + 1;
                size_t len = strlen(b64);
                size_t sz = len / 4 * 3;
                if (len >= 1 && b64[len - 1] == '=') sz--;
                if (len >= 2 && b64[len - 2] == '=') sz--;
                void* bytes = nullptr;
                if (cgltf_load_buffer_base64(&opt, sz, b64, &bytes) == cgltf_result_success) {
                    im.embedded.assign((uint8_t*)bytes, (uint8_t*)bytes + sz);
                    free(bytes);
                }
            }
        } else if (gi.uri) {
            std::string u = gi.uri;
            std::vector<char> tmp(u.begin(), u.end());
            tmp.push_back(0);
            cgltf_decode_uri(tmp.data());
            im.path = base_dir + tmp.data();
        } else if (gi.buffer_view && gi.buffer_view->buffer->data) {
            const uint8_t* b = (const uint8_t*)gi.buffer_view->buffer->data + gi.buffer_view->offset;
            im.embedded.assign(b, b + gi.buffer_view->size);
        }
        out.images.push_back(im);
    }

    // esqueleto (primeira skin)
    if (data->skins_count > 0) {
        const cgltf_skin& sk = data->skins[0];
        out.has_skin = true;
        for (cgltf_size j = 0; j < sk.joints_count; j++) {
            const cgltf_node* jn = sk.joints[j];
            out.skin.joint_names.push_back(jn->name ? jn->name : "");
            int parent = -1;
            for (cgltf_size k = 0; k < sk.joints_count; k++)
                if (jn->parent == sk.joints[k]) parent = (int)k;
            out.skin.joint_parent.push_back(parent);
        }
        out.skin.inverse_bind.assign(sk.joints_count * 16, 0.f);
        if (sk.inverse_bind_matrices)
            for (cgltf_size j = 0; j < sk.joints_count; j++)
                cgltf_accessor_read_float(sk.inverse_bind_matrices, j, &out.skin.inverse_bind[j * 16], 16);
    }

    // malhas
    float bmin[3] = {1e30f, 1e30f, 1e30f}, bmax[3] = {-1e30f, -1e30f, -1e30f};
    std::map<int, size_t> by_material;

    for (cgltf_size ni = 0; ni < data->nodes_count; ni++) {
        const cgltf_node* node = &data->nodes[ni];
        if (!node->mesh) continue;
        out.source_meshes++;
        float wm[16];
        cgltf_node_transform_world(node, wm);

        for (cgltf_size pi = 0; pi < node->mesh->primitives_count; pi++) {
            const cgltf_primitive& prim = node->mesh->primitives[pi];
            if (prim.type != cgltf_primitive_type_triangles) { out.skipped_prims++; continue; }
            out.source_prims++;

            const cgltf_accessor *apos = nullptr, *anrm = nullptr, *auv = nullptr, *ajt = nullptr, *awt = nullptr;
            for (cgltf_size a = 0; a < prim.attributes_count; a++) {
                const cgltf_attribute& at = prim.attributes[a];
                if (at.index != 0) continue;
                if (at.type == cgltf_attribute_type_position) apos = at.data;
                else if (at.type == cgltf_attribute_type_normal) anrm = at.data;
                else if (at.type == cgltf_attribute_type_texcoord) auv = at.data;
                else if (at.type == cgltf_attribute_type_joints) ajt = at.data;
                else if (at.type == cgltf_attribute_type_weights) awt = at.data;
            }
            if (!apos) continue;

            const bool skinned = node->skin && ajt && awt;
            // malha com esqueleto ignora a transformação do nó (regra do glTF)
            const Xform x = make_xform(skinned ? kIdentity : wm);
            const int mat = prim.material ? (int)(prim.material - data->materials) : -1;

            Primitive* P;
            if (!skinned && merge_static) {
                auto it = by_material.find(mat);
                if (it == by_material.end()) {
                    out.prims.push_back(Primitive());
                    out.prims.back().material = mat;
                    it = by_material.emplace(mat, out.prims.size() - 1).first;
                }
                P = &out.prims[it->second];
            } else {
                out.prims.push_back(Primitive());
                out.prims.back().material = mat;
                out.prims.back().skinned = skinned;
                P = &out.prims.back();
            }

            const uint32_t base = (uint32_t)P->vertices.size();
            for (cgltf_size i = 0; i < apos->count; i++) {
                Vertex v;
                memset(&v, 0, sizeof(v));
                float t[4] = {0, 0, 0, 0};
                cgltf_accessor_read_float(apos, i, t, 4);
                xf_point(x, t, v.pos);
                if (anrm) { cgltf_accessor_read_float(anrm, i, t, 4); xf_normal(x, t, v.nrm); }
                else { v.nrm[1] = 1.f; }
                if (auv) { cgltf_accessor_read_float(auv, i, t, 4); v.uv[0] = t[0]; v.uv[1] = t[1]; }
                if (skinned) {
                    cgltf_uint jt[4] = {0, 0, 0, 0};
                    cgltf_accessor_read_uint(ajt, i, jt, 4);
                    cgltf_accessor_read_float(awt, i, v.weights, 4);
                    for (int k = 0; k < 4; k++) v.joints[k] = (uint8_t)jt[k];
                }
                for (int k = 0; k < 3; k++) {
                    if (v.pos[k] < bmin[k]) bmin[k] = v.pos[k];
                    if (v.pos[k] > bmax[k]) bmax[k] = v.pos[k];
                }
                P->vertices.push_back(v);
            }
            const cgltf_size icount = prim.indices ? prim.indices->count : apos->count;
            for (cgltf_size i = 0; i + 2 < icount; i += 3) {
                uint32_t i0, i1, i2;
                if (prim.indices) {
                    i0 = (uint32_t)cgltf_accessor_read_index(prim.indices, i);
                    i1 = (uint32_t)cgltf_accessor_read_index(prim.indices, i + 1);
                    i2 = (uint32_t)cgltf_accessor_read_index(prim.indices, i + 2);
                } else { i0 = (uint32_t)i; i1 = (uint32_t)i + 1; i2 = (uint32_t)i + 2; }
                if (x.flip) { uint32_t tmp = i1; i1 = i2; i2 = tmp; }
                P->indices.push_back(base + i0);
                P->indices.push_back(base + i1);
                P->indices.push_back(base + i2);
            }
        }
    }
    if (bmin[0] <= bmax[0])
        for (int k = 0; k < 3; k++) { out.bmin[k] = bmin[k]; out.bmax[k] = bmax[k]; }
    cgltf_free(data);
    return true;
}

bool image_info(const Image& img, int& w, int& h) {
    int c;
    if (!img.embedded.empty())
        return stbi_info_from_memory(img.embedded.data(), (int)img.embedded.size(), &w, &h, &c) != 0;
    if (!img.path.empty()) return stbi_info(img.path.c_str(), &w, &h, &c) != 0;
    return false;
}

bool decode_image(const Image& img, Pixels& out) {
    int w, h, c;
    unsigned char* p = nullptr;
    if (!img.embedded.empty())
        p = stbi_load_from_memory(img.embedded.data(), (int)img.embedded.size(), &w, &h, &c, 4);
    else if (!img.path.empty())
        p = stbi_load(img.path.c_str(), &w, &h, &c, 4);
    if (!p) return false;
    out.w = w;
    out.h = h;
    out.rgba.assign(p, p + (size_t)w * h * 4);
    stbi_image_free(p);
    return true;
}

}  // namespace bmod
