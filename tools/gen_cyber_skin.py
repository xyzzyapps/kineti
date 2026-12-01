# Generates assets/quake/source/cyber_trooper.gltf sharing CesiumMan's exact
# bone hierarchy and inverseBindMatrices, with a distinct faceted cyber-armor
# mesh + embedded PNG trim texture so models swap cleanly at runtime on the same rig.
import base64
import json
import math
import os
import struct
import zlib

SRC_GLTF = "vendor/ozz_animation-src/media/gltf/khronos/cesium_man.gltf"
OUT_GLTF = "assets/quake/source/cyber_trooper.gltf"


def mat4_mul(a, b):
    r = [0.0] * 16
    for c in range(4):
        for row in range(4):
            r[c * 4 + row] = sum(a[k * 4 + row] * b[c * 4 + k] for k in range(4))
    return r


def mat4_transform_pt(m, p):
    x = m[0] * p[0] + m[4] * p[1] + m[8] * p[2] + m[12]
    y = m[1] * p[0] + m[5] * p[1] + m[9] * p[2] + m[13]
    z = m[2] * p[0] + m[6] * p[1] + m[10] * p[2] + m[14]
    return (x, y, z)


def trs_to_mat4(node):
    if "matrix" in node:
        return list(node["matrix"])
    tx, ty, tz = node.get("translation", [0.0, 0.0, 0.0])
    qx, qy, qz, qw = node.get("rotation", [0.0, 0.0, 0.0, 1.0])
    sx, sy, sz = node.get("scale", [1.0, 1.0, 1.0])
    n = math.sqrt(qx * qx + qy * qy + qz * qz + qw * qw) or 1.0
    qx, qy, qz, qw = qx / n, qy / n, qz / n, qw / n
    xx, yy, zz = qx * qx, qy * qy, qz * qz
    xy, xz, yz = qx * qy, qx * qz, qy * qz
    wx, wy, wz = qw * qx, qw * qy, qw * qz
    return [
        (1 - 2 * (yy + zz)) * sx, (2 * (xy + wz)) * sx, (2 * (xz - wy)) * sx, 0.0,
        (2 * (xy - wz)) * sy, (1 - 2 * (xx + zz)) * sy, (2 * (yz + wx)) * sy, 0.0,
        (2 * (xz + wy)) * sz, (2 * (yz - wx)) * sz, (1 - 2 * (xx + yy)) * sz, 0.0,
        tx, ty, tz, 1.0,
    ]


def make_png(w, h, rgba_bytes):
    def chunk(tag, data):
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)

    raw = b"".join(b"\x00" + rgba_bytes[y * w * 4 : (y + 1) * w * 4] for y in range(h))
    ihdr = struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0)
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr) + chunk(b"IDAT", zlib.compress(raw)) + chunk(b"IEND", b"")


def build_armor_texture():
    w, h = 64, 64
    buf = bytearray(w * h * 4)
    for y in range(h):
        for x in range(w):
            i = (y * w + x) * 4
            # Upper half = dark slate armor with cyan trim; lower-right quadrant = bright visor cyan
            if y < 32 and x < 32:
                edge = (x < 3 or x >= 29 or y < 3 or y >= 29)
                c = (50, 225, 255, 255) if edge else (48, 56, 70, 255)
            elif y < 32 and x >= 32:
                stripe = ((x + y) % 8 < 2)
                c = (255, 145, 40, 255) if stripe else (75, 85, 98, 255)
            else:
                c = (40, 240, 255, 255) if x < 32 else (225, 232, 240, 255)
            buf[i : i + 4] = bytes(c)
    return make_png(w, h, bytes(buf))


def v_sub(a, b):
    return (a[0] - b[0], a[1] - b[1], a[2] - b[2])


def v_add(a, b):
    return (a[0] + b[0], a[1] + b[1], a[2] + b[2])


def v_scale(a, s):
    return (a[0] * s, a[1] * s, a[2] * s)


def v_norm(a):
    l = math.sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]) or 1.0
    return (a[0] / l, a[1] / l, a[2] / l)


def v_cross(a, b):
    return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])


