#include "viewport.h"

#include <play/ropes.h>

#include "actions.h"
#include "part_preview.h"

#include <engine/scene/hierarchy.h>
#include <engine/scene_2d/components.h>
#include <engine/scene_terrain/components.h>
#include <engine/ui/ui.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>

namespace eng {
namespace {

constexpr float kMarkerRadius = 7; // pixels; objetos sem modelo aparecem como um ponto
constexpr ImU32 kSelectedColor = IM_COL32(255, 160, 40, 255);
constexpr ImU32 kLightColor = IM_COL32(255, 230, 120, 200);
constexpr ImU32 kParticlesColor = IM_COL32(120, 220, 255, 200);
constexpr ImU32 kJointColor = IM_COL32(255, 140, 220, 230);
constexpr ImU32 kPartColor = IM_COL32(90, 200, 255, 230);
constexpr ImU32 kBodyColor = IM_COL32(120, 255, 140, 200);

Vec3 tidy(Vec3 value) {
    const auto round = [](float part) { return std::round(part * 1000) / 1000; };
    return {round(value.x), round(value.y), round(value.z)};
}

// Quem não tem modelo aparece como um ponto, menos o que se vê espalhado.
bool hasMarker(const World& world, Entity entity) {
    return !world.has<Model>(entity) && !world.has<Terrain>(entity) && !world.has<Grass>(entity) && !world.has<Plants>(entity) &&
           !world.has<Sprite>(entity) && !world.has<Tiles>(entity) && !world.has<PartContent>(entity);
}

} // namespace

void Viewport::resize(ImVec2 size) {
    const ImVec2 pixels = ImGui::GetIO().DisplayFramebufferScale;
    const Extent2D wanted{static_cast<uint32_t>(std::max(size.x * pixels.x, 1.0f)),
                          static_cast<uint32_t>(std::max(size.y * pixels.y, 1.0f))};
    if (wanted == target_.size) return;
    device_.destroy(target_.texture);
    target_ = {};
    target_ = {device_.createColorTarget(wanted), wanted};
}

RenderStats Viewport::render(rhi::CommandList& commands, SceneRenderer& renderer, const SceneSettings& settings, World& world,
                              Entity hidden, std::span<const Instance> overlay) {
    const std::vector<Instance> solid = ropes(world);
    return renderer.render(commands, shown_, settings, world, target_, hidden, solid, overlay);
}

void Viewport::toImage(float& x, float& y) const {
    if (!visible_) return;
    const ImVec2 window = ImGui::GetIO().DisplaySize;
    x = std::clamp((x * window.x - corner_.x) / size_.x, 0.0f, 1.0f);
    y = std::clamp((y * window.y - corner_.y) / size_.y, 0.0f, 1.0f);
}

void Viewport::draw(Workspace& workspace, SceneRenderer& renderer, Window& window, const ToolOptions& tools,
                    TerrainTool& terrain, TilesTool& tiles, const Camera* playing, float seconds) {
    const ImVec2 size = ImGui::GetContentRegionAvail();
    visible_ = size.x >= 8 && size.y >= 8;
    clicked_ = false;
    if (!visible_) return;
    resize(size);
    const ImVec2 corner = ImGui::GetCursorScreenPos();
    corner_ = corner;
    size_ = size;
    if (playing) ImGui::Dummy(size); // sem disputar o clique com os botões do jogo, que ficam por cima
    else
        ImGui::InvisibleButton("cena", size, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight |
                                                 ImGuiButtonFlags_MouseButtonMiddle);
    const bool hovered = ImGui::IsItemHovered();
    clicked_ = hovered && (ImGui::IsMouseClicked(ImGuiMouseButton_Left) || ImGui::IsMouseClicked(ImGuiMouseButton_Right));
    if (clicked_) ImGui::SetWindowFocus();
    ImDrawList& list = *ImGui::GetWindowDrawList();
    list.AddImage(uiTexture(target_.texture), corner, {corner.x + size.x, corner.y + size.y});

    if (playing) {
        flying_ = panning_ = false;
        drag_.reset();
        shown_ = *playing;
        return;
    }
    if (flat_) moveFlat(window, hovered);
    else moveCamera(window, hovered, seconds);
    shown_ = camera_;
    const Projection view(camera_, corner, size);
    insertPoint_ = tidy(pick(workspace, renderer, view, {corner.x + size.x / 2, corner.y + size.y / 2}).point);

    if (ImGui::BeginDragDropTarget()) {
        if (const ImGuiPayload* file = ImGui::AcceptDragDropPayload(kFilePayload)) {
            const Pick under = pick(workspace, renderer, view, ImGui::GetMousePos());
            useFile(workspace, static_cast<const char*>(file->Data), under.object, tidy(under.point), flat_);
        }
        ImGui::EndDragDropTarget();
    }
    list.PushClipRect(corner, {corner.x + size.x, corner.y + size.y}, true);
    drawSelection(workspace, renderer, view, list);
    if (tiles.active() || tiles.painting()) tiles.use(workspace, view, list, hovered && !flying_);
    else if (terrain.active() || terrain.painting()) terrain.use(workspace, view, list, hovered && !flying_, seconds);
    else edit(workspace, renderer, view, tools, hovered);
    list.PopClipRect();
}

// Botão direito: olhar e voar com WASD. Botão do meio: deslizar. Roda: aproximar.
void Viewport::moveCamera(Window& window, bool hovered, float seconds) {
    constexpr float kSensitivity = 0.0025f; // radianos por ponto
    const Input& input = window.input();
    if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) flying_ = true;
    if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Middle)) panning_ = true;
    if (!input.down(Key::MouseRight)) flying_ = false;
    if (!input.down(Key::MouseMiddle)) panning_ = false;
    window.captureMouse(flying_ || panning_);

    const Vec3 forward = camera_.forward();
    const Vec3 right = camera_.right();
    if (flying_) {
        camera_.yaw -= input.mouseX * kSensitivity;
        camera_.pitch = std::clamp(camera_.pitch - input.mouseY * kSensitivity, radians(-89), radians(89));
        speed_ = std::clamp(speed_ * std::pow(1.2f, input.wheel), 0.5f, 500.0f);
        const auto axis = [&](Key more, Key less) {
            return static_cast<float>(input.down(more)) - static_cast<float>(input.down(less));
        };
        const Vec3 direction =
            forward * axis(Key::W, Key::S) + right * axis(Key::D, Key::A) + Vec3{0, axis(Key::E, Key::Q), 0};
        camera_.position += direction * (speed_ * (input.down(Key::Shift) ? 4.0f : 1.0f) * seconds);
    } else if (panning_) {
        const float step = speed_ * 0.002f;
        camera_.position += right * (-input.mouseX * step) + cross(right, forward) * (input.mouseY * step);
    } else if (hovered) {
        camera_.position += forward * (input.wheel * speed_ * 0.12f);
    }
}

