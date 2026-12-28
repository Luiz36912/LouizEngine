#include <engine/assets/glb.h>

#include <engine/core/bytes.h>
#include <engine/core/json.h>

#include <algorithm>
#include <cmath>
#include <format>
#include <map>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace eng {
namespace {

constexpr int kMaxNodeDepth = 64;
constexpr size_t kMaxElements = 50'000'000;
constexpr size_t kMaxBones = 65'536; // SkinVertex::bones
constexpr float kCurveRate = 60;     // amostras por segundo ao trocar uma curva por retas
constexpr float kMaxCurveSamples = 20'000;

enum ComponentKind : uint32_t { kI8 = 5120, kU8 = 5121, kI16 = 5122, kU16 = 5123, kU32 = 5125, kFloat = 5126 };

struct Accessor {
    std::span<const std::byte> data;
    size_t count = 0;
    size_t stride = 0;
    uint32_t kind = 0;
};

uint8_t linearToSrgb(double value) {
    value = std::clamp(value, 0.0, 1.0);
    const double srgb = value <= 0.0031308 ? value * 12.92 : 1.055 * std::pow(value, 1 / 2.4) - 0.055;
    return static_cast<uint8_t>(std::lround(srgb * 255));
}

Vec4 operator+(Vec4 a, Vec4 b) { return {a.x + b.x, a.y + b.y, a.z + b.z, a.w + b.w}; }
Vec4 operator*(Vec4 a, float s) { return {a.x * s, a.y * s, a.z * s, a.w * s}; }

// Rotações unitárias e, entre vizinhas, sempre pelo caminho curto.
void prepareRotations(std::vector<Vec4>& values) {
    Vec4 before{0, 0, 0, 1};
    for (Vec4& value : values) {
        const float size = std::sqrt(value.x * value.x + value.y * value.y + value.z * value.z + value.w * value.w);
        value = size > 1e-6f ? value * (1 / size) : Vec4{0, 0, 0, 1};
        if (value.x * before.x + value.y * before.y + value.z * before.z + value.w * before.w < 0) value = value * -1;
        before = value;
    }
}

// values tem 3 por tempo: tangente de chegada, valor e tangente de saída.
void straighten(ClipTrack& track) {
    const std::vector<float> times = std::move(track.times);
    const std::vector<Vec4> source = std::move(track.values);
    const float length = times.back() - times.front();
    const auto count = static_cast<size_t>(std::clamp(std::ceil(length * kCurveRate), 0.0f, kMaxCurveSamples)) + 1;
    track.times.clear();
    track.values.clear();
    size_t key = 0;
    for (size_t i = 0; i < count; ++i) {
        const float time = count == 1 ? times[0]
                                      : times[0] + length * static_cast<float>(i) / static_cast<float>(count - 1);
        while (key + 2 < times.size() && times[key + 1] <= time) ++key;
        track.times.push_back(time);
        if (times.size() == 1) {
            track.values.push_back(source[1]);
            continue;
        }
        const float span = times[key + 1] - times[key];
        const float t = span > 0 ? std::clamp((time - times[key]) / span, 0.0f, 1.0f) : 1;
        const float t2 = t * t, t3 = t2 * t;
        track.values.push_back(source[key * 3 + 1] * (2 * t3 - 3 * t2 + 1) + source[key * 3 + 2] * (span * (t3 - 2 * t2 + t)) +
                               source[key * 3 + 4] * (3 * t2 - 2 * t3) + source[key * 3 + 3] * (span * (t3 - t2)));
    }
}

class GlbReader {
public:
    explicit GlbReader(std::span<const std::byte> file) {
        ByteReader in(file);
        if (in.u32() != 0x46546C67 || in.u32() != 2) throw std::runtime_error("não é um arquivo .glb versão 2");
        in.u32(); // tamanho total
        while (in.remaining() >= 8) {
            const uint32_t size = in.u32();
            const uint32_t type = in.u32();
            const auto chunk = in.bytes(size);
            if (in.failed()) throw std::runtime_error("arquivo .glb truncado");
            if (type == 0x4E4F534A) // "JSON"
                json_ = Json::parse({reinterpret_cast<const char*>(chunk.data()), chunk.size()});
            else if (type == 0x004E4942 && binary_.empty()) // "BIN"
                binary_ = chunk;
        }
        if (!json_.isObject()) throw std::runtime_error("arquivo .glb sem descrição JSON");
        if (const Json* required = json_.find("extensionsRequired"); required && !required->items().empty())
            throw std::runtime_error("extensão glTF não suportada: " + required->at(0u).string());
    }

