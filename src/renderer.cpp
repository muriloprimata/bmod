#define NOMINMAX
#include "renderer.h"

#include <d3d11.h>
#include <dxgi1_2.h>
#include <wrl/client.h>

// bytecode gerado no CI por: fxc ... shaders/basic.hlsl  (veja .github/workflows/xbox.yml)
// (precisa vir DEPOIS dos headers do Windows: usa o tipo BYTE)
#include "shader_ps.h"
#include "shader_vs.h"

#include <algorithm>
#include <cmath>
#include <cstring>

using Microsoft::WRL::ComPtr;

namespace bmod {
namespace {

const int kMaxTex = 1024;  // texturas maiores que isso são reduzidas (economiza RAM no Xbox)

// matrizes coluna-major: m[col*4 + row]
void perspective(float* m, float fovy, float aspect, float zn, float zf) {
    memset(m, 0, 16 * sizeof(float));
    float f = 1.f / std::tan(fovy * 0.5f);
    m[0] = f / aspect;
    m[5] = f;
    m[10] = zf / (zn - zf);
    m[11] = -1.f;
    m[14] = zn * zf / (zn - zf);
}

void normalize3(float* v) {
    float l = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (l > 1e-12f) { v[0] /= l; v[1] /= l; v[2] /= l; }
}
void cross3(const float* a, const float* b, float* o) {
    o[0] = a[1] * b[2] - a[2] * b[1];
    o[1] = a[2] * b[0] - a[0] * b[2];
    o[2] = a[0] * b[1] - a[1] * b[0];
}
float dot3(const float* a, const float* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

void look_dir(float* m, const float* eye, const float* f /*frente, normalizada*/) {
    const float up[3] = {0, 1, 0};
    float s[3], u[3];
    cross3(f, up, s);
    normalize3(s);
    cross3(s, f, u);
    memset(m, 0, 16 * sizeof(float));
    m[0] = s[0]; m[4] = s[1]; m[8] = s[2];  m[12] = -dot3(s, eye);
    m[1] = u[0]; m[5] = u[1]; m[9] = u[2];  m[13] = -dot3(u, eye);
    m[2] = -f[0]; m[6] = -f[1]; m[10] = -f[2]; m[14] = dot3(f, eye);
    m[15] = 1.f;
}

struct FrameCB { float viewProj[16]; float sun[4]; float eye[4]; };
struct ObjCB { float world[16]; };
struct MatCB { float color[4]; float flags[4]; };

struct GpuPrim {
    ComPtr<ID3D11Buffer> vb, ib;
    UINT index_count = 0;
    MatCB mat{};
    ID3D11ShaderResourceView* srv = nullptr;  // pertence ao GpuModel
    bool double_sided = false, blend = false;
};
struct GpuModel {
    std::vector<GpuPrim> prims;
    std::vector<ComPtr<ID3D11ShaderResourceView>> srvs;
    float world[16];
};

}  // namespace

struct Renderer::Impl {
    ComPtr<ID3D11Device> dev;
    ComPtr<ID3D11DeviceContext> ctx;
    ComPtr<IDXGISwapChain1> swap;
    ComPtr<ID3D11RenderTargetView> rtv;
    ComPtr<ID3D11DepthStencilView> dsv;
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11PixelShader> ps;
    ComPtr<ID3D11InputLayout> layout;
    ComPtr<ID3D11Buffer> cbFrame, cbObj, cbMat;
    ComPtr<ID3D11SamplerState> sampler;
    ComPtr<ID3D11RasterizerState> rsBack, rsNone;
    ComPtr<ID3D11BlendState> bsAlpha;
    ComPtr<ID3D11DepthStencilState> dsOpaque, dsNoWrite;
    ComPtr<ID3D11ShaderResourceView> white;
    std::vector<GpuModel> models;
    std::vector<GpuModel> viewmodels;  // 0 ou 1
    std::vector<GpuModel> boxes;
    bool vm_visible = true;
    int w = 0, h = 0;
    float clear[4] = {0.1f, 0.13f, 0.18f, 1.f};

    ComPtr<ID3D11Buffer> make_cb(UINT size) {
        D3D11_BUFFER_DESC bd = {};
        bd.ByteWidth = (size + 15) & ~15u;
        bd.Usage = D3D11_USAGE_DEFAULT;
        bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        ComPtr<ID3D11Buffer> b;
        dev->CreateBuffer(&bd, nullptr, &b);
        return b;
    }