// Botão direito ou do meio: deslizar. Roda: aproximar do que está sob o mouse.
void Viewport::moveFlat(Window& window, bool hovered) {
    const Input& input = window.input();
    if (hovered && (ImGui::IsMouseClicked(ImGuiMouseButton_Right) || ImGui::IsMouseClicked(ImGuiMouseButton_Middle))) panning_ = true;
    if (!input.down(Key::MouseRight) && !input.down(Key::MouseMiddle)) panning_ = false;
    flying_ = false;
    window.captureMouse(panning_);
    const float unit = height_ / size_.y; // de cada ponto da tela
    if (panning_) {
        center_ += Vec3{-input.mouseX * unit, input.mouseY * unit, 0};
    } else if (hovered && input.wheel != 0) {
        const float before = height_;
        height_ = std::clamp(height_ * std::pow(0.85f, input.wheel), 1.0f, 2000.0f);
        const ImVec2 mouse = ImGui::GetMousePos();
        const Vec3 toMouse{(mouse.x - corner_.x - size_.x / 2) / size_.y, -(mouse.y - corner_.y - size_.y / 2) / size_.y, 0};
        center_ += toMouse * (before - height_);
    }
    camera_ = Camera::flat(center_, height_);
}

void Viewport::setFlat(bool flat) {
    if (flat == flat_) return;
    flat_ = flat;
    if (!flat) {
        camera_ = other_;
        return;
    }
    other_ = camera_;
    // O mesmo lugar que estava sendo visto.
    const auto hit = hitPlane({camera_.position, camera_.forward()}, {}, {0, 0, 1});
    constexpr float kFar = 200;
    const bool near = hit && length(*hit - camera_.position) < kFar;
    center_ = near ? *hit : Vec3{camera_.position.x, camera_.position.y, 0};
    camera_ = Camera::flat(center_, height_);
}

