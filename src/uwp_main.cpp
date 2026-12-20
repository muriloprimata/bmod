// B mod - app UWP (Xbox Dev Mode): carrega o mapa e o esqueleto e deixa voar com o controle.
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

#include <chrono>
#include <cmath>
#include <fstream>
#include <memory>
#include <string>

#include "gltf_loader.h"
#include "renderer.h"

using namespace winrt;
using namespace Windows::ApplicationModel::Core;
using namespace Windows::Gaming::Input;
using namespace Windows::Graphics::Display;
using namespace Windows::UI::Core;

namespace {

std::ofstream g_log;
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
    bool m_closed = false;
    bmod::Camera m_cam;
    std::unique_ptr<bmod::Renderer> m_renderer;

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
        if (!m_renderer->add_model(model, world, err)) {
            log("GPU falhou: " + err);
            return false;
        }
        return true;
    }

    void Run() {
        CoreWindow window = CoreWindow::GetForCurrentThread();
        window.Activate();
        window.Dispatcher().ProcessEvents(CoreProcessEventsOption::ProcessAllIfPresent);

        std::string local = to_string(Windows::Storage::ApplicationData::Current().LocalFolder().Path());
        std::string install = to_string(Windows::ApplicationModel::Package::Current().InstalledLocation().Path());
        g_log.open(local + "\\log.txt");
        log("B mod iniciou");

        auto b = window.Bounds();
        float dpi = DisplayInformation::GetForCurrentView().LogicalDpi();
        int w = (int)(b.Width * dpi / 96.f + 0.5f), h = (int)(b.Height * dpi / 96.f + 0.5f);
        log("janela " + std::to_string(w) + "x" + std::to_string(h));

        m_renderer = std::make_unique<bmod::Renderer>();
        std::string err;
        if (!m_renderer->init(winrt::get_unknown(window), w, h, err)) {
            log("ERRO init: " + err);
            return;
        }

        // procura o conteudo no pacote (packs\...) e em LocalState (packs\...)
        const std::string roots[2] = {install + "\\packs\\", local + "\\packs\\"};
        bool map_ok = false, skel_ok = false;
        for (const auto& r : roots) {
            if (!map_ok) map_ok = load_pack(r + "gm_construct\\scene.gltf", nullptr);
            if (!skel_ok) skel_ok = load_pack(r + "skeleton_fedora\\skeleton_fedora.glb", nullptr);
        }
        if (!map_ok) {
            bmod::Model ground = make_ground();
            m_renderer->add_model(ground, nullptr, err);
            log("sem mapa: usando chao simples");
        }
        // azul escuro = tudo ok | amarelo = sem mapa | vermelho = sem esqueleto
        bmod::Model crowbar;
        std::string crowbar_err;
        const std::string crowbarPath = install + "\\Textures\\guns\\crowbarfodastico\\scene.gltf";
        if (bmod::load_gltf(crowbarPath, crowbar, crowbar_err)) {
            m_renderer->add_viewmodel(crowbar, crowbar_err);
        } else {
            log("crowbar falhou: " + crowbar_err);
        }
        m_renderer->set_viewmodel_visible(true);

        if (map_ok && skel_ok) m_renderer->set_clear_color(0.10f, 0.13f, 0.18f);
        else if (!skel_ok) m_renderer->set_clear_color(0.45f, 0.10f, 0.10f);
        else m_renderer->set_clear_color(0.40f, 0.35f, 0.10f);

        m_cam.pos[0] = 0.f; m_cam.pos[1] = 3.f; m_cam.pos[2] = 8.f;
        m_cam.pitch = -0.15f;

        auto last = std::chrono::steady_clock::now();
        while (!m_closed) {
            window.Dispatcher().ProcessEvents(CoreProcessEventsOption::ProcessAllIfPresent);
            auto now = std::chrono::steady_clock::now();
            float dt = std::chrono::duration<float>(now - last).count();
            last = now;
            if (dt > 0.1f) dt = 0.1f;
            update(dt);
            m_renderer->render(m_cam);
        }
    }

    void update(float dt) {
        auto pads = Gamepad::Gamepads();
        if (pads.Size() == 0) return;
        GamepadReading r = pads.GetAt(0).GetCurrentReading();
        auto dz = [](double v) { return std::abs(v) < 0.15 ? 0.f : (float)v; };
        float lx = dz(r.LeftThumbstickX), ly = dz(r.LeftThumbstickY);
        float rx = dz(r.RightThumbstickX), ry = dz(r.RightThumbstickY);
        bool fast = (r.Buttons & GamepadButtons::RightShoulder) == GamepadButtons::RightShoulder;
        bool slow = (r.Buttons & GamepadButtons::LeftShoulder) == GamepadButtons::LeftShoulder;
        float speed = 8.f * (fast ? 5.f : 1.f) * (slow ? 0.25f : 1.f);

        m_cam.yaw += rx * 2.2f * dt;
        m_cam.pitch += ry * 1.8f * dt;
        if (m_cam.pitch > 1.5f) m_cam.pitch = 1.5f;
        if (m_cam.pitch < -1.5f) m_cam.pitch = -1.5f;

        float cy = std::cos(m_cam.yaw), sy = std::sin(m_cam.yaw);
        float cp = std::cos(m_cam.pitch), sp = std::sin(m_cam.pitch);
        float fwd[3] = {sy * cp, sp, -cy * cp};
        float rgt[3] = {cy, 0.f, sy};
        for (int i = 0; i < 3; i++) m_cam.pos[i] += (fwd[i] * ly + rgt[i] * lx) * speed * dt;
        m_cam.pos[1] += ((float)r.RightTrigger - (float)r.LeftTrigger) * speed * dt;
    }
};

}  // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    CoreApplication::Run(make<App>());
    return 0;
}