    ComPtr<ID3D11ShaderResourceView> make_texture(const Pixels& px) {
        std::vector<uint8_t> data = px.rgba;
        int tw = px.w, th = px.h;
        while (tw > kMaxTex || th > kMaxTex) {  // reduz pela metade (média 2x2)
            int nw = std::max(1, tw / 2), nh = std::max(1, th / 2);
            std::vector<uint8_t> out((size_t)nw * nh * 4);
            for (int y = 0; y < nh; y++)
                for (int x = 0; x < nw; x++)
                    for (int c = 0; c < 4; c++) {
                        int x0 = std::min(x * 2, tw - 1), x1 = std::min(x * 2 + 1, tw - 1);
                        int y0 = std::min(y * 2, th - 1), y1 = std::min(y * 2 + 1, th - 1);
                        int s = data[((size_t)y0 * tw + x0) * 4 + c] + data[((size_t)y0 * tw + x1) * 4 + c] +
                                data[((size_t)y1 * tw + x0) * 4 + c] + data[((size_t)y1 * tw + x1) * 4 + c];
                        out[((size_t)y * nw + x) * 4 + c] = (uint8_t)(s / 4);
                    }
            data.swap(out);
            tw = nw; th = nh;
        }
        D3D11_TEXTURE2D_DESC td = {};
        td.Width = tw; td.Height = th; td.MipLevels = 0; td.ArraySize = 1;
        td.Format = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
        td.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;
        ComPtr<ID3D11Texture2D> tex;
        if (FAILED(dev->CreateTexture2D(&td, nullptr, &tex))) return nullptr;
        ctx->UpdateSubresource(tex.Get(), 0, nullptr, data.data(), tw * 4, 0);
        ComPtr<ID3D11ShaderResourceView> srv;
        if (FAILED(dev->CreateShaderResourceView(tex.Get(), nullptr, &srv))) return nullptr;
        ctx->GenerateMips(srv.Get());
        return srv;
    }

    bool build_model(const Model& m, const float* world, GpuModel& gm, std::string& err);
    void draw_list(std::vector<GpuModel>& list);

    bool make_depth() {
        D3D11_TEXTURE2D_DESC dd = {};
        dd.Width = w; dd.Height = h; dd.MipLevels = 1; dd.ArraySize = 1;
        dd.Format = DXGI_FORMAT_D32_FLOAT;
        dd.SampleDesc.Count = 1;
        dd.BindFlags = D3D11_BIND_DEPTH_STENCIL;
        ComPtr<ID3D11Texture2D> depth;
        if (FAILED(dev->CreateTexture2D(&dd, nullptr, &depth))) return false;
        return SUCCEEDED(dev->CreateDepthStencilView(depth.Get(), nullptr, &dsv));
    }
};

Renderer::Renderer() : d(new Impl()) {}
Renderer::~Renderer() = default;

void Renderer::set_clear_color(float r, float g, float b) { d->clear[0] = r; d->clear[1] = g; d->clear[2] = b; }

bool Renderer::init(void* core_window, int width, int height, std::string& err) {
    d->w = width; d->h = height;
    UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
    D3D_FEATURE_LEVEL fl[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
    if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags, fl, 2, D3D11_SDK_VERSION,
                                 &d->dev, nullptr, &d->ctx))) {
        err = "D3D11CreateDevice falhou";
        return false;
    }
    ComPtr<IDXGIDevice1> dxgiDev;
    ComPtr<IDXGIAdapter> adapter;
    ComPtr<IDXGIFactory2> factory;
    if (FAILED(d->dev.As(&dxgiDev)) || FAILED(dxgiDev->GetAdapter(&adapter)) ||
        FAILED(adapter->GetParent(IID_PPV_ARGS(&factory)))) {
        err = "não achei o DXGI factory";
        return false;
    }
    DXGI_SWAP_CHAIN_DESC1 sd = {};
    sd.Width = width; sd.Height = height;
    sd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.SampleDesc.Count = 1;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.BufferCount = 2;
    sd.Scaling = DXGI_SCALING_NONE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
    if (FAILED(factory->CreateSwapChainForCoreWindow(d->dev.Get(), (IUnknown*)core_window, &sd, nullptr, &d->swap))) {
        err = "CreateSwapChainForCoreWindow falhou";
        return false;
    }
    ComPtr<ID3D11Texture2D> back;
    d->swap->GetBuffer(0, IID_PPV_ARGS(&back));
    D3D11_RENDER_TARGET_VIEW_DESC rd = {};
    rd.Format = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;  // saída em sRGB (cores corretas)
    rd.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
    if (FAILED(d->dev->CreateRenderTargetView(back.Get(), &rd, &d->rtv))) { err = "RTV falhou"; return false; }
    if (!d->make_depth()) { err = "depth falhou"; return false; }