void Viewport::resetCamera(Workspace& workspace) {
    camera_ = other_ = kStart;
    flat_ = false;
    height_ = 20;
    World& world = workspace.document.world();
    bool tiles = false, spawn = false;
    Vec3 start;
    world.each<const Tiles>([&](Entity entity, const Tiles&) {
        if (!tiles) start = worldTransform(world, entity).position + Vec3{height_ * 0.75f, height_ * 0.4f, 0};
        tiles = true;
    });
    if (!tiles) return;
    world.each<const Spawn>([&](Entity entity, const Spawn&) {
        if (!spawn) start = worldTransform(world, entity).position;
        spawn = true;
    });
    flat_ = true;
    center_ = {start.x, start.y, 0};
    camera_ = Camera::flat(center_, height_);
}

Viewport::Pick Viewport::pick(Workspace& workspace, SceneRenderer& renderer, const Projection& view, ImVec2 pixel) const {
    SceneDocument& scene = workspace.document;
    World& world = scene.world();
    const Ray ray = view.toRay(pixel);

    // Os pontos ficam por cima de tudo, como aparecem.
    ObjectId marker = 0;
    float nearest = kMarkerRadius * 1.5f;
    world.each<const Transform>([&](Entity entity, const Transform&) {
        if (!hasMarker(world, entity)) return;
        const Vec3 position = worldTransform(world, entity).position;
        const auto point = view.toScreen(position);
        const float distance = point ? std::hypot(point->x - pixel.x, point->y - pixel.y) : nearest;
        if (distance >= nearest) return;
        nearest = distance;
        marker = scene.object(entity);
    });
    if (marker) {
        const Vec3 position = worldTransform(world, scene.entity(marker)).position;
        return {marker, flat_ ? Vec3{position.x, position.y, 0} : position};
    }

    ObjectId object = 0;
    float distance = std::numeric_limits<float>::max();
    world.each<const Transform, const Model>([&](Entity entity, const Transform&, const Model& model) {
        const Bounds bounds = renderer.bounds(model.asset);
        const auto hit = hitBox(ray, renderer.modelPlace(world, entity), bounds.low, bounds.high);
        if (!hit || *hit <= 0 || *hit >= distance) return; // zero: a câmera está dentro dele
        distance = *hit;
        object = ownerOf(scene, entity);
    });
    world.each<const Terrain>([&](Entity entity, const Terrain& terrain) {
        const TerrainPtr data = workspace.game.terrains.find(terrain.asset);
        if (!data) return;
        constexpr float kReach = 5000;
        const auto hit = data->raycast(ray.origin - terrainOrigin(world, entity), ray.direction * kReach);
        if (!hit || *hit * kReach >= distance) return;
        distance = *hit * kReach;
        object = ownerOf(scene, entity);
    });
    constexpr float kLayerGap = 0.02f; // como as camadas são separadas no desenho
    world.each<const Transform, const Sprite>([&](Entity entity, const Transform&, const Sprite& sprite) {
        const auto hit = hitBox(ray, renderer.spritePlace(world, entity, sprite, view.camera), {-0.5f, -0.5f, -0.001f}, {0.5f, 0.5f, 0.001f});
        if (!hit || *hit <= 0 || *hit - static_cast<float>(sprite.layer) * kLayerGap >= distance) return;
        distance = *hit - static_cast<float>(sprite.layer) * kLayerGap;
        object = ownerOf(scene, entity);
    });
    world.each<const Transform, const Tiles>([&](Entity entity, const Transform&, const Tiles& tiles) {
        const TilesPtr map = workspace.game.tiles.find(tiles.asset);
        const Transform place = worldTransform(world, entity);
        const auto hit = map ? hitPlane(ray, place.position, rotate(place.rotation, {0, 0, 1})) : std::nullopt;
        if (!hit || cellAt(world, entity, *map, *hit).tile == 0) return;
        const float away = dot(*hit - ray.origin, ray.direction) - static_cast<float>(tiles.layer) * kLayerGap;
        if (away >= distance) return;
        distance = away;
        object = ownerOf(scene, entity);
    });
    if (flat_) return {object, hitPlane(ray, {}, {0, 0, 1}).value_or(Vec3{})}; // as coisas novas ficam no plano do jogo
    if (object) return {object, ray.origin + ray.direction * distance};
    const auto ground = hitPlane(ray, {}, {0, 1, 0});
    if (ground && length(*ground - ray.origin) < 200) return {0, *ground};
    return {0, ray.origin + ray.direction * 15};
}