    ModelData read() {
        ModelData model;
        if (const Json* images = json_.find("images")) {
            for (const Json& image : images->items()) {
                const Json* view = image.find("bufferView");
                if (!view) throw std::runtime_error("a textura precisa estar embutida no .glb");
                const auto bytes = bufferView(view->unsignedInteger());
                model.images.emplace_back(bytes.begin(), bytes.end());
            }
        }
        if (const Json* scenes = json_.find("scenes")) {
            const Json* selected = json_.find("scene");
            const Json& scene = scenes->at(size_t{selected ? selected->unsignedInteger() : 0u});
            if (const Json* nodes = scene.find("nodes"))
                for (const Json& node : nodes->items()) readNode(node.unsignedInteger(), Mat4{}, -1, 0);
        }
        readParts(model);
        if (model.parts.empty()) throw std::runtime_error("o modelo não tem malhas de triângulos");
        return model;
    }

private:
    struct Placed { // uma malha na cena
        const Json* mesh = nullptr;
        Mat4 matrix;
        uint32_t node = 0; // em rig_
        std::optional<size_t> skin;
        const Json* weights = nullptr; // das formas, se forem outros que os da malha
    };

    const Json& element(const char* list, size_t index) const { return json_.at(list).at(index); }

    static size_t optionalSize(const Json& json, const char* key, size_t fallback) {
        const Json* value = json.find(key);
        return value ? value->unsignedInteger() : fallback;
    }

    std::span<const std::byte> bufferView(size_t index) const {
        const Json& view = element("bufferViews", index);
        const size_t offset = optionalSize(view, "byteOffset", 0);
        const size_t size = view.at("byteLength").unsignedInteger();
        if (view.at("buffer").unsignedInteger() != 0 || offset > binary_.size() || size > binary_.size() - offset)
            throw std::runtime_error("trecho de dados fora do arquivo");
        return binary_.subspan(offset, size);
    }

    Accessor accessor(size_t index, std::string_view type, size_t components) const {
        const Json& source = element("accessors", index);
        if (source.at("type").string() != type) throw std::runtime_error("dados de vértice em formato inesperado");
        if (source.find("sparse") || !source.find("bufferView"))
            throw std::runtime_error("dados esparsos ou vazios não são suportados");
        return accessor(source, source.at("componentType").unsignedInteger(), source.at("count").unsignedInteger(), components);
    }
    // source: onde estão bufferView e byteOffset.
    Accessor accessor(const Json& source, uint32_t kind, size_t count, size_t components) const {
        Accessor result;
        result.kind = kind;
        result.count = count;
        size_t componentSize = 0;
        switch (result.kind) {
        case kI8:
        case kU8: componentSize = 1; break;
        case kI16:
        case kU16: componentSize = 2; break;
        case kU32:
        case kFloat: componentSize = 4; break;
        default: throw std::runtime_error("tipo numérico não suportado");
        }
        const size_t viewIndex = source.at("bufferView").unsignedInteger();
        const size_t size = componentSize * components;
        result.stride = optionalSize(element("bufferViews", viewIndex), "byteStride", size);
        const auto view = bufferView(viewIndex);
        const size_t offset = optionalSize(source, "byteOffset", 0);
        if (result.count == 0 || result.count > kMaxElements || result.stride < size || offset > view.size() ||
            (result.count - 1) * result.stride + size > view.size() - offset)
            throw std::runtime_error("dados de vértice fora do arquivo");
        result.data = view.subspan(offset);
        return result;
    }

    static float real(const Accessor& source, size_t element, size_t component) {
        if (source.kind != kFloat) throw std::runtime_error("posição, normal e textura devem ser float");
        ByteReader in(source.data.subspan(element * source.stride + component * 4, 4));
        const float value = in.f32();
        if (in.failed()) throw std::runtime_error("número inválido na malha");
        return value;
    }
    static Vec3 vector(const Accessor& source, size_t element) {
        return {real(source, element, 0), real(source, element, 1), real(source, element, 2)};
    }
    static uint32_t integer(const Accessor& source, size_t element) {
        ByteReader in(source.data.subspan(element * source.stride));
        switch (source.kind) {
        case kU8: return in.u8();
        case kU16: return in.u16();
        case kU32: return in.u32();
        default: throw std::runtime_error("índices devem ser inteiros");
        }
    }

