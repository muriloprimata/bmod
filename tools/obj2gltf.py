#!/usr/bin/env python3
"""obj2gltf.py - converte OBJ (+MTL) em glTF (.gltf + .bin), sem dependências.

uso:  python3 tools/obj2gltf.py entrada.obj pasta_saida [--zup] [--scale 0.01]
  --zup    o modelo é Z-para-cima (3ds Max, Blender sem eixo Y): gira pra Y-para-cima
  --scale  multiplica as posições (ex.: 0.01 se o modelo está em centímetros)
Copia as texturas do .mtl (map_Kd) pra pasta_saida/textures/.
"""
import json, os, shutil, struct, sys, urllib.parse

def die(msg):
    print("ERRO:", msg); sys.exit(1)

def find_file(base_dir, name):
    name = name.replace("\\", "/").strip()
    p = os.path.join(base_dir, name)
    if os.path.isfile(p):
        return p
    want = os.path.basename(name).lower()          # tenta sem diferenciar maiúscula/minúscula
    for root, _, files in os.walk(base_dir):
        for f in files:
            if f.lower() == want:
                return os.path.join(root, f)
    return None

def parse_mtl(path):
    mats, cur = {}, None
    if not path or not os.path.isfile(path):
        return mats
    for line in open(path, encoding="utf-8", errors="replace"):
        t = line.strip().split(None, 1)
        if len(t) < 2:
            continue
        k, v = t[0].lower(), t[1].strip()
        if k == "newmtl":
            cur = mats.setdefault(v, {"kd": [0.8, 0.8, 0.8], "tex": None, "alpha": 1.0})
        elif cur is not None and k == "kd":
            cur["kd"] = [float(x) for x in v.split()[:3]]
        elif cur is not None and k == "d":
            cur["alpha"] = float(v.split()[0])
        elif cur is not None and k == "map_kd":
            parts = v.split()
            while parts and parts[0].startswith("-"):      # ignora opções tipo -s 1 1 1
                parts = parts[2:] if parts[0] in ("-bm", "-boost", "-clamp", "-blendu", "-blendv", "-cc", "-imfchan", "-mm") else parts[1:]
            cur["tex"] = " ".join(parts) if parts else v
    return mats

