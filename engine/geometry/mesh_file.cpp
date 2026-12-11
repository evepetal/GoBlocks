// Reading OBJ and glTF files into a Mesh. See mesh_file.hpp.
//
// Both readers turn the file into a list of triangles, each corner with its
// own position, normal and colour (add_triangle), and finish() centres the
// result on its bounding box. Corners are not shared between triangles:
// simpler, and the meshes this is for are small (the documented limit is
// 20,000 triangles).
#include "mesh_file.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <map>
#include <mutex>
#include <sstream>
#include <vector>

#include "cframe_math.hpp"

// cgltf is one header; its code is compiled here, the only file that uses it.
#define CGLTF_IMPLEMENTATION
#include "cgltf.h"

namespace goblocks::geometry {

namespace {

// Refuse files past this many triangles, so a broken or hostile file cannot
// ask for gigabytes. 100 times the documented limit.
constexpr size_t kMaxTriangles = 2'000'000;

bool finite(Vector3 v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }

// Unit length, or zero when v has no usable length.
Vector3 unit(Vector3 v) {
    const float len = std::sqrt(dot(v, v));
    if (!(len > 1e-20f) || !std::isfinite(len)) return {};
    return {v.x / len, v.y / len, v.z / len};
}

// Appends one triangle. uvs may be null (the corners have none), and then
// they get (0, 0). normals may be null (the file has none), and then
// the face's own normal is used; so is it for a corner whose normal is
// unusable. A triangle with no area, or with a non-finite corner, is
// skipped: it draws nothing and would only upset collision hulls.
void add_triangle(Mesh& m, const std::array<Vector3, 3>& p, const std::array<Vector3, 3>* normals,
                  const std::array<Color3, 3>& c, const std::array<Vector2, 3>* uvs = nullptr) {
    if (!finite(p[0]) || !finite(p[1]) || !finite(p[2])) return;
    const Vector3 face = unit(cross(p[1] - p[0], p[2] - p[0]));
    if (dot(face, face) == 0) return;
    for (int i = 0; i < 3; ++i) {
        Vector3 n = normals ? unit((*normals)[i]) : face;
        if (dot(n, n) == 0) n = face;
        m.indices.push_back(uint32_t(m.positions.size()));
        m.positions.push_back(p[i]);
        m.normals.push_back(n);
        m.colors.push_back(c[i]);
        m.uvs.push_back(uvs ? (*uvs)[i] : Vector2{});
    }
}

// Moves the mesh so its bounding box is centred on the origin.
std::shared_ptr<const MeshFile> finish(Mesh mesh, const std::string& path, std::string* error) {
    if (mesh.positions.empty()) {
        *error = path + " has no triangles.";
        return nullptr;
    }
    Vector3 lo = mesh.positions[0], hi = lo;
    for (const Vector3& p : mesh.positions) {
        lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
        hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
    }
    const Vector3 centre{(lo.x + hi.x) / 2, (lo.y + hi.y) / 2, (lo.z + hi.z) / 2};
    for (Vector3& p : mesh.positions) p = p - centre;
    auto out = std::make_shared<MeshFile>();
    out->mesh = std::move(mesh);
    out->size = hi - lo;
    return out;
}

std::string lower_extension(const std::string& path) {
    const size_t dot_at = path.find_last_of('.');
    const size_t slash_at = path.find_last_of("/\\");
    if (dot_at == std::string::npos || (slash_at != std::string::npos && dot_at < slash_at)) return "";
    std::string ext = path.substr(dot_at);
    for (char& ch : ext) ch = char(std::tolower(static_cast<unsigned char>(ch)));
    return ext;
}

// ---- OBJ ---------------------------------------------------------------
//
// The plain-text format: one record per line. Read here:
//   v x y z [r g b]   a position, with an optional colour (a common extension)
//   vn x y z          a normal
//   vt u v            texture coordinates, v up the image (flipped when read)
//   f a b c ...       a polygon; each corner is v, v/vt, v/vt/vn or v//vn,
//                     counted from 1, or from the end when negative
// Groups, materials and smoothing are ignored.

// One number of a face corner ("12", "-3", or "" when left out). Returns
// the 0-based index into a list of `count` items, or -1 when absent, or
// -2 when it is out of range.
long obj_index(const std::string& text, size_t count) {
    if (text.empty()) return -1;
    char* end = nullptr;
    const long v = std::strtol(text.c_str(), &end, 10);
    if (*end != '\0' || v == 0) return -2;
    const long i = v > 0 ? v - 1 : long(count) + v;
    return i >= 0 && size_t(i) < count ? i : -2;
}

std::shared_ptr<const MeshFile> load_obj(const std::string& path, std::string* error) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        *error = "Could not read " + path + ".";
        return nullptr;
    }
    std::vector<Vector3> positions, normals;
    std::vector<Color3> colors;
    std::vector<Vector2> uvs;
    Mesh mesh;
    std::string line;
    int line_number = 0;
    while (std::getline(in, line)) {
        ++line_number;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::istringstream words(line);
        std::string kind;
        words >> kind;
        if (kind == "v") {
            Vector3 p;
            Color3 c{1, 1, 1};
            words >> p.x >> p.y >> p.z;
            if (!words) {
                *error = path + " line " + std::to_string(line_number) + ": a position needs three numbers.";
                return nullptr;
            }
            float r, g, b;
            if (words >> r >> g >> b) c = {r, g, b};
            positions.push_back(p);
            colors.push_back(c);
        } else if (kind == "vt") {
            Vector2 t;
            words >> t.x >> t.y;
            uvs.push_back({t.x, 1 - t.y});  // OBJ counts v from the bottom
        } else if (kind == "vn") {
            Vector3 n;
            words >> n.x >> n.y >> n.z;
            normals.push_back(n);
        } else if (kind == "f") {
            struct Corner {
                long v, vt, vn;
            };
            std::vector<Corner> corners;
            std::string token;
            while (words >> token) {
                // Split "v/vt/vn" at the slashes.
                const size_t s1 = token.find('/');
                const size_t s2 = s1 == std::string::npos ? std::string::npos : token.find('/', s1 + 1);
                const long v = obj_index(token.substr(0, s1), positions.size());
                const long vn = s2 == std::string::npos ? -1 : obj_index(token.substr(s2 + 1), normals.size());
                const long vt = s1 == std::string::npos ? -1 : obj_index(token.substr(s1 + 1, s2 - s1 - 1), uvs.size());
                if (v < 0 || vn == -2 || vt == -2) {
                    *error = path + " line " + std::to_string(line_number) + ": a face uses a corner that does not exist.";
                    return nullptr;
                }
                corners.push_back({v, vt, vn});
            }
            // A polygon becomes a fan of triangles around its first corner.
            for (size_t i = 2; i < corners.size(); ++i) {
                const Corner tri[3] = {corners[0], corners[i - 1], corners[i]};
                std::array<Vector3, 3> p, n;
                std::array<Color3, 3> c;
                std::array<Vector2, 3> t;
                bool has_normals = true, has_uvs = true;
                for (int k = 0; k < 3; ++k) {
                    p[k] = positions[size_t(tri[k].v)];
                    c[k] = colors[size_t(tri[k].v)];
                    if (tri[k].vn < 0) has_normals = false;
                    else n[k] = normals[size_t(tri[k].vn)];
                    if (tri[k].vt < 0) has_uvs = false;
                    else t[k] = uvs[size_t(tri[k].vt)];
                }
                add_triangle(mesh, p, has_normals ? &n : nullptr, c, has_uvs ? &t : nullptr);
            }
            if (mesh.triangle_count() > kMaxTriangles) {
                *error = path + " has more than " + std::to_string(kMaxTriangles) + " triangles.";
                return nullptr;
            }
        }
    }
    return finish(std::move(mesh), path, error);
}