    // Quanto cada vértice muda em uma forma. O glTF pode guardar só os que mudam.
    std::vector<Vec3> changes(size_t index, size_t count) const {
        const Json& source = element("accessors", index);
        if (source.at("type").string() != "VEC3" || source.at("count").unsignedInteger() != count)
            throw std::runtime_error("forma com quantidade de vértices divergente");
        const uint32_t kind = source.at("componentType").unsignedInteger();
        std::vector<Vec3> result(count);
        if (source.find("bufferView")) {
            const Accessor all = accessor(source, kind, count, 3);
            for (size_t i = 0; i < count; ++i) result[i] = vector(all, i);
        }
        if (const Json* sparse = source.find("sparse")) {
            const size_t some = sparse->at("count").unsignedInteger();
            const Json& where = sparse->at("indices");
            const Accessor indices = accessor(where, where.at("componentType").unsignedInteger(), some, 1);
            const Accessor values = accessor(sparse->at("values"), kind, some, 3);
            for (size_t i = 0; i < some; ++i) {
                const size_t vertex = integer(indices, i);
                if (vertex >= count) throw std::runtime_error("forma com vértice inexistente");
                result[vertex] = vector(values, i);
            }
        }
        return result;
    }

    // Número real, ou inteiro que representa uma fração de 1.
    static float fraction(const Accessor& source, size_t element, size_t component) {
        const auto at = [&](size_t size) { return source.data.subspan(element * source.stride + component * size, size); };
        switch (source.kind) {
        case kI8: return std::max(static_cast<float>(static_cast<int8_t>(ByteReader(at(1)).u8())) / 127, -1.0f);
        case kU8: return static_cast<float>(ByteReader(at(1)).u8()) / 255;
        case kI16: return std::max(static_cast<float>(static_cast<int16_t>(ByteReader(at(2)).u16())) / 32767, -1.0f);
        case kU16: return static_cast<float>(ByteReader(at(2)).u16()) / 65535;
        default: return real(source, element, component);
        }
    }

    static Mat4 localMatrix(const Json& node) {
        if (const Json* matrix = node.find("matrix")) {
            Mat4 result;
            for (size_t column = 0; column < 4; ++column)
                result.columns[column] = {matrix->at(column * 4).real(), matrix->at(column * 4 + 1).real(),
                                          matrix->at(column * 4 + 2).real(), matrix->at(column * 4 + 3).real()};
            return result;
        }
        const NodePose pose = localPose(node);
        return compose(pose.position, pose.rotation, pose.scale);
    }
    static NodePose localPose(const Json& node) {
        NodePose pose;
        auto& [position, rotation, scale] = pose;
        if (node.find("matrix")) {
            const Mat4 m = localMatrix(node);
            const auto axis = [&](size_t i) { return Vec3{m.columns[i].x, m.columns[i].y, m.columns[i].z}; };
            decompose(fromColumns(axis(0), axis(1), axis(2), axis(3)), position, rotation, scale);
            return pose;
        }
        if (const Json* t = node.find("translation")) position = {t->at(0u).real(), t->at(1u).real(), t->at(2u).real()};
        if (const Json* s = node.find("scale")) scale = {s->at(0u).real(), s->at(1u).real(), s->at(2u).real()};
        if (const Json* r = node.find("rotation"))
            rotation = {r->at(0u).real(), r->at(1u).real(), r->at(2u).real(), r->at(3u).real()};
        return pose;
    }

    void readNode(size_t index, const Mat4& parent, int parentNode, int depth) {
        if (depth > kMaxNodeDepth) throw std::runtime_error("hierarquia do modelo profunda demais");
        const Json& node = element("nodes", index);
        const auto place = static_cast<uint32_t>(rig_.nodes.size());
        if (!nodes_.emplace(index, place).second) throw std::runtime_error("nó repetido na hierarquia do modelo");
        const Json* name = node.find("name");
        rig_.nodes.push_back({name ? StringId(name->string()) : StringId(), parentNode, localPose(node)});
        const Mat4 matrix = parent * localMatrix(node);
        if (const Json* mesh = node.find("mesh")) {
            Placed& placed = placed_.emplace_back(Placed{&element("meshes", mesh->unsignedInteger()), matrix, place, {}, node.find("weights")});
            if (const Json* skin = node.find("skin")) placed.skin = skin->unsignedInteger();
        }
        if (const Json* children = node.find("children"))
            for (const Json& child : children->items())
                readNode(child.unsignedInteger(), matrix, static_cast<int>(place), depth + 1);
    }

