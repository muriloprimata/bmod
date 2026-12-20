#pragma once
#include <memory>
#include <string>

#include "gltf_loader.h"

namespace bmod {

struct Camera {
    float pos[3] = {0, 3, 6};
    float yaw = 0.f;    // 0 = olhando pra -Z
    float pitch = 0.f;  // + olha pra cima
};

class Renderer {
public:
    Renderer();
    ~Renderer();

    // core_window = ponteiro IUnknown do CoreWindow (UWP). width/height em pixels.
    bool init(void* core_window, int width, int height, std::string& err);

    // Sobe o modelo pra GPU. world = matriz 4x4 coluna-major (nullptr = identidade).
    bool add_model(const Model& m, const float* world, std::string& err);

    void set_clear_color(float r, float g, float b);
    void render(const Camera& cam);
    bool add_viewmodel(const Model& m, std::string& err);
    void set_viewmodel_visible(bool v);
    bool add_viewmodel(const Model& m, std::string& err);
    void set_viewmodel_visible(bool v);

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

}  // namespace bmod
