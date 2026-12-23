// Convert one local FBX into the subset read by models/gltf.gd.
#include <ufbx.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include <stdexcept>
#include <vector>

#ifdef _WIN32
using PathChar = wchar_t;
static FILE *open_input(const PathChar *path) { return _wfopen(path,L"rb"); }
static FILE *create_output(const PathChar *path) { return _wfopen(path,L"wbx"); }
#else
using PathChar = char;
static FILE *open_input(const PathChar *path) { return std::fopen(path,"rb"); }
static FILE *create_output(const PathChar *path) { return std::fopen(path,"wbx"); }
#endif

using json = nlohmann::json;
using Floats = std::vector<float>;
using Channels = std::vector<ufbx_blend_channel *>;
constexpr size_t limit = 64 * 1024 * 1024;

static void require(bool ok, const char *reason) {
    if (!ok) throw std::runtime_error(reason);
}

static void append(Floats &dst, ufbx_vec3 v) {
    dst.insert(dst.end(), {float(v.x), float(v.y), float(v.z)});
}

struct Converter {
    json doc;
    std::vector<uint8_t> bin;
    std::vector<Channels> morphs;
    size_t corners = 0, shape_vertices = 0, samples = 0;

    template<class T>
    int accessor(const std::vector<T> &data, int width, bool bounds = false) {
        size_t bytes = data.size() * sizeof(T);
        require(bytes && bin.size() + bytes <= limit, "Empty or oversized FBX buffer");
        auto &views = doc["bufferViews"];
        auto &items = doc["accessors"];
        const char *type = width == 16 ? "MAT4" : width == 4 ? "VEC4" :
                           width == 3 ? "VEC3" : width == 2 ? "VEC2" : "SCALAR";
        json item = {{"type",type}, {"componentType",sizeof(T)==2 ? 5123 : 5126},
                     {"count",data.size()/width}, {"bufferView",views.size()}};
        views.push_back({{"buffer",0}, {"byteOffset",bin.size()}, {"byteLength",bytes}});
        const auto *ptr = reinterpret_cast<const uint8_t *>(data.data());
        bin.insert(bin.end(), ptr, ptr + bytes);
        if (bounds) {
            for (int j = 0; j < width; ++j) {
                T lo = data[j], hi = lo;
                for (size_t i = j; i < data.size(); i += width) {
                    lo = std::min(lo, data[i]);
                    hi = std::max(hi, data[i]);
                }
                item["min"].push_back(lo);
                item["max"].push_back(hi);
            }
        }
        items.push_back(std::move(item));
        return int(items.size()-1);
    }

    void bind(json &node, ufbx_skin_deformer *skin) {
        require(skin->clusters.count && skin->clusters.count <= 256, "Expected 1-256 bones");
        json binding;
        Floats inverse;
        for (auto *cluster : skin->clusters) {
            require(cluster->bone_node, "Missing FBX bone");
            binding["joints"].push_back(cluster->bone_node->typed_id);
            for (int j = 0; j < 4; ++j) {
                append(inverse, cluster->geometry_to_bone.cols[j]);
                inverse.push_back(j == 3 ? 1.f : 0.f);
            }
        }
        binding["inverseBindMatrices"] = accessor(inverse,16);
        node["skin"] = doc["skins"].size();
        doc["skins"].push_back(std::move(binding));
    }