    void readParts(ModelData& model) {
        readClips();
        std::vector<std::vector<uint32_t>> slots; // idem, por forma da malha
        for (const Placed& placed : placed_) slots.push_back(shapeSlots(placed));
        // Com esqueleto, animação ou formas, os vértices ficam como no arquivo e os ossos os levam ao lugar.
        const bool rigged = !rig_.clips.empty() || !rig_.shapes.empty() ||
                            std::ranges::any_of(placed_, [](const Placed& placed) { return placed.skin.has_value(); });
        std::vector<uint32_t> firstBones; // por item de placed_
        if (rigged)
            for (const Placed& placed : placed_) firstBones.push_back(placed.skin ? skinBones(*placed.skin) : nodeBone(placed.node));
        const std::vector<Mat3x4> rest = restBones(rig_);

        for (size_t i = 0; i < placed_.size(); ++i) {
            for (const Json& primitive : placed_[i].mesh->at("primitives").items()) {
                if (optionalSize(primitive, "mode", 4) != 4) continue;
                if (!rigged) {
                    model.parts.push_back(readPrimitive(primitive, placed_[i].matrix, model));
                    continue;
                }
                const size_t bones = placed_[i].skin ? element("skins", *placed_[i].skin).at("joints").items().size() : 1;
                ModelPart& part = model.parts.emplace_back(
                    readPrimitive(primitive, placed_[i].matrix, model, BoneRange{firstBones[i], bones}, slots[i]));
                if (!part.skin.empty() && mirrors(rest[part.skin[0].bones[0]])) reverse(part.mesh);
            }
        }
        if (std::ranges::any_of(tints_, [](bool tint) { return tint; }))
            for (size_t i = 0; i < model.parts.size(); ++i) model.parts[i].tinted = tints_[i];
        if (!rigged) return;
        model.rig = std::move(rig_);
        if (!model.rig->clips.empty() || !model.rig->shapes.empty()) return;
        // Esqueleto que nada move: vira um modelo comum, mais barato.
        for (ModelPart& part : model.parts) {
            part.mesh = restMesh(model, part);
            part.skin.clear();
        }
        model.rig.reset();
    }

    // Onde fica, em rig_.shapes, cada forma de uma malha; kMaxShapes = de fora.
    std::vector<uint32_t> shapeSlots(const Placed& placed) {
        size_t count = 0;
        for (const Json& primitive : placed.mesh->at("primitives").items())
            if (const Json* targets = primitive.find("targets")) count = std::max(count, targets->items().size());
        const Json* extras = placed.mesh->find("extras"); // é onde o Blender e outros põem os nomes
        const Json* names = extras && extras->isObject() ? extras->find("targetNames") : nullptr;
        const Json* weights = placed.weights ? placed.weights : placed.mesh->find("weights");
        std::vector<uint32_t> slots;
        for (size_t i = 0; i < count; ++i) {
            const bool named = names && names->isArray() && i < names->items().size() && names->at(i).type() == Json::Type::String;
            const StringId name(named ? names->at(i).string() : std::format("Shape {}", i + 1));
            int slot = rig_.findShape(name);
            if (slot < 0 && rig_.shapes.size() < kMaxShapes) {
                slot = static_cast<int>(rig_.shapes.size());
                rig_.shapes.push_back({name, weights && i < weights->items().size() ? weights->at(i).real() : 0});
            }
            slots.push_back(slot < 0 ? kMaxShapes : static_cast<uint32_t>(slot));
        }
        return slots;
    }