void Viewport::drawSelection(Workspace& workspace, SceneRenderer& renderer, const Projection& view, ImDrawList& list) {
    const SceneDocument& scene = workspace.document;
    World& world = workspace.document.world();
    world.each<const Transform>([&](Entity entity, const Transform&) {
        if (!hasMarker(world, entity)) return;
        const auto point = view.toScreen(worldTransform(world, entity).position);
        if (!point) return;
        const bool selected = workspace.selected(scene.object(entity));
        list.AddCircleFilled(*point, kMarkerRadius, selected ? kSelectedColor : IM_COL32(255, 255, 255, 170));
        list.AddCircle(*point, kMarkerRadius, IM_COL32(0, 0, 0, 200));
    });
    for (const ObjectId object : workspace.selection()) {
        const Entity entity = scene.entity(object);
        const Transform place = worldTransform(world, entity);
        if (const Model* model = world.find<Model>(entity)) {
            const Bounds bounds = renderer.bounds(model->asset);
            drawBox(list, view, renderer.modelPlace(world, entity), bounds.low, bounds.high, kSelectedColor);
        }
        const Vec3 half{0.5f, 0.5f, 0};
        if (const Sprite* sprite = world.find<Sprite>(entity))
            drawBox(list, view, renderer.spritePlace(world, entity, *sprite, view.camera), -half, half, kSelectedColor);
        if (const Tiles* tiles = world.find<Tiles>(entity))
            if (const TilesPtr map = workspace.game.tiles.find(tiles->asset))
                drawBox(list, view, renderer.tilesPlace(world, entity, *tiles, *map), -half, half, kSelectedColor);
        if (const WorldPart* part = world.find<WorldPart>(entity))
            drawBox(list, view, place, {part->size.x * -0.5f, 0, part->size.z * -0.5f}, {part->size.x * 0.5f, part->size.y, part->size.z * 0.5f}, kPartColor);
        if (const Body* body = world.find<Body>(entity)) drawBody(list, view, place, *body, kBodyColor);
        if (const Joint* joint = world.find<Joint>(entity)) {
            const Entity other = findOther(world, entity, *joint);
            drawJoint(list, view, place, *joint, other != Entity{} ? worldTransform(world, other) : Transform{}, kJointColor);
        }
        if (const Wheel* wheel = world.find<Wheel>(entity)) drawWheel(list, view, place, *wheel, kJointColor);
        if (const Seat* seat = world.find<Seat>(entity)) drawSeat(list, view, place, *seat, kJointColor);
        if (const Light* light = world.find<Light>(entity)) drawLight(list, view, place, *light, kLightColor);
        if (const Particles* particles = world.find<Particles>(entity)) drawParticles(list, view, place, *particles, kParticlesColor);
    }
}