    d->dev->CreateVertexShader(g_vs, sizeof(g_vs), nullptr, &d->vs);
    d->dev->CreatePixelShader(g_ps, sizeof(g_ps), nullptr, &d->ps);
    D3D11_INPUT_ELEMENT_DESC il[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 24, D3D11_INPUT_PER_VERTEX_DATA, 0},
    };
    if (FAILED(d->dev->CreateInputLayout(il, 3, g_vs, sizeof(g_vs), &d->layout))) {
        err = "input layout falhou";
        return false;
    }
    d->cbFrame = d->make_cb(sizeof(FrameCB));
    d->cbObj = d->make_cb(sizeof(ObjCB));
    d->cbMat = d->make_cb(sizeof(MatCB));

    D3D11_SAMPLER_DESC ss = {};
    ss.Filter = D3D11_FILTER_ANISOTROPIC;
    ss.AddressU = ss.AddressV = ss.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
    ss.MaxAnisotropy = 8;
    ss.MaxLOD = D3D11_FLOAT32_MAX;
    ss.ComparisonFunc = D3D11_COMPARISON_NEVER;
    d->dev->CreateSamplerState(&ss, &d->sampler);

    D3D11_RASTERIZER_DESC rs = {};
    rs.FillMode = D3D11_FILL_SOLID;
    rs.CullMode = D3D11_CULL_BACK;
    rs.FrontCounterClockwise = TRUE;  // glTF: triângulos anti-horário
    rs.DepthClipEnable = TRUE;
    d->dev->CreateRasterizerState(&rs, &d->rsBack);
    rs.CullMode = D3D11_CULL_NONE;
    d->dev->CreateRasterizerState(&rs, &d->rsNone);

    D3D11_BLEND_DESC bs = {};
    bs.RenderTarget[0].BlendEnable = TRUE;
    bs.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC_ALPHA;
    bs.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
    bs.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
    bs.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
    bs.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ZERO;
    bs.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
    bs.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    d->dev->CreateBlendState(&bs, &d->bsAlpha);

    D3D11_DEPTH_STENCIL_DESC ds = {};
    ds.DepthEnable = TRUE;
    ds.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
    ds.DepthFunc = D3D11_COMPARISON_LESS;
    d->dev->CreateDepthStencilState(&ds, &d->dsOpaque);
    ds.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
    d->dev->CreateDepthStencilState(&ds, &d->dsNoWrite);

    Pixels one;
    one.w = one.h = 1;
    one.rgba = {255, 255, 255, 255};
    d->white = d->make_texture(one);
    return true;
}

