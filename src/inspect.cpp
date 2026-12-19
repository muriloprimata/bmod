// bmod_inspect: confere um .gltf/.glb antes de ele ir pro jogo.
#include <algorithm>
#include <cstdio>
#include <cstring>

#include "gltf_loader.h"

using namespace bmod;

int main(int argc, char** argv) {
    if (argc < 2) {
        printf("uso: %s arquivo.gltf|glb [--decode]\n", argv[0]);
        return 1;
    }
    const bool decode = argc > 2 && !strcmp(argv[2], "--decode");
    Model m;
    std::string err;
    if (!load_gltf(argv[1], m, err)) {
        printf("ERRO: %s\n", err.c_str());
        return 2;
    }
    size_t verts = 0, tris = 0;
    for (const auto& p : m.prims) { verts += p.vertices.size(); tris += p.indices.size() / 3; }

    printf("arquivo: %s\n", argv[1]);
    printf("malhas no arquivo: %zu | primitivas: %zu", m.source_meshes, m.source_prims);
    if (m.skipped_prims) printf(" (+%zu ignoradas, não são triângulos)", m.skipped_prims);
    printf("\nprimitivas depois de juntar por material: %zu\n", m.prims.size());
    printf("vértices: %zu | triângulos: %zu\n", verts, tris);
    printf("tamanho (bbox): %.2f x %.2f x %.2f  (y de %.2f a %.2f)\n",
           m.bmax[0] - m.bmin[0], m.bmax[1] - m.bmin[1], m.bmax[2] - m.bmin[2], m.bmin[1], m.bmax[1]);

    int no_tex = 0;
    for (const auto& mt : m.materials) if (mt.base_color_image < 0) no_tex++;
    printf("materiais: %zu (%d sem textura)\n", m.materials.size(), no_tex);

    struct Info { std::string name; int w, h; };
    std::vector<Info> infos;
    int missing = 0, ok_decode = 0, fail_decode = 0;
    double ram_mb = 0;
    for (size_t i = 0; i < m.images.size(); i++) {
        int w = 0, h = 0;
        std::string label = !m.images[i].path.empty() ? m.images[i].path : "(embutida)";
        if (!image_info(m.images[i], w, h)) { missing++; printf("  imagem ausente/ilegível: %s\n", label.c_str()); continue; }
        ram_mb += (double)w * h * 4 * 1.33 / (1024.0 * 1024.0);
        infos.push_back({label, w, h});
        if (decode) { Pixels px; if (decode_image(m.images[i], px)) ok_decode++; else fail_decode++; }
    }
    printf("imagens: %zu (%d ausentes/ilegíveis)\n", m.images.size(), missing);
    printf("RAM estimada de texturas (RGBA8 + mips): %.0f MB\n", ram_mb);
    std::sort(infos.begin(), infos.end(), [](const Info& a, const Info& b) { return (long)a.w * a.h > (long)b.w * b.h; });
    for (size_t i = 0; i < infos.size() && i < 5; i++) {
        size_t s = infos[i].name.find_last_of('/');
        printf("  %dx%d  %s\n", infos[i].w, infos[i].h, infos[i].name.substr(s == std::string::npos ? 0 : s + 1).c_str());
    }
    if (decode) printf("decodificação completa: %d ok, %d falhas\n", ok_decode, fail_decode);

    if (m.has_skin) {
        printf("esqueleto: %zu ossos\n  ", m.skin.joint_names.size());
        for (size_t i = 0; i < m.skin.joint_names.size(); i++) printf("%s%s", i ? ", " : "", m.skin.joint_names[i].c_str());
        printf("\n");
    }
    return 0;
}