def main():
    os.makedirs(os.path.dirname(OUT_GLTF), exist_ok=True)
    with open(SRC_GLTF, "r", encoding="utf-8") as f:
        src = json.load(f)

    raw_bin = base64.b64decode(src["buffers"][0]["uri"].split(",")[1])
    nodes = src["nodes"]
    skin = src["skins"][0]
    joints = skin["joints"]
    node_to_joint = {nid: ji for ji, nid in enumerate(joints)}

    # Extract original inverseBindMatrices verbatim
    ib_acc = src["accessors"][skin["inverseBindMatrices"]]
    ib_bv = src["bufferViews"][ib_acc["bufferView"]]
    ib_off = ib_bv.get("byteOffset", 0) + ib_acc.get("byteOffset", 0)
    ib_bytes = raw_bin[ib_off : ib_off + ib_acc["count"] * 64]

    # Compute local-to-bind-mesh-space matrix (starting below node 0's Z->Y matrix)
    children_map = {i: list(n.get("children", [])) for i, n in enumerate(nodes)}
    bind_pos = {}

    def walk(nid, parent_mat):
        m = mat4_mul(parent_mat, trs_to_mat4(nodes[nid]))
        bind_pos[nid] = (m[12], m[13], m[14])
        for ch in children_map.get(nid, []):
            walk(ch, m)

    ident = [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1]
    for root_child in children_map.get(0, []):
        if root_child != 1:
            walk(root_child, ident)

    positions = []
    normals = []
    uvs = []
    j_indices = []
    j_weights = []
    indices = []

    def add_box(center, axis_dir, size_x, size_y, size_len, j_a, j_b, uv_rect):
        # Local basis where Z' aligns with axis_dir (default +Z if degenerate)
        z_ax = v_norm(axis_dir) if sum(v * v for v in axis_dir) > 1e-6 else (0.0, 0.0, 1.0)
        up = (1.0, 0.0, 0.0) if abs(z_ax[0]) < 0.85 else (0.0, 1.0, 0.0)
        x_ax = v_norm(v_cross(up, z_ax))
        y_ax = v_cross(z_ax, x_ax)

        u0, v0, u1, v1 = uv_rect
        faces = [
            ((1, 0, 0), [(1, -1, -1), (1, 1, -1), (1, 1, 1), (1, -1, 1)]),
            ((-1, 0, 0), [(-1, 1, -1), (-1, -1, -1), (-1, -1, 1), (-1, 1, 1)]),
            ((0, 1, 0), [(1, 1, -1), (-1, 1, -1), (-1, 1, 1), (1, 1, 1)]),
            ((0, -1, 0), [(-1, -1, -1), (1, -1, -1), (1, -1, 1), (-1, -1, 1)]),
            ((0, 0, 1), [(-1, -1, 1), (1, -1, 1), (1, 1, 1), (-1, 1, 1)]),
            ((0, 0, -1), [(-1, 1, -1), (1, 1, -1), (1, -1, -1), (-1, -1, -1)]),
        ]
        fuv = [(u0, v0), (u1, v0), (u1, v1), (u0, v1)]
        for fn, quad in faces:
            wn = v_add(v_add(v_scale(x_ax, fn[0]), v_scale(y_ax, fn[1])), v_scale(z_ax, fn[2]))
            wn = v_norm(wn)
            base_v = len(positions)
            for k, (lx, ly, lz) in enumerate(quad):
                # Taper armor plates slightly toward top/distal end
                taper = 1.08 if lz > 0 else 0.92
                p = v_add(
                    center,
                    v_add(
                        v_add(v_scale(x_ax, lx * size_x * taper), v_scale(y_ax, ly * size_y * taper)),
                        v_scale(z_ax, lz * size_len),
                    ),
                )
                positions.append(p)
                normals.append(wn)
                uvs.append(fuv[k])
                if j_a == j_b:
                    j_indices.append((j_a, 0, 0, 0))
                    j_weights.append((1.0, 0.0, 0.0, 0.0))
                else:
                    wa = 0.85 if lz < 0 else 0.25
                    j_indices.append((j_a, j_b, 0, 0))
                    j_weights.append((wa, 1.0 - wa, 0.0, 0.0))
            indices.extend([base_v, base_v + 1, base_v + 2, base_v, base_v + 2, base_v + 3])

    # Segment definitions mapping (nodeA, nodeB, rx, ry, uv_quadrant)
    armor_quad = (0.04, 0.04, 0.46, 0.46)
    trim_quad = (0.54, 0.04, 0.96, 0.46)
    visor_quad = (0.04, 0.54, 0.46, 0.96)
    plate_quad = (0.54, 0.54, 0.96, 0.96)

    segments = [
        # Torso / Spine / Chest
        (2, 11, 0.14, 0.11, armor_quad),
        (11, 12, 0.17, 0.13, trim_quad),
        (12, 19, 0.15, 0.12, armor_quad),
        # Left & Right arms (clavicle -> upper arm -> forearm -> hand)
        (12, 13, 0.09, 0.09, trim_quad),
        (13, 14, 0.075, 0.075, armor_quad),
        (14, 15, 0.065, 0.065, plate_quad),
        (12, 16, 0.09, 0.09, trim_quad),
        (16, 17, 0.075, 0.075, armor_quad),
        (17, 18, 0.065, 0.065, plate_quad),
        # Left & Right legs (hip -> knee -> ankle)
        (3, 4, 0.095, 0.095, armor_quad),
        (4, 5, 0.08, 0.08, plate_quad),
        (7, 8, 0.095, 0.095, armor_quad),
        (8, 9, 0.08, 0.08, plate_quad),
    ]

    for a, b, rx, ry, uv in segments:
        pa, pb = bind_pos[a], bind_pos[b]
        d = v_sub(pb, pa)
        dist = math.sqrt(sum(c * c for c in d))
        mid = v_scale(v_add(pa, pb), 0.5)
        add_box(mid, d, rx, ry, max(0.05, dist * 0.52), node_to_joint[a], node_to_joint[b], uv)

    # Cyber helmet + glowing cyan visor at head node 20
    head_p = v_add(bind_pos[20], (0.0, 0.0, 0.08))
    add_box(head_p, (0.0, 0.0, 1.0), 0.13, 0.14, 0.13, node_to_joint[20], node_to_joint[20], armor_quad)
    visor_p = v_add(bind_pos[20], (0.0, -0.11, 0.09))
    add_box(visor_p, (0.0, 0.0, 1.0), 0.11, 0.04, 0.045, node_to_joint[20], node_to_joint[20], visor_quad)

    # Shoulder pauldrons
    add_box(bind_pos[13], (0.0, 0.0, 1.0), 0.10, 0.10, 0.07, node_to_joint[13], node_to_joint[13], trim_quad)
    add_box(bind_pos[16], (0.0, 0.0, 1.0), 0.10, 0.10, 0.07, node_to_joint[16], node_to_joint[16], trim_quad)

    # Boots on feet
    for ankle, toe in [(5, 6), (9, 10)]:
        d = v_sub(bind_pos[toe], bind_pos[ankle])
        mid = v_scale(v_add(bind_pos[ankle], bind_pos[toe]), 0.5)
        add_box(mid, d, 0.075, 0.06, 0.10, node_to_joint[ankle], node_to_joint[toe], plate_quad)

    # Pack binary buffer (aligned to 4 bytes per bufferView)
    blob = bytearray()
    bv_defs = []
    acc_defs = []

    def append_view(raw_data, target=None):
        while len(blob) % 4 != 0:
            blob.append(0)
        off = len(blob)
        blob.extend(raw_data)
        idx = len(bv_defs)
        bv = {"buffer": 0, "byteOffset": off, "byteLength": len(raw_data)}
        if target is not None:
            bv["target"] = target
        bv_defs.append(bv)
        return idx

    pos_bytes = b"".join(struct.pack("<3f", *p) for p in positions)
    nrm_bytes = b"".join(struct.pack("<3f", *n) for n in normals)
    uv_bytes = b"".join(struct.pack("<2f", *u) for u in uvs)
    ji_bytes = b"".join(struct.pack("<4H", *j) for j in j_indices)
    jw_bytes = b"".join(struct.pack("<4f", *w) for w in j_weights)
    idx_bytes = b"".join(struct.pack("<I", i) for i in indices)

    v_pos = append_view(pos_bytes, 34962)
    v_nrm = append_view(nrm_bytes, 34962)
    v_uv = append_view(uv_bytes, 34962)
    v_ji = append_view(ji_bytes, 34962)
    v_jw = append_view(jw_bytes, 34962)
    v_idx = append_view(idx_bytes, 34963)
    v_ib = append_view(ib_bytes)

    pmin = [min(p[c] for p in positions) for c in range(3)]
    pmax = [max(p[c] for p in positions) for c in range(3)]
    vc = len(positions)

    acc_defs = [
        {"bufferView": v_pos, "componentType": 5126, "count": vc, "type": "VEC3", "min": pmin, "max": pmax},
        {"bufferView": v_nrm, "componentType": 5126, "count": vc, "type": "VEC3"},
        {"bufferView": v_uv, "componentType": 5126, "count": vc, "type": "VEC2"},
        {"bufferView": v_ji, "componentType": 5123, "count": vc, "type": "VEC4"},
        {"bufferView": v_jw, "componentType": 5126, "count": vc, "type": "VEC4"},
        {"bufferView": v_idx, "componentType": 5125, "count": len(indices), "type": "SCALAR"},
        {"bufferView": v_ib, "componentType": 5126, "count": len(joints), "type": "MAT4"},
    ]

    png_bytes = build_armor_texture()
    out_doc = {
        "asset": {"version": "2.0", "generator": "kineti_gen_cyber_skin"},
        "scene": 0,
        "scenes": src["scenes"],
        "nodes": src["nodes"],
        "skins": [{"name": "Armature", "skeleton": skin["skeleton"], "joints": joints, "inverseBindMatrices": 6}],
        "meshes": [
            {
                "name": "CyberTrooper",
                "primitives": [
                    {
                        "attributes": {"POSITION": 0, "NORMAL": 1, "TEXCOORD_0": 2, "JOINTS_0": 3, "WEIGHTS_0": 4},
                        "indices": 5,
                        "material": 0,
                    }
                ],
            }
        ],
        "materials": [
            {
                "name": "CyberArmor",
                "pbrMetallicRoughness": {"baseColorTexture": {"index": 0}, "baseColorFactor": [1.0, 1.0, 1.0, 1.0]},
            }
        ],
        "textures": [{"source": 0}],
        "images": [{"uri": "data:image/png;base64," + base64.b64encode(png_bytes).decode("ascii")}],
        "buffers": [{"byteLength": len(blob), "uri": "data:application/octet-stream;base64," + base64.b64encode(blob).decode("ascii")}],
        "bufferViews": bv_defs,
        "accessors": acc_defs,
    }

    with open(OUT_GLTF, "w", encoding="utf-8") as f:
        json.dump(out_doc, f)
    print(f"Wrote {OUT_GLTF}: {vc} verts, {len(indices)//3} tris, {len(png_bytes)} byte PNG")


if __name__ == "__main__":
    main()