    uint32_t addBone(const Bone& bone) {
        if (rig_.bones.size() == kMaxBones) throw std::runtime_error("ossos demais no modelo");
        rig_.bones.push_back(bone);
        return static_cast<uint32_t>(rig_.bones.size() - 1);
    }
    uint32_t nodeBone(uint32_t node) {
        const auto [found, added] = nodeBones_.try_emplace(node, 0);
        if (added) found->second = addBone({node, {}});
        return found->second;
    }
    // Todos os de um esqueleto, em sequência; devolve o primeiro.
    uint32_t skinBones(size_t index) {
        if (const auto found = skins_.find(index); found != skins_.end()) return found->second;
        const Json& skin = element("skins", index);
        const auto& joints = skin.at("joints").items();
        if (joints.empty()) throw std::runtime_error("esqueleto sem ossos");
        std::optional<Accessor> matrices;
        if (const Json* source = skin.find("inverseBindMatrices")) {
            matrices = accessor(source->unsignedInteger(), "MAT4", 16);
            if (matrices->count < joints.size()) throw std::runtime_error("faltam matrizes no esqueleto");
        }
        const auto first = static_cast<uint32_t>(rig_.bones.size());
        for (size_t i = 0; i < joints.size(); ++i) {
            const auto node = nodes_.find(joints[i].unsignedInteger());
            if (node == nodes_.end()) throw std::runtime_error("osso fora da cena do modelo");
            Bone bone{node->second, {}};
            if (matrices)
                for (size_t row = 0; row < 3; ++row)
                    bone.inverseBind.rows[row] = {real(*matrices, i, row), real(*matrices, i, 4 + row),
                                                  real(*matrices, i, 8 + row), real(*matrices, i, 12 + row)};
            addBone(bone);
        }
        return skins_[index] = first;
    }

    void readClips() {
        const Json* animations = json_.find("animations");
        if (!animations) return;
        for (const Json& animation : animations->items()) {
            Clip clip;
            std::string name = animation.find("name") ? animation.at("name").string() : std::string();
            name.erase(0, name.rfind('|') + 1); // o Blender às vezes põe "Esqueleto|" na frente
            clip.name = StringId(name.empty() ? std::format("Clip {}", rig_.clips.size() + 1) : name);
            const Json& samplers = animation.at("samplers");
            for (const Json& channel : animation.at("channels").items()) {
                const Json& target = channel.at("target");
                const Json* node = target.find("node");
                const auto found = node ? nodes_.find(node->unsignedInteger()) : nodes_.end();
                if (found == nodes_.end() || target.at("path").string() == "weights") continue;
                clip.tracks.push_back(readTrack(samplers.at(size_t{channel.at("sampler").unsignedInteger()}), found->second,
                                                target.at("path").string()));
            }
            if (clip.tracks.empty()) continue;
            float start = clip.tracks[0].times[0]; // nem todo programa começa em zero
            for (const ClipTrack& track : clip.tracks) start = std::min(start, track.times[0]);
            for (ClipTrack& track : clip.tracks) {
                for (float& time : track.times) time -= start;
                clip.seconds = std::max(clip.seconds, track.times.back());
            }
            rig_.clips.push_back(std::move(clip));
        }
    }

    ClipTrack readTrack(const Json& sampler, uint32_t node, const std::string& path) const {
        ClipTrack track;
        track.node = node;
        track.target = path == "translation" ? ClipTrack::Target::Position
                       : path == "rotation"  ? ClipTrack::Target::Rotation
                                             : ClipTrack::Target::Scale;
        const bool rotation = track.target == ClipTrack::Target::Rotation;
        const Json* mode = sampler.find("interpolation");
        const bool curve = mode && mode->string() == "CUBICSPLINE";
        track.step = mode && mode->string() == "STEP";

        const Accessor times = accessor(sampler.at("input").unsignedInteger(), "SCALAR", 1);
        const Accessor values = accessor(sampler.at("output").unsignedInteger(), rotation ? "VEC4" : "VEC3", rotation ? 4 : 3);
        if (values.count != times.count * (curve ? 3 : 1)) throw std::runtime_error("animação com quantidades divergentes");
        track.times.reserve(times.count);
        for (size_t i = 0; i < times.count; ++i) {
            track.times.push_back(real(times, i, 0));
            if (i > 0 && track.times[i] < track.times[i - 1]) throw std::runtime_error("tempos da animação fora de ordem");
        }
        track.values.reserve(values.count);
        for (size_t i = 0; i < values.count; ++i)
            track.values.push_back({fraction(values, i, 0), fraction(values, i, 1), fraction(values, i, 2),
                                    rotation ? fraction(values, i, 3) : 0});
        if (curve) straighten(track);
        if (rotation) prepareRotations(track.values);
        return track;
    }

    struct BoneRange {
        uint32_t first = 0;
        size_t count = 0;
    };

    static void reverse(MeshData& mesh) {
        for (size_t i = 0; i < mesh.indices.size(); i += 3) std::swap(mesh.indices[i + 1], mesh.indices[i + 2]);
    }