void Viewport::edit(Workspace& workspace, SceneRenderer& renderer, const Projection& view, const ToolOptions& tools, bool hovered) {
    SceneDocument& scene = workspace.document;
    World& world = scene.world();
    const ImVec2 mouse = ImGui::GetMousePos();
    ImDrawList& list = *ImGui::GetWindowDrawList();
    const Entity primary = scene.entity(workspace.primary());
    const bool movable = world.has<Transform>(primary);
    const bool pressed = hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left);

    GizmoPlace place;
    if (movable) {
        const Transform at = worldTransform(world, primary);
        place.center = at.position;
        place.flat = flat_;
        if (tools.local || tools.tool == Tool::Scale) place.axes = at.rotation;
        place.size = view.unitsPerPixel(at.position) * 95 * ImGui::GetFontSize() / 15;
    }
    if (drag_ && (!ImGui::IsMouseDown(ImGuiMouseButton_Left) || !movable)) {
        drag_.reset();
        dragged_.clear();
        scene.endGesture();
    }
    if (drag_) {
        const float snap = !tools.snap                   ? 0
                           : tools.tool == Tool::Move    ? tools.moveSnap
                           : tools.tool == Tool::Rotate  ? tools.turnSnap
                                                         : tools.scaleSnap;
        const GizmoDelta delta = drag_->update(view.toRay(mouse), snap);
        std::vector<std::pair<ObjectId, Transform>> moved;
        for (const auto& [object, start] : dragged_) {
            if (!scene.exists(object)) continue;
            Transform result = drag_->apply(start, delta);
            if (const ObjectId parent = scene.parent(object); parent != kSceneRoot)
                result = relativeTo(worldTransform(world, scene.entity(parent)), result);
            result.position = tidy(result.position);
            result.scale = tidy(result.scale);
            moved.emplace_back(object, result);
        }
        workspace.later([&scene, moved = std::move(moved)] { scene.setTransforms(moved); });
    } else if (movable) {
        handle_ = hovered && !flying_ ? pickHandle(tools.tool, place, view.toRay(mouse)) : Handle::None;
        if (pressed && handle_ != Handle::None) {
            drag_.emplace(tools.tool, handle_, place, view.toRay(mouse), camera_.forward());
            dragged_.clear();
            for (const ObjectId object : scene.topmost(workspace.selection()))
                dragged_.emplace_back(object, worldTransform(world, scene.entity(object)));
        }
    } else {
        handle_ = Handle::None;
    }
    if (movable) drawGizmo(list, view, tools.tool, place, handle_);

    if (pressed && !drag_) {
        const ObjectId object = pick(workspace, renderer, view, mouse).object;
        workspace.later([&workspace, object, toggle = ImGui::GetIO().KeyCtrl] {
            if (toggle && object) workspace.toggle(object);
            else if (!toggle) workspace.select(object ? std::vector{object} : std::vector<ObjectId>{});
        });
        if (object && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) openPart(workspace, object);
    }
}

void Viewport::frame(const Workspace& workspace, SceneRenderer& renderer) {
    const SceneDocument& scene = workspace.document;
    const Entity entity = scene.entity(workspace.primary());
    if (!scene.world().alive(entity)) return;
    const Transform place = worldTransform(scene.world(), entity);
    float radius = 2;
    if (const Model* model = scene.world().find<Model>(entity)) {
        const Bounds bounds = renderer.bounds(model->asset);
        const Vec3 reach{std::max(-bounds.low.x, bounds.high.x), std::max(-bounds.low.y, bounds.high.y),
                         std::max(-bounds.low.z, bounds.high.z)};
        radius = std::max(length(reach * place.scale), 0.5f);
    }
    if (const Terrain* terrain = scene.world().find<Terrain>(entity))
        if (const TerrainPtr data = workspace.game.terrains.find(terrain->asset)) radius = data->width() * 0.3f;
    Vec3 center = place.position;
    if (const WorldPart* part = scene.world().find<WorldPart>(entity)) radius = length(part->size * place.scale) * 0.4f;
    if (const Sprite* sprite = scene.world().find<Sprite>(entity)) {
        const Transform shown = renderer.spritePlace(scene.world(), entity, *sprite, camera_);
        center = shown.position;
        radius = std::max(length(Vec3{shown.scale.x, shown.scale.y, 0}) * 0.5f, 0.5f);
    }
    if (const Tiles* tiles = scene.world().find<Tiles>(entity))
        if (const TilesPtr map = workspace.game.tiles.find(tiles->asset)) {
            const Transform shown = renderer.tilesPlace(scene.world(), entity, *tiles, *map);
            center = shown.position;
            radius = std::max(shown.scale.y * 0.5f, shown.scale.x * 0.3f);
        }
    if (flat_) {
        center_ = {center.x, center.y, 0};
        height_ = std::clamp(radius * 2.4f, 1.0f, 2000.0f);
        return;
    }
    camera_.position = center - camera_.forward() * (radius * 2.4f);
}

} // namespace eng
