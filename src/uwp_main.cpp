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
    float m_ground_y = 0.0f;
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
        if (path.find("gm_construct") != std::string::npos) g_ground_y = model.bmin[1];
        if (path.find("gm_construct") != std::string::npos) {
            float gy = 1e9f;
            for (const auto& pr : model.prims) {
                for (const auto& v : pr.vertices) {
                    float dx = v.pos[0] - 0.0f, dz = v.pos[2] - 8.0f;
                    if (dx*dx + dz*dz < 25.0f && v.pos[1] < gy) gy = v.pos[1];
                }
            }
            if (gy < 1e8f) { m_ground_y = gy; log("chao detectado em y=" + std::to_string(gy)); }
        }
        if (!m_renderer->add_model(model, world, err)) {
            log("GPU falhou: " + err);
            return false;
        }
        return true;
    }

    // matriz do pé de cabra no espaço da câmera: T * Ry * Rx * Rz * S * C(centraliza)
    void apply_vm() {
        float T[16], Ry[16], Rx[16], Rz[16], S[16], C[16], M[16];
        bmod::mat_translate(T, m_vm_off[0], m_vm_off[1], m_vm_off[2]);
        bmod::mat_roty(Ry, m_vm_yaw);
        bmod::mat_rotx(Rx, m_vm_pitch);
        bmod::mat_rotz(Rz, m_vm_roll);
        bmod::mat_scale(S, m_vm_base * m_vm_scale);
        bmod::mat_translate(C, -m_vm_center[0], -m_vm_center[1], -m_vm_center[2]);
        bmod::mat_mul(T, Ry, M);
        bmod::mat_mul(M, Rx, M);
        bmod::mat_mul(M, Rz, M);
        bmod::mat_mul(M, S, M);
        bmod::mat_mul(M, C, M);
        m_renderer->set_viewmodel_world(M);
    }

    void log_vm(const char* why) {
        char buf[256];
        snprintf(buf, sizeof(buf), "VIEWMODEL (%s) off=(%.3f, %.3f, %.3f) yaw=%.3f pitch=%.3f roll=%.3f escala=%.3f",
                 why, m_vm_off[0], m_vm_off[1], m_vm_off[2], m_vm_yaw, m_vm_pitch, m_vm_roll, m_vm_scale);
        log(buf);
    }

    bool load_viewmodel(const std::string& path) {
        bmod::Model model;
        std::string err;
        if (!bmod::load_gltf(path, model, err)) {
            log("viewmodel: nao carregou " + path + ": " + err);
            return false;
        }
        float sz[3];
        for (int i = 0; i < 3; i++) {
            sz[i] = model.bmax[i] - model.bmin[i];
            m_vm_center[i] = 0.5f * (model.bmin[i] + model.bmax[i]);
        }
        float longest = std::max(sz[0], std::max(sz[1], sz[2]));
        if (longest < 1e-6f) { log("viewmodel: modelo vazio"); return false; }
        m_vm_base = 0.55f / longest;  // o maior lado do modelo fica com ~0,55 m
        // se o modelo é "em pé" (eixo Y mais comprido), inclina pra frente
        m_vm_pitch = (sz[1] >= sz[0] && sz[1] >= sz[2]) ? -0.6f : 0.f;
        m_vm_pitch_base = m_vm_pitch;
        if (!m_renderer->add_viewmodel(model, err)) {
            log("viewmodel: GPU falhou: " + err);
            return false;
        }
        char buf[200];
        snprintf(buf, sizeof(buf), "viewmodel ok %s | tamanho %.3f x %.3f x %.3f", path.c_str(), sz[0], sz[1], sz[2]);
        log(buf);
        m_vm_ok = true;
        apply_vm();
        log_vm("inicial");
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
            if (!m_vm_ok) load_viewmodel(r + "crowbar\\scene.gltf");
        }
        if (!map_ok) {
            bmod::Model ground = make_ground();
            m_renderer->add_model(ground, nullptr, err);
            log("sem mapa: usando chao simples");
        }
        {
            std::string perr;
            log("fisica: antes do init");
            if (m_phys.init(perr)) {
                log("fisica: init ok");
                m_phys_ok = true;
                float ground_y = m_ground_y;
                log("fisica: create_ground");
                m_phys.create_ground(ground_y);
                log("fisica: create_player");
                m_phys.create_player(0.0f, ground_y + 1.2f, 8.0f);
                log("fisica: spawn_boxes");
                m_phys.spawn_boxes(12, 0.0f, 8.0f, ground_y);
                std::string berr;
                for (int i = 0; i < 12; i++) m_renderer->add_box_model(berr);
                log("fisica ok");
            } else {
                log("fisica falhou: " + perr);
            }
        }


        m_renderer->set_viewmodel_visible(true);
        // azul escuro = tudo ok | amarelo = sem mapa | vermelho = sem esqueleto
        if (map_ok && skel_ok) m_renderer->set_clear_color(0.10f, 0.13f, 0.18f);
        else if (!skel_ok) m_renderer->set_clear_color(0.45f, 0.10f, 0.10f);
        else m_renderer->set_clear_color(0.40f, 0.35f, 0.10f);

        m_cam.pos[0] = 0.f; m_cam.pos[1] = kEye; m_cam.pos[2] = 8.f;
        m_cam.pitch = 0.f;
        log("controles: LS anda | RS olha | RB corre | LB devagar | Menu = andar/voar | View = ajustar pe de cabra");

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
        const GamepadButtons cur = r.Buttons;
        auto held = [&](GamepadButtons b) { return (cur & b) == b; };
        auto pressed = [&](GamepadButtons b) { return held(b) && (m_prev & b) != b; };
        auto dz = [](double v) { return std::abs(v) < 0.15 ? 0.f : (float)v; };
        float lx = dz(r.LeftThumbstickX), ly = dz(r.LeftThumbstickY);
        float rx = dz(r.RightThumbstickX), ry = dz(r.RightThumbstickY);

        if (pressed(GamepadButtons::Menu)) {
            m_fly = !m_fly;
            if (!m_fly) m_cam.pos[1] = kEye;
            char buf[160];
            snprintf(buf, sizeof(buf), "modo %s | pos=(%.2f, %.2f, %.2f)", m_fly ? "VOAR" : "ANDAR",
                     m_cam.pos[0], m_cam.pos[1], m_cam.pos[2]);
            log(buf);
        }
        if (pressed(GamepadButtons::View)) {
            m_tune = !m_tune;
            log_vm(m_tune ? "ajuste ligado" : "ajuste desligado");
        }

        // olhar
        m_cam.yaw += rx * 2.2f * dt;
        m_cam.pitch += ry * 1.8f * dt;
        if (m_cam.pitch > 1.5f) m_cam.pitch = 1.5f;
        if (m_cam.pitch < -1.5f) m_cam.pitch = -1.5f;

        if (m_phys_ok) {
            float wish[3] = {0, 0, 0};
            float cy = std::cos(m_cam.yaw), sy = std::sin(m_cam.yaw);
            float rgt[3] = {cy, 0.f, sy};
            float fwd[3] = {sy, 0.f, -cy};
            wish[0] = fwd[0] * ly + rgt[0] * lx;
            wish[2] = fwd[2] * ly + rgt[2] * lx;
            float len = std::sqrt(wish[0]*wish[0] + wish[2]*wish[2]);
            if (len > 1e-4f) { wish[0] /= len; wish[2] /= len; }
            bool jump = pressed(GamepadButtons::A);
            m_phys.move_player(dt, wish, jump);
            const auto& boxes = m_phys.boxes();
            for (int i = 0; i < (int)boxes.size() && i < m_renderer->box_model_count(); i++) {
                float w[16];
                float x = boxes[i].pos[0], y = boxes[i].pos[1], z = boxes[i].pos[2];
                float qx = boxes[i].quat[0], qy = boxes[i].quat[1], qz = boxes[i].quat[2], qw = boxes[i].quat[3];
                w[0] = 1 - 2*(qy*qy + qz*qz); w[1] = 2*(qx*qy + qw*qz); w[2] = 2*(qx*qz - qw*qy); w[3] = 0;
                w[4] = 2*(qx*qy - qw*qz); w[5] = 1 - 2*(qx*qx + qz*qz); w[6] = 2*(qy*qz + qw*qx); w[7] = 0;
                w[8] = 2*(qx*qz + qw*qy); w[9] = 2*(qy*qz - qw*qx); w[10] = 1 - 2*(qx*qx + qy*qy); w[11] = 0;
                w[12] = x; w[13] = y; w[14] = z; w[15] = 1;
                m_renderer->set_box_world(i, w);
            }
            const auto& p = m_phys.player();
            m_cam.pos[0] = p.pos[0];
            m_cam.pos[1] = p.pos[1] + 0.9f;
            m_cam.pos[2] = p.pos[2];
        }

        // ajuste do pé de cabra (View liga/desliga)
        if (m_tune && m_vm_ok) {
            bool changed = false;
            auto adj = [&](float& v, float d) { v += d * dt; changed = true; };
            const float mv = 0.4f, rot = 1.2f;
            if (held(GamepadButtons::DPadLeft)) adj(m_vm_off[0], -mv);
            if (held(GamepadButtons::DPadRight)) adj(m_vm_off[0], mv);
            if (held(GamepadButtons::DPadUp)) adj(m_vm_off[1], mv);
            if (held(GamepadButtons::DPadDown)) adj(m_vm_off[1], -mv);
            if (held(GamepadButtons::LeftShoulder)) adj(m_vm_off[2], -mv);
            if (held(GamepadButtons::RightShoulder)) adj(m_vm_off[2], mv);
            if (held(GamepadButtons::A)) adj(m_vm_yaw, rot);
            if (held(GamepadButtons::B)) adj(m_vm_yaw, -rot);
            if (held(GamepadButtons::X)) adj(m_vm_pitch, rot);
            if (held(GamepadButtons::Y)) adj(m_vm_pitch, -rot);
            if (r.LeftTrigger > 0.3) adj(m_vm_roll, -rot);
            if (r.RightTrigger > 0.3) adj(m_vm_roll, rot);
            if (held(GamepadButtons::LeftThumbstick)) { m_vm_scale *= 1.f - 0.8f * dt; changed = true; }
            if (held(GamepadButtons::RightThumbstick)) { m_vm_scale *= 1.f + 0.8f * dt; changed = true; }
            if (changed) {
                apply_vm();
                m_tune_log += dt;
                if (m_tune_log > 1.5f) { m_tune_log = 0.f; log_vm("ajustando"); }
            }
        }
        if (m_phys_ok && r.RightTrigger > 0.5f && !m_tune) {
            float cy = std::cos(m_cam.yaw), sy = std::sin(m_cam.yaw);
            float cp = std::cos(m_cam.pitch), sp = std::sin(m_cam.pitch);
            float dir[3] = {sy * cp, sp, -cy * cp};
            if (m_swing_t <= 0.f) { m_swing_t = 0.25f; }
            m_phys.crowbar_hit(m_cam.pos, dir, 2.0f, 15.0f);
        }

        if (m_swing_t > 0.f) {
            m_swing_t -= dt;
            float k = 1.f - (m_swing_t / 0.25f);
            if (k < 0.f) k = 0.f;
            if (k > 1.f) k = 1.f;
            float ang = std::sin(k * 3.14159f) * 0.9f;
            m_vm_pitch = m_vm_pitch_base - ang;
            apply_vm();
            if (m_swing_t <= 0.f) {
                m_vm_pitch = m_vm_pitch_base;
                apply_vm();
            }
        }

        m_prev = cur;
    }
};

}  // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    CoreApplication::Run(make<App>());
    return 0;
}