// ---- glTF --------------------------------------------------------------
//
// cgltf reads the file (JSON .gltf with its buffers, or binary .glb) and
// checks it; this walks the default scene's nodes and copies out every
// triangle primitive, moved by its node's transform.

std::string gltf_problem(cgltf_result r) {
    switch (r) {
        case cgltf_result_file_not_found: return "the file or one of its buffers was not found";
        case cgltf_result_io_error: return "it could not be read";
        case cgltf_result_out_of_memory: return "it is too big";
        case cgltf_result_unknown_format: return "it is not a glTF file";
        case cgltf_result_invalid_gltf: return "it is not valid glTF";
        default: return "it is damaged";
    }
}

// Every number of an accessor, as floats: count * components of them.
std::vector<float> unpack(const cgltf_accessor* a) {
    std::vector<float> out(a->count * cgltf_num_components(a->type));
    cgltf_accessor_unpack_floats(a, out.data(), out.size());
    return out;
}

const cgltf_accessor* attribute(const cgltf_primitive& prim, cgltf_attribute_type type) {
    for (cgltf_size i = 0; i < prim.attributes_count; ++i)
        if (prim.attributes[i].type == type && prim.attributes[i].index == 0) return prim.attributes[i].data;
    return nullptr;
}

// Adds one node's mesh, moved by the node's world transform.
bool add_gltf_mesh(Mesh& out, const cgltf_node& node, const std::string& path, std::string* error) {
    float m[16];  // column-major: x' = m[0] x + m[4] y + m[8] z + m[12]
    cgltf_node_transform_world(&node, m);
    auto place = [&](Vector3 p) {
        return Vector3{m[0] * p.x + m[4] * p.y + m[8] * p.z + m[12], m[1] * p.x + m[5] * p.y + m[9] * p.z + m[13],
                       m[2] * p.x + m[6] * p.y + m[10] * p.z + m[14]};
    };
    // Normals turn by the inverse transpose of the 3x3 part, so they stay
    // at right angles to a surface that was stretched. Up to a scale (which
    // unit() removes) that is the cofactor matrix: its columns are the
    // cross products of the matrix's columns taken in pairs.
    const Vector3 c0{m[0], m[1], m[2]}, c1{m[4], m[5], m[6]}, c2{m[8], m[9], m[10]};
    const Vector3 k0 = cross(c1, c2), k1 = cross(c2, c0), k2 = cross(c0, c1);
    auto turn = [&](Vector3 n) {
        return Vector3{k0.x * n.x + k1.x * n.y + k2.x * n.z, k0.y * n.x + k1.y * n.y + k2.y * n.z,
                       k0.z * n.x + k1.z * n.y + k2.z * n.z};
    };
    // A mirroring transform turns triangles inside out: swap two corners back.
    const bool mirrored = dot(c0, k0) < 0;

    const cgltf_mesh& mesh = *node.mesh;
    for (cgltf_size pi = 0; pi < mesh.primitives_count; ++pi) {
        const cgltf_primitive& prim = mesh.primitives[pi];
        if (prim.type != cgltf_primitive_type_triangles) continue;  // points, lines, strips: not drawn
        const cgltf_accessor* pos_a = attribute(prim, cgltf_attribute_type_position);
        if (!pos_a || pos_a->type != cgltf_type_vec3) continue;
        const cgltf_accessor* nrm_a = attribute(prim, cgltf_attribute_type_normal);
        const cgltf_accessor* col_a = attribute(prim, cgltf_attribute_type_color);
        const cgltf_accessor* uv_a = attribute(prim, cgltf_attribute_type_texcoord);  // the first set
        if (uv_a && (uv_a->type != cgltf_type_vec2 || uv_a->count != pos_a->count)) uv_a = nullptr;
        if (nrm_a && (nrm_a->type != cgltf_type_vec3 || nrm_a->count != pos_a->count)) nrm_a = nullptr;
        if (col_a && ((col_a->type != cgltf_type_vec3 && col_a->type != cgltf_type_vec4) || col_a->count != pos_a->count))
            col_a = nullptr;

        const std::vector<float> pos = unpack(pos_a);
        const std::vector<float> nrm = nrm_a ? unpack(nrm_a) : std::vector<float>{};
        const std::vector<float> col = col_a ? unpack(col_a) : std::vector<float>{};
        const std::vector<float> uv = uv_a ? unpack(uv_a) : std::vector<float>{};  // glTF's v already runs down
        const size_t col_stride = col_a ? cgltf_num_components(col_a->type) : 0;
        Color3 tint{1, 1, 1};
        if (prim.material && prim.material->has_pbr_metallic_roughness) {
            const float* f = prim.material->pbr_metallic_roughness.base_color_factor;
            tint = {f[0], f[1], f[2]};
        }

        const size_t corners = prim.indices ? prim.indices->count : pos_a->count;
        if (out.triangle_count() + corners / 3 > kMaxTriangles) {
            *error = path + " has more than " + std::to_string(kMaxTriangles) + " triangles.";
            return false;
        }
        for (size_t t = 0; t + 2 < corners; t += 3) {
            std::array<Vector3, 3> p, n;
            std::array<Color3, 3> c;
            std::array<Vector2, 3> tc;
            bool ok = true;
            for (int k = 0; k < 3; ++k) {
                const size_t corner = t + size_t(mirrored && k > 0 ? 3 - k : k);
                const size_t v = prim.indices ? cgltf_accessor_read_index(prim.indices, corner) : corner;
                if (v >= pos_a->count) {
                    ok = false;
                    break;
                }
                p[k] = place({pos[v * 3], pos[v * 3 + 1], pos[v * 3 + 2]});
                if (nrm_a) n[k] = turn({nrm[v * 3], nrm[v * 3 + 1], nrm[v * 3 + 2]});
                c[k] = tint;
                if (uv_a) tc[k] = {uv[v * 2], uv[v * 2 + 1]};
                if (col_a) c[k] = {tint.r * col[v * col_stride], tint.g * col[v * col_stride + 1],
                                   tint.b * col[v * col_stride + 2]};
            }
            if (ok) add_triangle(out, p, nrm_a ? &n : nullptr, c, uv_a ? &tc : nullptr);
        }
    }
    return true;
}