    void geometry(json &node, ufbx_node *src) {
        auto *mesh = src->mesh;
        require(mesh->skin_deformers.count <= 1, "Multiple skins on one mesh");
        auto *skin = mesh->skin_deformers.count ? mesh->skin_deformers[0] : nullptr;
        if (skin) bind(node, skin);
        json out;
        auto &channels = morphs[src->typed_id];
        for (auto *deformer : mesh->blend_deformers) {
            for (auto *ch : deformer->channels) {
                require(ch->target_shape && channels.size() < 64, "Invalid or excess FBX targets");
                channels.push_back(ch);
                out["extras"]["targetNames"].push_back(ch->name.data);
                out["weights"].push_back(ch->weight);
            }
        }
        for (const auto &part : mesh->material_parts) {
            if (!part.num_triangles) continue;
            corners += 3 * part.num_triangles;
            shape_vertices += 3 * part.num_triangles * channels.size();
            require(corners <= 500000 && shape_vertices <= 1500000, "FBX geometry too large");
            Floats pos, normal, uv, weights;
            std::vector<uint16_t> joints;
            std::vector<Floats> offsets(channels.size());
            std::vector<uint32_t> indices;
            for (auto face_id : part.face_indices) {
                auto face = mesh->faces[face_id];
                if (face.num_indices < 3) continue;
                indices.resize(3 * (face.num_indices-2));
                size_t count = ufbx_triangulate_face(indices.data(),indices.size(),mesh,face);
                for (size_t i = 0; i < count * 3; ++i) {
                    uint32_t ix = indices[i], vertex = mesh->vertex_indices[ix];
                    append(pos,mesh->vertex_position[ix]);
                    if (mesh->vertex_normal.exists) append(normal,mesh->vertex_normal[ix]);
                    if (mesh->vertex_uv.exists) {
                        auto tex = mesh->vertex_uv[ix];
                        uv.insert(uv.end(), {float(tex.x),float(1.0-tex.y)});
                    }
                    if (skin) {
                        require(vertex < skin->vertices.count, "Missing skin vertex");
                        auto v = skin->vertices[vertex];
                        // ufbx sorts by descending weight. The runtime normalizes the retained four.
                        for (unsigned j = 0; j < 4; ++j) {
                            auto w = j < v.num_weights ? skin->weights[v.weight_begin+j] : ufbx_skin_weight{};
                            joints.push_back(uint16_t(w.cluster_index));
                            weights.push_back(!v.num_weights && j == 0 ? 1.f : float(w.weight));
                        }
                    }
                    for (size_t j = 0; j < channels.size(); ++j)
                        append(offsets[j],ufbx_get_blend_shape_vertex_offset(channels[j]->target_shape,vertex));
                }
            }
            json primitive;
            auto &attrs = primitive["attributes"];
            attrs["POSITION"] = accessor(pos,3,true);
            if (!normal.empty()) attrs["NORMAL"] = accessor(normal,3);
            if (!uv.empty()) attrs["TEXCOORD_0"] = accessor(uv,2);
            if (skin) {
                attrs["JOINTS_0"] = accessor(joints,4);
                attrs["WEIGHTS_0"] = accessor(weights,4);
            }
            for (auto &data : offsets)
                primitive["targets"].push_back({{"POSITION",accessor(data,3)}});
            if (part.index < src->materials.count)
                primitive["material"] = src->materials[part.index]->typed_id;
            out["primitives"].push_back(std::move(primitive));
        }
        node["mesh"] = doc["meshes"].size();
        doc["meshes"].push_back(std::move(out));
    }

    void animate(ufbx_scene *scene, ufbx_anim_stack *stack) {
        double length = stack->time_end - stack->time_begin;
        require(length >= 0 && length <= 600, "Invalid FBX take or duration exceeds 10 minutes");
        int frames = int(std::ceil(length * 30.0));
        Floats times;
        for (int i = 0; i <= frames; ++i)
            times.push_back(frames ? float(length*i/frames) : 0.f);
        json clip;
        clip["name"] = stack->name.length ? stack->name.data : "Take" + std::to_string(stack->typed_id);
        int input = -1;
        for (auto *node : scene->nodes) {
            auto &channels = morphs[node->typed_id];
            samples += times.size() * (1 + channels.size());
            require(samples <= 2000000, "Too many FBX animation samples");
            Floats pos, rot, scale, weights;
            for (float offset : times) {
                double t = stack->time_begin + offset;
                auto pose = ufbx_evaluate_transform(stack->anim,node,t);
                append(pos,pose.translation);
                append(scale,pose.scale);
                auto q = pose.rotation;
                rot.insert(rot.end(), {float(q.x),float(q.y),float(q.z),float(q.w)});
                for (auto *ch : channels)
                    weights.push_back(float(ufbx_evaluate_blend_weight(stack->anim,ch,t)));
            }
            auto track = [&](const char *path, const Floats &data, int width, const Floats &initial) {
                bool changed = false;
                for (size_t i = 0; i < data.size(); ++i)
                    if (std::abs(data[i] - initial[i%width]) > 1e-7) { changed = true; break; }
                if (!changed) return;
                if (input < 0) input = accessor(times,1,true);
                json target = {{"node",node->typed_id},{"path",path}};
                clip["channels"].push_back({{"sampler",clip["samplers"].size()},{"target",target}});
                int output = accessor(data, path == std::string("weights") ? 1 : width);
                clip["samplers"].push_back({{"input",input},{"output",output}});
            };
            auto base = node->local_transform;
            Floats p, s, w;
            append(p,base.translation);
            append(s,base.scale);
            auto q = base.rotation;
            track("translation",pos,3,p);
            track("rotation",rot,4,{float(q.x),float(q.y),float(q.z),float(q.w)});
            track("scale",scale,3,s);
            for (auto *ch : channels) w.push_back(float(ch->weight));
            if (!w.empty()) track("weights",weights,int(w.size()),w);
        }
        if (input >= 0) doc["animations"].push_back(std::move(clip));
    }