    std::vector<SkinVertex> readSkin(const Json& attributes, size_t count, BoneRange bones) const {
        SkinVertex rigid;
        rigid.bones[0] = static_cast<uint16_t>(bones.first);
        std::vector<SkinVertex> skin(count, rigid);
        const Json* joints = attributes.find("JOINTS_0");
        const Json* weights = attributes.find("WEIGHTS_0");
        if (!joints || !weights) return skin;
        const Accessor indices = accessor(joints->unsignedInteger(), "VEC4", 4);
        const Accessor amounts = accessor(weights->unsignedInteger(), "VEC4", 4);
        if (indices.count != count || amounts.count != count) throw std::runtime_error("quantidade de vértices divergente");
        const size_t width = indices.kind == kU8 ? 1 : 2;
        if (indices.kind != kU8 && indices.kind != kU16) throw std::runtime_error("ossos devem ser inteiros");
        for (size_t i = 0; i < count; ++i) {
            float amount[4];
            float total = 0;
            for (size_t k = 0; k < 4; ++k) {
                amount[k] = std::max(fraction(amounts, i, k), 0.0f);
                total += amount[k];
            }
            if (!(total > 0)) continue;
            int left = 255;
            size_t strongest = 0;
            for (size_t k = 0; k < 4; ++k) {
                ByteReader in(indices.data.subspan(i * indices.stride + k * width, width));
                const size_t bone = width == 1 ? in.u8() : in.u16();
                const auto weight = static_cast<uint8_t>(std::lround(amount[k] / total * 255));
                if (weight > 0 && bone >= bones.count) throw std::runtime_error("osso inexistente na malha");
                skin[i].bones[k] = static_cast<uint16_t>(bones.first + (weight > 0 ? bone : 0));
                skin[i].weights[k] = weight;
                left -= weight;
                if (amount[k] > amount[strongest]) strongest = k;
            }
            skin[i].weights[strongest] = static_cast<uint8_t>(skin[i].weights[strongest] + left); // sobra do arredondamento
        }
        return skin;
    }

    // As formas que mudam alguma coisa nesta malha.
    void readShapes(const Json& primitive, std::span<const uint32_t> slots, ModelPart& part) const {
        const Json* targets = primitive.find("targets");
        if (!targets) return;
        const size_t count = part.mesh.vertices.size();
        std::vector<std::vector<ShapeVertex>> found;
        for (size_t i = 0; i < targets->items().size(); ++i) {
            if (slots[i] == kMaxShapes) continue;
            const Json& target = targets->at(i);
            std::vector<ShapeVertex> shape(count);
            bool any = false;
            if (const Json* moves = target.find("POSITION")) {
                const std::vector<Vec3> all = changes(moves->unsignedInteger(), count);
                for (size_t v = 0; v < count; ++v) any |= length(shape[v].position = all[v]) > 0;
            }
            if (const Json* turns = target.find("NORMAL")) {
                const std::vector<Vec3> all = changes(turns->unsignedInteger(), count);
                for (size_t v = 0; v < count; ++v) any |= (shape[v].normal = packNormalChange(all[v])) != 0;
            }
            if (!any) continue;
            part.shapeSlots.push_back(slots[i]);
            found.push_back(std::move(shape));
        }
        part.shapes.reserve(count * found.size());
        for (size_t v = 0; v < count; ++v)
            for (const std::vector<ShapeVertex>& shape : found) part.shapes.push_back(shape[v]);
    }

