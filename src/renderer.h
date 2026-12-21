#pragma once
#include <cmath>
#include <cstring>
#include <memory>
#include <string>

#include "gltf_loader.h"

namespace bmod {

struct Camera {
    float pos[3] = {0, 3, 6};
    float yaw = 0.f;    // 0 = olhando pra -Z
    float pitch = 0.f;  // + olha pra cima
};

// matrizes 4x4 coluna-major: m[col*4 + row]
inline void mat_identity(float* m) {
    memset(m, 0, 16 * sizeof(float));
    m[0] = m[5] = m[10] = m[15] = 1.f;
}
inline void mat_mul(const float* a, const float* b, float* o) {  // o = a * b (pode repetir a ou b em o)
    float t[16];
    for (int c = 0; c < 4; c++)
        for (int r = 0; r < 4; r++) {
            float s = 0;
            for (int k = 0; k < 4; k++) s += a[k * 4 + r] * b[c * 4 + k];
            t[c * 4 + r] = s;
        }
    memcpy(o, t, sizeof(t));
}
inline void mat_translate(float* m, float x, float y, float z) { mat_identity(m); m[12] = x; m[13] = y; m[14] = z; }
inline void mat_scale(float* m, float s) { mat_identity(m); m[0] = m[5] = m[10] = s; }
inline void mat_rotx(float* m, float a) { mat_identity(m); float c = std::cos(a), s = std::sin(a); m[5] = c; m[9] = -s; m[6] = s; m[10] = c; }
inline void mat_roty(float* m, float a) { mat_identity(m); float c = std::cos(a), s = std::sin(a); m[0] = c; m[8] = s; m[2] = -s; m[10] = c; }
inline void mat_rotz(float* m, float a) { mat_identity(m); float c = std::cos(a), s = std::sin(a); m[0] = c; m[4] = -s; m[1] = s; m[5] = c; }

class Renderer {
public:
    Renderer();
    ~Renderer();

    // core_window = ponteiro IUnknown do CoreWindow (UWP). width/height em pixels.
    bool init(void* core_window, int width, int height, std::string& err);

    // Sobe o modelo pra GPU. world = matriz 4x4 coluna-major (nullptr = identidade).
    bool add_model(const Model& m, const float* world, std::string& err);

    // Viewmodel (arma na mão): desenhado por cima de tudo, no espaço da câmera
    // (+X direita, +Y cima, -Z frente). Só existe um; chamar de novo troca o anterior.
    bool add_viewmodel(const Model& m, std::string& err);
    void set_viewmodel_world(const float* world);  // matriz no espaço da câmera
    void set_viewmodel_visible(bool v);

    bool add_box_model(std::string& err);
    void set_box_world(int i, const float* world);
    int box_model_count() const;

    void set_clear_color(float r, float g, float b);
    void render(const Camera& cam);

private:
    int m_box_base = -1;
    struct Impl;
    std::unique_ptr<Impl> d;
};

}  // namespace bmod