bool Renderer::Impl::build_model(const Model& m, const float* world, GpuModel& gm, std::string& err) {
    static const float kIdent[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    memcpy(gm.world, world ? world : kIdent, sizeof(gm.world));

    gm.srvs.resize(m.images.size());
    for (size_t i = 0; i < m.images.size(); i++) {
        Pixels px;
        if (decode_image(m.images[i], px)) gm.srvs[i] = make_texture(px);
    }
    for (const Primitive& p : m.prims) {
        if (p.vertices.empty() || p.indices.empty()) continue;
        GpuPrim gp;
        D3D11_BUFFER_DESC bd = {};
        D3D11_SUBRESOURCE_DATA sd = {};
        bd.Usage = D3D11_USAGE_IMMUTABLE;
        bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        bd.ByteWidth = (UINT)(p.vertices.size() * sizeof(Vertex));
        sd.pSysMem = p.vertices.data();
        if (FAILED(dev->CreateBuffer(&bd, &sd, &gp.vb))) { err = "vertex buffer falhou"; return false; }
        bd.BindFlags = D3D11_BIND_INDEX_BUFFER;
        bd.ByteWidth = (UINT)(p.indices.size() * sizeof(uint32_t));
        sd.pSysMem = p.indices.data();
        if (FAILED(dev->CreateBuffer(&bd, &sd, &gp.ib))) { err = "index buffer falhou"; return false; }
        gp.index_count = (UINT)p.indices.size();

        gp.mat = MatCB{{1, 1, 1, 1}, {0, 0, 0, 0}};
        ID3D11ShaderResourceView* tex = white.Get();
        if (p.material >= 0 && p.material < (int)m.materials.size()) {
            const Material& mt = m.materials[p.material];
            memcpy(gp.mat.color, mt.base_color, sizeof(gp.mat.color));
            gp.mat.flags[0] = mt.alpha_mask ? 1.f : 0.f;
            gp.mat.flags[1] = mt.alpha_blend ? 1.f : 0.f;
            gp.double_sided = mt.double_sided;
            gp.blend = mt.alpha_blend;
            if (mt.base_color_image >= 0 && gm.srvs[mt.base_color_image]) tex = gm.srvs[mt.base_color_image].Get();
        }
        gp.srv = tex;
        gm.prims.push_back(std::move(gp));
    }
    return true;
}

// desenha uma lista de modelos: passe 0 = opacos, passe 1 = transparentes
void Renderer::Impl::draw_list(std::vector<GpuModel>& list) {
    for (int pass = 0; pass < 2; pass++) {
        if (pass == 0) {
            ctx->OMSetBlendState(nullptr, nullptr, 0xffffffff);
            ctx->OMSetDepthStencilState(dsOpaque.Get(), 0);
        } else {
            ctx->OMSetBlendState(bsAlpha.Get(), nullptr, 0xffffffff);
            ctx->OMSetDepthStencilState(dsNoWrite.Get(), 0);
        }
        for (GpuModel& gm : list) {
            ObjCB oc;
            memcpy(oc.world, gm.world, sizeof(oc.world));
            ctx->UpdateSubresource(cbObj.Get(), 0, nullptr, &oc, 0, 0);
            for (GpuPrim& gp : gm.prims) {
                if (gp.blend != (pass == 1)) continue;
                ctx->RSSetState(gp.double_sided ? rsNone.Get() : rsBack.Get());
                ctx->UpdateSubresource(cbMat.Get(), 0, nullptr, &gp.mat, 0, 0);
                ctx->PSSetShaderResources(0, 1, &gp.srv);
                UINT stride = sizeof(Vertex), offset = 0;
                ID3D11Buffer* vb2 = gp.vb.Get();
                ctx->IASetVertexBuffers(0, 1, &vb2, &stride, &offset);
                ctx->IASetIndexBuffer(gp.ib.Get(), DXGI_FORMAT_R32_UINT, 0);
                ctx->DrawIndexed(gp.index_count, 0, 0);
            }
        }
    }
}

bool Renderer::add_model(const Model& m, const float* world, std::string& err) {
    GpuModel gm;
    if (!d->build_model(m, world, gm, err)) return false;
    d->models.push_back(std::move(gm));
    return true;
}

bool Renderer::add_viewmodel(const Model& m, std::string& err) {
    GpuModel gm;
    if (!d->build_model(m, nullptr, gm, err)) return false;
    d->viewmodels.clear();
    d->viewmodels.push_back(std::move(gm));
    return true;
}

void Renderer::set_viewmodel_world(const float* world) {
    if (!d->viewmodels.empty() && world) memcpy(d->viewmodels[0].world, world, 16 * sizeof(float));
}

bool Renderer::add_box_model(std::string& err) {
    Model m;
    Material mt;
    mt.base_color[0] = 0.85f; mt.base_color[1] = 0.55f; mt.base_color[2] = 0.25f;
    m.materials.push_back(mt);
    Primitive p;
    p.material = 0;
    const float h = 0.3f;
    const float xs[8] = {-h,-h,-h,-h, h,h,h,h};
    const float ys[8] = {-h,-h,h,h, -h,-h,h,h};
    const float zs[8] = {-h,h,-h,h, -h,h,-h,h};
    for (int i = 0; i < 8; i++) {
        Vertex v = {};
        v.pos[0] = xs[i]; v.pos[1] = ys[i]; v.pos[2] = zs[i];
        v.nrm[0] = xs[i]; v.nrm[1] = ys[i]; v.nrm[2] = zs[i];
        p.vertices.push_back(v);
    }
    p.indices = {
        0,1,3, 0,3,2, 4,6,7, 4,7,5, 0,4,5, 0,5,1,
        2,3,7, 2,7,6, 0,2,6, 0,6,4, 1,5,7, 1,7,3
    };
    m.prims.push_back(p);
    if (m_box_base < 0) m_box_base = (int)d->models.size();
    return add_model(m, nullptr, err);
}

void Renderer::set_box_world(int i, const float* world) {
    if (m_box_base >= 0 && i >= 0 && m_box_base + i < (int)d->models.size() && world)
        memcpy(d->models[m_box_base + i].world, world, 16 * sizeof(float));
}

int Renderer::box_model_count() const {
    return m_box_base < 0 ? 0 : (int)d->models.size() - m_box_base;
}

void Renderer::set_viewmodel_visible(bool v) { d->vm_visible = v; }

void Renderer::render(const Camera& cam) {
    Impl& s = *d;
    float f[3] = {std::sin(cam.yaw) * std::cos(cam.pitch), std::sin(cam.pitch), -std::cos(cam.yaw) * std::cos(cam.pitch)};
    float view[16], proj[16];
    look_dir(view, cam.pos, f);
    perspective(proj, 1.15f, (float)s.w / (float)s.h, 0.1f, 3000.f);
    FrameCB fc;
    mat_mul(proj, view, fc.viewProj);
    float sun[4] = {-0.4f, -0.8f, -0.45f, 0};
    normalize3(sun);
    memcpy(fc.sun, sun, sizeof(sun));
    fc.eye[0] = cam.pos[0]; fc.eye[1] = cam.pos[1]; fc.eye[2] = cam.pos[2]; fc.eye[3] = 1;
    s.ctx->UpdateSubresource(s.cbFrame.Get(), 0, nullptr, &fc, 0, 0);

    ID3D11RenderTargetView* rtv = s.rtv.Get();
    s.ctx->OMSetRenderTargets(1, &rtv, s.dsv.Get());
    s.ctx->ClearRenderTargetView(s.rtv.Get(), s.clear);
    s.ctx->ClearDepthStencilView(s.dsv.Get(), D3D11_CLEAR_DEPTH, 1.f, 0);
    D3D11_VIEWPORT vp = {0, 0, (float)s.w, (float)s.h, 0.f, 1.f};
    s.ctx->RSSetViewports(1, &vp);
    s.ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    s.ctx->IASetInputLayout(s.layout.Get());
    s.ctx->VSSetShader(s.vs.Get(), nullptr, 0);
    s.ctx->PSSetShader(s.ps.Get(), nullptr, 0);
    ID3D11Buffer* cbs[3] = {s.cbFrame.Get(), s.cbObj.Get(), s.cbMat.Get()};
    s.ctx->VSSetConstantBuffers(0, 3, cbs);
    s.ctx->PSSetConstantBuffers(0, 3, cbs);
    ID3D11SamplerState* smp = s.sampler.Get();
    s.ctx->PSSetSamplers(0, 1, &smp);

    s.draw_list(s.models);

    // viewmodel: limpa o depth (nunca some dentro de parede) e desenha no espaço da câmera
    if (s.vm_visible && !s.viewmodels.empty()) {
        s.ctx->ClearDepthStencilView(s.dsv.Get(), D3D11_CLEAR_DEPTH, 1.f, 0);
        float vproj[16];
        perspective(vproj, 0.95f, (float)s.w / (float)s.h, 0.02f, 10.f);
        FrameCB vc;
        memcpy(vc.viewProj, vproj, sizeof(vproj));
        // a luz continua vindo do mesmo lugar do mundo: gira ela pro espaço da câmera
        vc.sun[0] = view[0] * sun[0] + view[4] * sun[1] + view[8] * sun[2];
        vc.sun[1] = view[1] * sun[0] + view[5] * sun[1] + view[9] * sun[2];
        vc.sun[2] = view[2] * sun[0] + view[6] * sun[1] + view[10] * sun[2];
        vc.sun[3] = 0;
        vc.eye[0] = vc.eye[1] = vc.eye[2] = 0; vc.eye[3] = 1;
        s.ctx->UpdateSubresource(s.cbFrame.Get(), 0, nullptr, &vc, 0, 0);
        s.draw_list(s.viewmodels);
    }
    s.swap->Present(1, 0);
}

}  // namespace bmod