    // Com ossos, os vértices ficam como no arquivo.
    ModelPart readPrimitive(const Json& primitive, const Mat4& place, const ModelData& model,
                            std::optional<BoneRange> bones = std::nullopt, std::span<const uint32_t> slots = {}) {
        const Mat4 matrix = bones ? Mat4{} : place;
        ModelPart part;
        tints_.push_back(readMaterial(primitive, model, part));

        const Json& attributes = primitive.at("attributes");
        const Accessor positions = accessor(attributes.at("POSITION").unsignedInteger(), "VEC3", 3);
        MeshData& mesh = part.mesh;
        mesh.vertices.resize(positions.count);
        for (size_t i = 0; i < positions.count; ++i) {
            const Vec4 p = matrix * toVec4(vector(positions, i), 1);
            mesh.vertices[i].position = {p.x, p.y, p.z};
        }

        if (const Json* coordinates = attributes.find("TEXCOORD_0")) {
            const Accessor source = accessor(coordinates->unsignedInteger(), "VEC2", 2);
            if (source.count != positions.count) throw std::runtime_error("quantidade de vértices divergente");
            for (size_t i = 0; i < source.count; ++i) {
                mesh.vertices[i].u = real(source, i, 0);
                mesh.vertices[i].v = real(source, i, 1);
            }
        }

        if (const Json* list = primitive.find("indices")) {
            const Accessor source = accessor(list->unsignedInteger(), "SCALAR", 1);
            mesh.indices.resize(source.count);
            for (size_t i = 0; i < source.count; ++i) mesh.indices[i] = integer(source, i);
        } else {
            mesh.indices.resize(positions.count);
            for (size_t i = 0; i < positions.count; ++i) mesh.indices[i] = static_cast<uint32_t>(i);
        }
        if (mesh.indices.size() % 3 != 0 ||
            std::ranges::any_of(mesh.indices, [&](uint32_t i) { return i >= mesh.vertices.size(); }))
            throw std::runtime_error("índices de triângulo inválidos");

        const auto axis = [&](size_t i) { return Vec3{matrix.columns[i].x, matrix.columns[i].y, matrix.columns[i].z}; };
        const Vec3 x = axis(0), y = axis(1), z = axis(2);
        const float mirrored = dot(cross(x, y), z) < 0 ? -1.0f : 1.0f;
        if (mirrored < 0) reverse(mesh); // espelhar inverte o sentido dos triângulos
        if (bones) {
            part.skin = readSkin(attributes, positions.count, *bones);
            readShapes(primitive, slots, part);
        }

        if (const Json* normals = attributes.find("NORMAL")) {
            const Accessor source = accessor(normals->unsignedInteger(), "VEC3", 3);
            if (source.count != positions.count) throw std::runtime_error("quantidade de vértices divergente");
            for (size_t i = 0; i < source.count; ++i) {
                const Vec3 n = vector(source, i);
                mesh.vertices[i].normal = pack((cross(y, z) * n.x + cross(z, x) * n.y + cross(x, y) * n.z) * mirrored);
            }
        } else {
            makeFlat(part);
        }
        return part;
    }

    static uint32_t pack(Vec3 normal) {
        const float size = length(normal);
        return packNormal(size > 0 ? normal * (1 / size) : Vec3{0, 1, 0});
    }

    // Sem normais no arquivo: cada triângulo recebe a sua, como pede o glTF.
    static void makeFlat(ModelPart& part) {
        MeshData& mesh = part.mesh;
        if (!part.skin.empty()) {
            std::vector<SkinVertex> split;
            for (const uint32_t index : mesh.indices) split.push_back(part.skin[index]);
            part.skin = std::move(split);
        }
        if (const size_t each = part.shapeSlots.size()) {
            std::vector<ShapeVertex> split;
            for (const size_t index : mesh.indices)
                for (size_t i = 0; i < each; ++i) split.push_back(part.shapes[index * each + i]);
            part.shapes = std::move(split);
        }
        std::vector<Vertex> vertices;
        vertices.reserve(mesh.indices.size());
        for (size_t i = 0; i < mesh.indices.size(); i += 3) {
            Vertex corners[3]{mesh.vertices[mesh.indices[i]], mesh.vertices[mesh.indices[i + 1]],
                              mesh.vertices[mesh.indices[i + 2]]};
            const uint32_t normal = pack(cross(corners[1].position - corners[0].position,
                                               corners[2].position - corners[0].position));
            for (Vertex& corner : corners) {
                corner.normal = normal;
                vertices.push_back(corner);
            }
        }
        mesh.vertices = std::move(vertices);
        for (size_t i = 0; i < mesh.indices.size(); ++i) mesh.indices[i] = static_cast<uint32_t>(i);
    }