    void convert(ufbx_scene *scene) {
        require(scene->nodes.count <= 4096 && scene->materials.count <= 4096, "FBX scene too large");
        doc["asset"]["version"] = "2.0";
        doc["scenes"][0]["nodes"] = {scene->root_node->typed_id};
        for (auto *material : scene->materials) {
            auto color = material->pbr.base_color.value_vec3;
            json mat;
            mat["pbrMetallicRoughness"]["baseColorFactor"] = {color.x,color.y,color.z,1};
            mat["pbrMetallicRoughness"]["metallicFactor"] = 0;
            doc["materials"].push_back(std::move(mat));
        }
        morphs.resize(scene->nodes.count);
        for (auto *src : scene->nodes) {
            json node;
            auto t = src->local_transform;
            auto q = t.rotation;
            if (src->name.length) node["name"] = src->name.data;
            node["translation"] = {t.translation.x,t.translation.y,t.translation.z};
            node["rotation"] = {q.x,q.y,q.z,q.w};
            node["scale"] = {t.scale.x,t.scale.y,t.scale.z};
            for (auto *child : src->children) node["children"].push_back(child->typed_id);
            if (src->mesh && src->mesh->num_triangles) geometry(node,src);
            doc["nodes"].push_back(std::move(node));
        }
        require(corners > 0, "No FBX triangles");
        for (auto *stack : scene->anim_stacks) animate(scene,stack);
    }

    void save(const PathChar *path) {
        doc["buffers"][0]["byteLength"] = bin.size();
        std::string text = doc.dump();
        while (text.size()%4) text += ' ';
        size_t size = 28 + text.size() + bin.size();
        require(size <= limit, "Converted GLB exceeds 64 MiB");
        uint32_t header[] = {0x46546c67,2,uint32_t(size),uint32_t(text.size()),0x4e4f534a};
        uint32_t chunk[] = {uint32_t(bin.size()),0x004e4942};
        FILE *out = create_output(path);
        require(out, "Cannot create temporary GLB");
        bool ok = fwrite(header,sizeof(header),1,out) && fwrite(text.data(),text.size(),1,out)
               && fwrite(chunk,sizeof(chunk),1,out) && fwrite(bin.data(),bin.size(),1,out);
        require(!fclose(out) && ok, "Cannot write temporary GLB");
    }
};

#ifdef _WIN32
int wmain(int argc, PathChar **argv) try {
#else
int main(int argc, PathChar **argv) try {
#endif
    require(argc == 3, "Usage: fbx.exe input.fbx output.glb");
    FILE *in = open_input(argv[1]);
    require(in && !fseek(in,0,SEEK_END), "Cannot read FBX");
    long size = ftell(in);
    require(size > 0 && size_t(size) <= limit, "FBX is empty or exceeds 64 MiB");
    rewind(in);
    std::vector<char> data(size);
    require(fread(data.data(),size,1,in), "Truncated FBX");
    fclose(in);
    ufbx_load_opts opts{};
    opts.file_format = UFBX_FILE_FORMAT_FBX;
    opts.target_axes = ufbx_axes_right_handed_y_up;
    opts.target_unit_meters = 1;
    opts.space_conversion = UFBX_SPACE_CONVERSION_MODIFY_GEOMETRY;
    opts.geometry_transform_handling = UFBX_GEOMETRY_TRANSFORM_HANDLING_HELPER_NODES;
    opts.inherit_mode_handling = UFBX_INHERIT_MODE_HANDLING_HELPER_NODES;
    opts.generate_missing_normals = true;
    opts.ignore_embedded = true;
    opts.load_external_files = false;
    opts.node_depth_limit = 64;
    opts.temp_allocator.memory_limit = opts.result_allocator.memory_limit = 4 * limit;
    ufbx_error error{};
    std::unique_ptr<ufbx_scene,decltype(&ufbx_free_scene)> scene(
        ufbx_load_memory(data.data(),data.size(),&opts,&error),ufbx_free_scene);
    require(scene != nullptr, "Invalid FBX or import limit exceeded");
    Converter converter;
    converter.convert(scene.get());
    converter.save(argv[2]);
    return 0;
} catch (const std::exception &e) {
    std::fprintf(stderr,"%s\n",e.what());
    return 1;
}