def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    zup = "--zup" in sys.argv
    scale = 1.0
    if "--scale" in sys.argv:
        raw = sys.argv[sys.argv.index("--scale") + 1]
        scale = float(raw)
        args = [a for a in args if a != raw]
    if len(args) < 2:
        die("uso: obj2gltf.py entrada.obj pasta_saida [--zup] [--scale N]")
    src, out = args[0], args[1]
    if not os.path.isfile(src):
        die("não achei " + src)
    src_dir = os.path.dirname(os.path.abspath(src))
    os.makedirs(os.path.join(out, "textures"), exist_ok=True)

    V, VT, VN = [], [], []
    groups = {}                      # material -> lista de triângulos
    cur_mat, mtl_file, fid = "(sem material)", None, 0
    for line in open(src, encoding="utf-8", errors="replace"):
        t = line.split()
        if not t or t[0].startswith("#"):
            continue
        k = t[0]
        if k == "v":
            V.append([float(x) for x in t[1:4]])
        elif k == "vt":
            VT.append([float(t[1]), float(t[2]) if len(t) > 2 else 0.0])
        elif k == "vn":
            VN.append([float(x) for x in t[1:4]])
        elif k == "mtllib":
            mtl_file = line.split(None, 1)[1].strip()
        elif k == "usemtl":
            cur_mat = line.split(None, 1)[1].strip()
        elif k == "f":
            idx = []
            for tok in t[1:]:
                p = tok.split("/")
                vi = int(p[0]); vi = vi - 1 if vi > 0 else len(V) + vi
                ti = int(p[1]) if len(p) > 1 and p[1] else 0
                ti = (ti - 1 if ti > 0 else len(VT) + ti) if ti else -1
                ni = int(p[2]) if len(p) > 2 and p[2] else 0
                ni = (ni - 1 if ni > 0 else len(VN) + ni) if ni else -1
                idx.append((vi, ti, ni))
            fid += 1
            for i in range(1, len(idx) - 1):               # triangula em leque
                groups.setdefault(cur_mat, []).append((idx[0], idx[i], idx[i + 1], fid))
    if not V or not groups:
        die("o OBJ não tem vértices ou faces")

    def tp(p):
        x, y, z = p
        if zup:
            x, y, z = x, z, -y
        return [x * scale, y * scale, z * scale]
    def tn(n):
        x, y, z = n
        return [x, z, -y] if zup else [x, y, z]

    mtl_path = find_file(src_dir, mtl_file) if mtl_file else None
    mats = parse_mtl(mtl_path)
    if mtl_file and not mtl_path:
        print("aviso: não achei o .mtl", mtl_file)

    images, textures, materials, primitives = [], [], [], []
    tex_index = {}
    blob = bytearray()
    views, accs = [], []
    def add(arr_bytes, ctype, atype, count, target=None, mm=None):
        while len(blob) % 4: blob.append(0)
        views.append({"buffer": 0, "byteOffset": len(blob), "byteLength": len(arr_bytes), **({"target": target} if target else {})})
        blob.extend(arr_bytes)
        a = {"bufferView": len(views) - 1, "componentType": ctype, "count": count, "type": atype}
        if mm: a["min"], a["max"] = mm
        accs.append(a); return len(accs) - 1

    bmin, bmax = [1e30] * 3, [-1e30] * 3
    for name, tris in groups.items():
        info = mats.get(name, {"kd": [0.8, 0.8, 0.8], "tex": None, "alpha": 1.0})
        mat = {"name": name, "doubleSided": True,
               "pbrMetallicRoughness": {"baseColorFactor": info["kd"] + [info["alpha"]], "metallicFactor": 0.0, "roughnessFactor": 1.0}}
        if info["tex"]:
            tf = find_file(os.path.dirname(mtl_path) if mtl_path else src_dir, info["tex"]) or find_file(src_dir, info["tex"])
            if tf:
                dst_name = os.path.basename(tf)
                if tf not in tex_index:
                    shutil.copy(tf, os.path.join(out, "textures", dst_name))
                    images.append({"uri": "textures/" + urllib.parse.quote(dst_name)})
                    textures.append({"source": len(images) - 1})
                    tex_index[tf] = len(textures) - 1
                mat["pbrMetallicRoughness"]["baseColorTexture"] = {"index": tex_index[tf]}
                mat["pbrMetallicRoughness"]["baseColorFactor"] = [1, 1, 1, info["alpha"]]
            else:
                print("aviso: textura não encontrada:", info["tex"])
        if info["alpha"] < 0.99:
            mat["alphaMode"] = "BLEND"
        materials.append(mat)

        P, N, U, I, seen = [], [], [], [], {}
        for a, b, c, f in tris:
            fn = None
            if min(a[2], b[2], c[2]) < 0:                   # sem normais no arquivo: normal da face
                pa, pb, pc = [tp(V[x[0]]) for x in (a, b, c)]
                u = [pb[i] - pa[i] for i in range(3)]; w = [pc[i] - pa[i] for i in range(3)]
                fn = [u[1]*w[2]-u[2]*w[1], u[2]*w[0]-u[0]*w[2], u[0]*w[1]-u[1]*w[0]]
                l = sum(x*x for x in fn) ** 0.5 or 1.0
                fn = [x / l for x in fn]
            for v in (a, b, c):
                key = (v[0], v[1], v[2], f if fn else 0)
                if key not in seen:
                    seen[key] = len(P)
                    pos = tp(V[v[0]])
                    P.append(pos)
                    N.append(fn if fn else tn(VN[v[2]]))
                    uv = VT[v[1]] if v[1] >= 0 else [0.0, 0.0]
                    U.append([uv[0], 1.0 - uv[1]])
                    for i in range(3):
                        bmin[i] = min(bmin[i], pos[i]); bmax[i] = max(bmax[i], pos[i])
                I.append(seen[key])
        mn = [min(p[i] for p in P) for i in range(3)]; mx = [max(p[i] for p in P) for i in range(3)]
        pa = add(struct.pack("<%df" % (len(P) * 3), *[c for p in P for c in p]), 5126, "VEC3", len(P), 34962, (mn, mx))
        na = add(struct.pack("<%df" % (len(N) * 3), *[c for p in N for c in p]), 5126, "VEC3", len(N), 34962)
        ua = add(struct.pack("<%df" % (len(U) * 2), *[c for p in U for c in p]), 5126, "VEC2", len(U), 34962)
        ia = add(struct.pack("<%dI" % len(I), *I), 5125, "SCALAR", len(I), 34963)
        primitives.append({"attributes": {"POSITION": pa, "NORMAL": na, "TEXCOORD_0": ua}, "indices": ia, "material": len(materials) - 1})

    g = {"asset": {"version": "2.0", "generator": "bmod obj2gltf.py"},
         "scene": 0, "scenes": [{"nodes": [0]}], "nodes": [{"name": "model", "mesh": 0}],
         "meshes": [{"primitives": primitives}], "materials": materials,
         "accessors": accs, "bufferViews": views, "buffers": [{"uri": "scene.bin", "byteLength": len(blob)}]}
    if images:
        g["images"], g["textures"] = images, textures
    open(os.path.join(out, "scene.bin"), "wb").write(bytes(blob))
    json.dump(g, open(os.path.join(out, "scene.gltf"), "w"), indent=1)
    size = [round(bmax[i] - bmin[i], 3) for i in range(3)]
    print("ok: %s/scene.gltf | materiais %d | texturas %d | tamanho (x,y,z) = %s" % (out, len(materials), len(images), size))
    print("dica: um barril deve ter ~0,9 de altura em Y. Se não tiver, use --zup e/ou --scale 0.01")

main()
