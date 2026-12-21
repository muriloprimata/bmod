#define NOMINMAX
// B mod - app UWP (Xbox Dev Mode): mapa + esqueleto + primeira pessoa com pé de cabra.
#include <unknwn.h>
#include <windows.h>

#include <winrt/Windows.ApplicationModel.Core.h>
#include <winrt/Windows.ApplicationModel.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Gaming.Input.h>
#include <winrt/Windows.Graphics.Display.h>
#include <winrt/Windows.Storage.h>
#include <winrt/Windows.UI.Core.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <memory>
#include <string>

#include "gltf_loader.h"
#include "renderer.h"
#include "physics.h"
#include "physics.h"

using namespace winrt;
using namespace Windows::ApplicationModel::Core;
using namespace Windows::Gaming::Input;
using namespace Windows::Graphics::Display;
using namespace Windows::UI::Core;

namespace {

std::ofstream g_log;
float g_ground_y = 0.0f;
void log(const std::string& s) {
    if (g_log) { g_log << s << "\n"; g_log.flush(); }
}

// chão simples (usado quando o mapa não está no pacote)
bmod::Model make_ground() {
    bmod::Model m;
    bmod::Material mt;
    mt.base_color[0] = 0.35f; mt.base_color[1] = 0.38f; mt.base_color[2] = 0.35f;
    m.materials.push_back(mt);
    bmod::Primitive p;
    p.material = 0;
    const float s = 200.f;
    const float xs[4] = {-s, -s, s, s}, zs[4] = {-s, s, s, -s};
    for (int i = 0; i < 4; i++) {
        bmod::Vertex v = {};
        v.pos[0] = xs[i]; v.pos[2] = zs[i];
        v.nrm[1] = 1.f;
        p.vertices.push_back(v);
    }
    p.indices = {0, 1, 2, 0, 2, 3};
    m.prims.push_back(p);
    return m;
}

struct App : implements<App, IFrameworkViewSource, IFrameworkView> {
    static constexpr float kEye = 1.6f;  // altura dos olhos andando (sem colisão ainda: o chão é y = 0)

    bool m_closed = false;
    bmod::Camera m_cam;
    std::unique_ptr<bmod::Renderer> m_renderer;
    bmod::Physics m_phys;
    bool m_phys_ok = false;
    int m_box_base = 0;
    GamepadButtons m_prev = GamepadButtons::None;
    bool m_fly = false;   // Menu: alterna andar / voar
    bool m_tune = false;  // View: liga/desliga o ajuste do pé de cabra

    // pé de cabra (viewmodel)
    bool m_vm_ok = false;
    float m_vm_off[3] = {0.22f, -0.24f, -0.48f};
    float m_vm_yaw = 0.f, m_vm_pitch = 0.f, m_vm_roll = 0.f, m_vm_scale = 1.f;
    float m_vm_base = 1.f, m_vm_center[3] = {0, 0, 0};
    float m_swing_t = 0.f;
    float m_vm_pitch_base = 0.f;
    bool m_swing_hit = false;
    float m_tune_log = 0.f;

    IFrameworkView CreateView() { return *this; }
    void Initialize(CoreApplicationView const&) {}
    void Load(hstring const&) {}
    void Uninitialize() {}
    void SetWindow(CoreWindow const& window) {
        window.Closed([this](auto&&, auto&&) { m_closed = true; });
    }

    bool load_pack(const std::string& path, const float* world) {
        bmod::Model model;
        std::string err;
        if (!bmod::load_gltf(path, model, err)) {
            log("nao carregou " + path + ": " + err);
            return false;
        }
        size_t tris = 0;
        for (auto& p : model.prims) tris += p.indices.size() / 3;
        log("ok " + path + " | prims " + std::to_string(model.prims.size()) + " | tris " + std::to_string(tris) +
            " | imagens " + std::to_string(model.images.size()));
        if (path.find("gm_construct") != std::string::npos) g_ground_y = 0.0f;