std::shared_ptr<const MeshFile> load_gltf(const std::string& path, std::string* error) {
    cgltf_options options{};
    cgltf_data* raw = nullptr;
    cgltf_result r = cgltf_parse_file(&options, path.c_str(), &raw);
    std::unique_ptr<cgltf_data, void (*)(cgltf_data*)> data(raw, cgltf_free);
    if (r == cgltf_result_success) r = cgltf_load_buffers(&options, data.get(), path.c_str());
    if (r == cgltf_result_success) r = cgltf_validate(data.get());
    if (r != cgltf_result_success) {
        *error = "Could not read " + path + ": " + gltf_problem(r) + ".";
        return nullptr;
    }

    // The nodes to draw: the default scene's (or the first scene's) trees,
    // or every top-level node when the file names no scene.
    std::vector<const cgltf_node*> stack;
    const cgltf_scene* scene = data->scene ? data->scene : data->scenes_count ? &data->scenes[0] : nullptr;
    if (scene) {
        for (cgltf_size i = 0; i < scene->nodes_count; ++i) stack.push_back(scene->nodes[i]);
    } else {
        for (cgltf_size i = 0; i < data->nodes_count; ++i)
            if (!data->nodes[i].parent) stack.push_back(&data->nodes[i]);
    }
    Mesh mesh;
    // cgltf_validate refuses node cycles, so this walk ends; the cap is a
    // second guard against a file that lists one node many times.
    size_t visited = 0;
    while (!stack.empty() && ++visited <= data->nodes_count * 4 + 16) {
        const cgltf_node* node = stack.back();
        stack.pop_back();
        if (node->mesh && !add_gltf_mesh(mesh, *node, path, error)) return nullptr;
        for (cgltf_size i = 0; i < node->children_count; ++i) stack.push_back(node->children[i]);
    }
    return finish(std::move(mesh), path, error);
}

}  // namespace