    // Devolve se o material se chama "Tint".
    bool readMaterial(const Json& primitive, const ModelData& model, ModelPart& part) const {
        const Json* index = primitive.find("material");
        if (!index) return false;
        const Json& material = element("materials", index->unsignedInteger());
        const Json* name = material.find("name");
        const bool tint = name && name->string() == "Tint";
        const auto image = [&](const Json& owner, const char* name) -> std::optional<size_t> {
            const Json* texture = owner.find(name);
            if (!texture) return std::nullopt;
            const Json* source = element("textures", texture->at("index").unsignedInteger()).find("source");
            if (!source) return std::nullopt;
            const size_t found = source->unsignedInteger();
            if (found >= model.images.size()) throw std::runtime_error("textura inexistente no modelo");
            return found;
        };
        const auto fraction = [](const Json& owner, const char* name) {
            const Json* value = owner.find(name);
            return value ? std::clamp(value->real(), 0.0f, 1.0f) : 1.0f; // padrão do glTF
        };
        const auto color = [](const Json& rgb, double divisor) {
            return Color8{linearToSrgb(rgb.at(0u).number() / divisor), linearToSrgb(rgb.at(1u).number() / divisor),
                          linearToSrgb(rgb.at(2u).number() / divisor)};
        };

        if (const Json* surface = material.find("pbrMetallicRoughness")) {
            part.roughness = fraction(*surface, "roughnessFactor");
            part.metallic = fraction(*surface, "metallicFactor");
            part.image = image(*surface, "baseColorTexture");
            part.surfaceMap = image(*surface, "metallicRoughnessTexture");
            if (const Json* base = surface->find("baseColorFactor")) {
                part.color = color(*base, 1);
                const Json* mode = material.find("alphaMode");
                if (mode && mode->string() == "BLEND")
                    part.color.a = static_cast<uint8_t>(std::lround(std::clamp(base->at(3u).number(), 0.0, 1.0) * 255));
            }
        }
        // Peças vazadas, como grades e folhas, vão com as transparentes, onde o alfa da imagem conta.
        if (const Json* mode = material.find("alphaMode"); mode && mode->string() != "OPAQUE" && part.image && part.color.a == 255) part.color.a = 254;
        part.normalMap = image(material, "normalTexture");

        // Aqui a luz própria usa a cor do objeto. Com textura de luz, só ela diria onde acende.
        const Json* light = material.find("emissiveFactor");
        if (!light || material.find("emissiveTexture")) return tint;
        const double strongest = std::max({light->at(0u).number(), light->at(1u).number(), light->at(2u).number()});
        if (!(strongest > 0)) return tint;
        double strength = 1;
        if (const Json* extensions = material.find("extensions"))
            if (const Json* extra = extensions->find("KHR_materials_emissive_strength"))
                if (const Json* value = extra->find("emissiveStrength")) strength = value->number();
        const uint8_t opacity = part.color.a;
        part.color = color(*light, strongest);
        part.color.a = opacity;
        part.glow = static_cast<float>(std::clamp(strongest * strength, 0.0, 1000.0));
        return tint;
    }

    Json json_;
    std::span<const std::byte> binary_;
    Rig rig_;
    std::map<size_t, uint32_t> nodes_;       // do arquivo para rig_.nodes
    std::map<uint32_t, uint32_t> nodeBones_; // de rig_.nodes para rig_.bones
    std::map<size_t, uint32_t> skins_;       // primeiro osso de cada esqueleto
    std::vector<Placed> placed_;
    std::vector<bool> tints_; // por parte
};

} // namespace

MeshData shapedMesh(const Rig& rig, const ModelPart& part) {
    MeshData mesh = part.mesh;
    const size_t each = part.shapeSlots.size();
    for (size_t i = 0; i < each; ++i) {
        const float weight = rig.shapes[part.shapeSlots[i]].rest;
        if (weight == 0) continue;
        for (size_t v = 0; v < mesh.vertices.size(); ++v) {
            const ShapeVertex& change = part.shapes[v * each + i];
            Vertex& vertex = mesh.vertices[v];
            vertex.position += change.position * weight;
            const Vec3 normal = unpackNormal(vertex.normal) + unpackNormalChange(change.normal) * weight;
            if (length(normal) > 1e-6f) vertex.normal = packNormal(normalize(normal));
        }
    }
    return mesh;
}

MeshData restMesh(const ModelData& model, const ModelPart& part) {
    if (part.skin.empty() || !model.rig) return part.mesh;
    MeshData mesh = shapedMesh(*model.rig, part);
    const std::vector<Mat3x4> bones = restBones(*model.rig);
    for (size_t i = 0; i < mesh.vertices.size(); ++i) {
        Mat3x4 blended{{{}, {}, {}}};
        for (size_t k = 0; k < 4; ++k)
            for (size_t row = 0; row < 3; ++row)
                blended.rows[row] = blended.rows[row] + bones[part.skin[i].bones[k]].rows[row] *
                                                            (static_cast<float>(part.skin[i].weights[k]) / 255);
        Vertex& vertex = mesh.vertices[i];
        vertex.position = transformPoint(blended, vertex.position);
        const Vec3 normal = transformDirection(blended, unpackNormal(vertex.normal));
        if (length(normal) > 1e-6f) vertex.normal = packNormal(normalize(normal));
    }
    return mesh;
}

ModelData loadGlb(std::span<const std::byte> file) { return GlbReader(file).read(); }

} // namespace eng