std::shared_ptr<const MeshFile> load_mesh_file(const std::string& path, std::string* error) {
    std::string ignored;
    if (!error) error = &ignored;
    error->clear();
    const std::string ext = lower_extension(path);
    if (ext == ".obj") return load_obj(path, error);
    if (ext == ".gltf" || ext == ".glb") return load_gltf(path, error);
    *error = "Cannot import " + path + ": only .obj, .gltf and .glb meshes are supported.";
    return nullptr;
}

std::string mesh_file_path(const std::string& content) {
    // The same rule as ImageLabel images (engine/gui/images.cpp).
    if (content.empty()) return "";
    if (content.rfind("file://", 0) == 0) return content.substr(7);
    if (content.find("://") != std::string::npos) return "";
    return content;
}

std::shared_ptr<const MeshFile> find_mesh_file(const std::string& content) {
    static std::mutex mutex;
    static std::map<std::string, std::shared_ptr<const MeshFile>> loaded;  // null: failed before
    const std::string path = mesh_file_path(content);
    if (path.empty()) return nullptr;
    std::lock_guard lock(mutex);
    auto it = loaded.find(path);
    if (it != loaded.end()) return it->second;
    std::string error;
    auto file = load_mesh_file(path, &error);
    loaded[path] = file;
    return file;
}

}  // namespace goblocks::geometry
