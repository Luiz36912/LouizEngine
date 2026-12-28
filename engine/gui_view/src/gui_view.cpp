#include <engine/gui_view/gui_view.h>

#include "dot_letters.h"

#include <engine/core/file.h>
#include <engine/core/log.h>
#include <engine/platform/image.h>
#include <engine/scene/components.h>
#include <engine/scene/hierarchy.h>
#include <engine/ui/ui.h>

#include <imgui_internal.h> // foco inicial e limites da janela

#include <algorithm>
#include <cmath>
#include <exception>
#include <iterator>
#include <numbers>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace eng {
namespace {

using Type = GuiElement::Type;
using Align = GuiElement::Align;

ImU32 packed(Color8 color, float brightness = 1) {
    const auto part = [&](uint8_t value) {
        return static_cast<ImU32>(std::clamp(std::lround(static_cast<float>(value) * brightness), 0L, 255L));
    };
    return IM_COL32(part(color.r), part(color.g), part(color.b), color.a);
}

float shift(Align align, float room) {
    return align == Align::Start ? 0 : align == Align::Center ? room / 2 : room;
}

float scaleOf(ImVec2 size) { return std::min(size.y / 720, size.x / 960); } // cabe também em janelas estreitas

const char* endOf(const std::string& text) { return text.data() + text.size(); }

// Em torno do meio, no sentido do relógio.
void drawTurned(ImTextureRef texture, ImVec2 low, ImVec2 high, float degrees, ImU32 color) {
    const float turn = degrees * std::numbers::pi_v<float> / 180, c = std::cos(turn), s = std::sin(turn);
    const ImVec2 middle{(low.x + high.x) / 2, (low.y + high.y) / 2}, half{(high.x - low.x) / 2, (high.y - low.y) / 2};
    const auto corner = [&](float x, float y) {
        return ImVec2{middle.x + x * half.x * c - y * half.y * s, middle.y + x * half.x * s + y * half.y * c};
    };
    ImGui::GetWindowDrawList()->AddImageQuad(texture, corner(-1, -1), corner(1, -1), corner(1, 1), corner(-1, 1), {0, 0}, {1, 0}, {1, 1},
                                             {0, 1}, color);
}

} // namespace

GuiView::GuiView(rhi::Device& device, Audio* audio, std::filesystem::path assetDir)
    : device_(device), audio_(audio), assetDir_(std::move(assetDir)) {}

GuiView::~GuiView() {
    for (const auto& [name, loaded] : images_)
        if (loaded.texture) device_.destroy(loaded.texture);
    for (const auto& [name, loaded] : fonts_)
        if (loaded) ImGui::GetIO().Fonts->RemoveFont(loaded);
    ImGui::GetIO().ConfigFlags &= ~ImGuiConfigFlags_NavEnableKeyboard;
}

GuiView::Image& GuiView::image(const std::string& asset) {
    const auto found = images_.find(asset);
    if (found != images_.end()) {
        found->second.usedAt = ImGui::GetTime();
        return found->second;
    }
    Image& loaded = images_[asset];
    loaded.usedAt = ImGui::GetTime();
    if (asset.empty()) return loaded;
    try {
        const ImageData pixels = decodeImage(readFile(resolveInside(assetDir_, asset)));
        loaded.texture = device_.createTexture(pixels);
        loaded.size = {static_cast<float>(pixels.size.width), static_cast<float>(pixels.size.height)};
    } catch (const std::exception& error) {
        log::error("Imagem \"{}\": {}", asset, error.what());
    }
    return loaded;
}

void GuiView::forgetImages() {
    constexpr double kIdle = 30; // segundos fora da tela
    const double now = ImGui::GetTime();
    for (auto& [key, figures] : figures_)
        for (Image* used : figures.images)
            if (used) used->usedAt = now;
    std::erase_if(images_, [&](const auto& entry) {
        if (now - entry.second.usedAt < kIdle) return false;
        device_.destroy(entry.second.texture);
        return true;
    });
}

ImFont* GuiView::font(const std::string& asset) {
    if (asset.empty()) return ImGui::GetFont();
    const auto found = fonts_.find(asset);
    if (found != fonts_.end()) return found->second ? found->second : ImGui::GetFont();
    ImFont*& loaded = fonts_[asset];
    try {
        const std::filesystem::path file = resolveInside(assetDir_, asset);
        if (!std::filesystem::exists(file)) throw std::runtime_error("arquivo não encontrado");
        loaded = file.extension() == ".json" ? addDotLetters(assetDir_, file) : ImGui::GetIO().Fonts->AddFontFromFileTTF(toUtf8(file).c_str());
        if (!loaded) throw std::runtime_error("não é uma fonte TTF ou OTF");
    } catch (const std::exception& error) {
        log::error("Fonte \"{}\": {}", asset, error.what());
    }
    return loaded ? loaded : ImGui::GetFont();
}

GuiPoint GuiView::measure(const GuiNode& node, float wrap, float scale) {
    const GuiElement& element = *node.element;
    if (element.type == Type::Image) return image(node.image).size;
    if (element.type == Type::Video) return {}; // ainda não se sabe: precisa de size ou fill
    if (element.type == Type::Quads) return element.units;
    if (element.type == Type::Input) return {0, element.textSize};
    const ImVec2 size = font(element.font)->CalcTextSizeA(element.textSize * scale, FLT_MAX, wrap * scale,
                                                         node.text.data(), endOf(node.text));
    return {size.x / scale, size.y / scale};
}

// O ImGui só conhece as setas, o Enter e os controles que ele mesmo lê; aqui os comandos do jogo viram essas teclas.
void GuiView::feedKeys(const Input& input, const Commands& commands, bool typed) {
    constexpr ImGuiKey kKeys[]{ImGuiKey_UpArrow, ImGuiKey_DownArrow, ImGuiKey_LeftArrow, ImGuiKey_RightArrow, ImGuiKey_Enter};
    static_assert(std::size(kKeys) + 1 == std::extent_v<decltype(padDown_)>);
    bool down[6]{};
    for (const Gamepad& pad : input.gamepads) {
        down[0] |= pad.down(GamepadButton::DpadUp) || pad.left.y > 0.6f;
        down[1] |= pad.down(GamepadButton::DpadDown) || pad.left.y < -0.6f;
        down[2] |= pad.down(GamepadButton::DpadLeft) || pad.left.x < -0.6f;
        down[3] |= pad.down(GamepadButton::DpadRight) || pad.left.x > 0.6f;
        down[4] |= pad.down(GamepadButton::South);
        down[5] |= pad.down(GamepadButton::East) || pad.down(GamepadButton::Start);
    }
    if (!typed) {
        down[0] |= commands.move.y > 0.6f;
        down[1] |= commands.move.y < -0.6f;
        down[2] |= commands.move.x < -0.6f;
        down[3] |= commands.move.x > 0.6f;
        // A mesma ação pode ser também o botão do mouse, que já escolhe sozinho.
        down[4] |= !accept_.empty() && commands.pressed && !ImGui::IsMouseDown(ImGuiMouseButton_Left) && commands.pressed(accept_);
    }
    for (size_t i = 0; i < std::size(kKeys); ++i)
        if (down[i] != padDown_[i] && (modal() || !down[i])) ImGui::GetIO().AddKeyEvent(kKeys[i], down[i]);
    back_ = down[5] && !padDown_[5];
    std::ranges::copy(down, padDown_);
}

void GuiView::drawLabels(World& world, const Camera& camera, Entity hidden, ImVec2 corner, ImVec2 size, const Shift& shift) {
    const Mat4 view = camera.projection(size.x / size.y) * camera.view();
    const float scale = scaleOf(size);
    ImDrawList& list = *ImGui::GetWindowDrawList();
    list.PushClipRect(corner, {corner.x + size.x, corner.y + size.y}, true);
    world.each<const Label>([&](Entity entity, const Label& label) {
        if (entity == hidden || label.text.empty() || !world.has<Transform>(entity)) return;
        Vec3 point = worldTransform(world, entity).position + Vec3{0, label.height, 0};
        if (shift) point += shift(entity);
        const float distance = camera.distanceTo(point);
        const Vec4 clip = view * toVec4(point, 1);
        if (!(distance < label.distance) || clip.w < camera.nearPlane) return;

        const std::string& text = label.text.text();
        const float pixels = std::clamp(label.size, 4.0f, 200.0f) * scale;
        const ImVec2 extent = ImGui::GetFont()->CalcTextSizeA(pixels, FLT_MAX, 0, text.data(), endOf(text));
        const ImVec2 at{std::round(corner.x + (clip.x / clip.w + 1) * 0.5f * size.x - extent.x / 2),
                        std::round(corner.y + (1 - clip.y / clip.w) * 0.5f * size.y - extent.y)};
        const float fade = std::clamp((1 - distance / label.distance) * 5, 0.0f, 1.0f); // some aos poucos
        Color8 color = label.color;
        color.a = static_cast<uint8_t>(static_cast<float>(color.a) * fade);
        const float offset = std::max(pixels / 14, 1.0f);
        list.AddText(ImGui::GetFont(), pixels, {at.x + offset, at.y + offset}, packed({0, 0, 0, color.a}), text.data(), endOf(text));
        list.AddText(ImGui::GetFont(), pixels, at, packed(color), text.data(), endOf(text));
    });
    list.PopClipRect();
}

void GuiView::drawText(const GuiNode& node, const Place& place, Color8 color) {
    if (node.text.empty()) return;
    const GuiElement& element = *node.element;
    ImFont* chosen = font(element.font);
    const float pixels = element.textSize * place.scale;
    const GuiPoint inner{node.size.x - element.padding.x * 2, node.size.y - element.padding.y * 2};
    const float wrap = node.asked.x > 0 && element.type == Type::Text ? std::max(inner.x, 1.0f) * place.scale : 0;
    const ImVec2 extent = chosen->CalcTextSizeA(pixels, FLT_MAX, wrap, node.text.data(), endOf(node.text));
    ImVec2 at = place.at({node.at.x + element.padding.x, node.at.y + element.padding.y});
    at.x = std::round(at.x + shift(element.align, inner.x * place.scale - extent.x));
    at.y = std::round(at.y + (inner.y * place.scale - extent.y) / 2);
    ImDrawList& list = *ImGui::GetWindowDrawList();
    if (element.shadow) {
        const float offset = std::max(pixels / 14, 1.0f);
        list.AddText(chosen, pixels, {at.x + offset, at.y + offset}, packed({0, 0, 0, color.a}), node.text.data(),
                     endOf(node.text), wrap);
    }
    list.AddText(chosen, pixels, at, packed(color), node.text.data(), endOf(node.text), wrap);
}

bool GuiView::drawVideo(const PieceKey& key, const GuiNode& node, const Place& place) {
    const GuiElement& element = *node.element;
    PlayingVideo& video = videos_[key];
    video.seen = true;
    if (node.image.empty()) {
        video.player.reset();
        return false;
    }
    if (!video.player || video.player->asset() != node.image) {
        video.player = std::make_unique<VideoPlayer>(device_, audio_, assetDir_, node.image, VideoOptions{.loop = element.loop, .volume = element.volume, .group = VolumeGroup::Voices});
        video.told = false;
    }
    VideoPlayer& player = *video.player;
    player.update(ImGui::GetIO().DeltaTime);
    if (player.texture()) { // inteiro e sem distorcer, no meio do espaço que houver
        const auto width = static_cast<float>(player.size().width), height = static_cast<float>(player.size().height);
        const float fit = std::min(node.size.x / width, node.size.y / height);
        const GuiPoint at{node.at.x + (node.size.x - width * fit) / 2, node.at.y + (node.size.y - height * fit) / 2};
        ImGui::GetWindowDrawList()->AddImageRounded(uiTexture(player.texture()), place.at(at), place.at({at.x + width * fit, at.y + height * fit}),
                                                    {0, 0}, {1, 1}, packed(node.color), element.radius * place.scale);
    }
    return player.ended() && !std::exchange(video.told, true);
}

void GuiView::drawFigures(const PieceKey& key, const GuiNode& node, const Place& place) {
    const GuiElement& element = *node.element;
    Figures& figures = figures_[key];
    figures.seen = true;
    if (node.quads != figures.text) {
        figures.text = node.quads;
        figures.quads.clear();
        try {
            figures.quads = readGuiQuads(node.quads);
        } catch (const std::runtime_error& error) {
            if (!std::exchange(figures.told, true)) log::error("Figuras de \"{}\": {}", std::get<0>(key), error.what());
        }
    }
    // As imagens que nenhuma figura usou ainda são lidas aos poucos. Todas ficam na memória enquanto a peça estiver na tela.
    figures.images.resize(element.images.size());
    const auto get = [&](size_t i) -> const Image& {
        if (!figures.images[i]) figures.images[i] = &image(element.images[i]);
        return *figures.images[i];
    };
    while (figures.next < figures.images.size() && figures.images[figures.next]) ++figures.next;
    if (figures.next < figures.images.size()) get(figures.next);

    const ImVec2 low = place.at(node.at), high = place.at({node.at.x + node.size.x, node.at.y + node.size.y});
    const GuiPoint unit{(high.x - low.x) / element.units.x, (high.y - low.y) / element.units.y};
    ImDrawList& list = *ImGui::GetWindowDrawList();
    list.PushClipRect(low, high, true);
    ImTextureID current = 0;
    for (const GuiQuad& quad : figures.quads) {
        if (quad.image > element.images.size()) continue;
        const Image* const shown = quad.image > 0 ? &get(quad.image - size_t{1}) : nullptr;
        if (shown && !shown->texture) continue; // o arquivo tem problema, e já foi avisado
        constexpr UiBlend kBlends[]{UiBlend::Cover, UiBlend::Add, UiBlend::Subtract};
        const ImTextureRef look = uiFigure(shown ? shown->texture : rhi::TextureHandle{}, !element.smooth, kBlends[static_cast<size_t>(quad.blend)], quad.bright);
        if (look.GetTexID() != current) {
            if (current) list.PopTexture();
            list.PushTexture(look);
            current = look.GetTexID();
        }
        list.PrimReserve(6, 4);
        for (const ImDrawIdx corner : {0u, 1u, 2u, 1u, 3u, 2u}) list.PrimWriteIdx(list._VtxCurrentIdx + corner);
        for (const GuiQuad::Corner& corner : quad.corners) {
            const auto tint = [](uint8_t own, uint8_t whole) { return static_cast<ImU32>((own * whole + 127) / 255); };
            const ImVec2 uv = shown ? ImVec2{corner.image.x / shown->size.x, corner.image.y / shown->size.y} : ImVec2{};
            list.PrimWriteVtx({low.x + corner.at.x * unit.x, low.y + corner.at.y * unit.y}, uv,
                              IM_COL32(tint(corner.color.r, node.color.r), tint(corner.color.g, node.color.g), tint(corner.color.b, node.color.b),
                                       tint(corner.color.a, node.color.a)));
        }
    }
    if (current) list.PopTexture();
    list.PopClipRect();
}

void GuiView::upload(rhi::CommandList& commands) {
    for (auto& [key, video] : videos_)
        if (video.player) video.player->upload(commands);
}

std::vector<const VideoPlayer*> GuiView::videos() const {
    std::vector<const VideoPlayer*> result;
    for (const auto& [key, video] : videos_)
        if (video.player) result.push_back(video.player.get());
    return result;
}

void GuiView::drawSubtitles(std::span<const std::string> texts, ImVec2 corner, ImVec2 size) {
    const float scale = scaleOf(size);
    if (!(scale > 0)) return;
    constexpr float kText = 26, kBottom = 56, kPadding = 8, kGap = 6; // em pontos
    ImFont* font = ImGui::GetFont();
    ImDrawList& list = *ImGui::GetWindowDrawList();
    const float pixels = kText * scale, widest = std::min(900 * scale, size.x * 0.9f);
    float bottom = corner.y + size.y - kBottom * scale;
    for (size_t i = texts.size(); i-- > 0;) { // de baixo para cima
        std::vector<std::pair<const char*, const char*>> lines;
        const char* const end = endOf(texts[i]);
        for (const char* at = texts[i].data(); at < end;) {
            const char* stop = font->CalcWordWrapPosition(pixels, at, end, widest);
            if (stop == at) ++stop; // nem uma letra coube
            const char* const newline = std::find(at, stop, '\n');
            lines.emplace_back(at, newline);
            at = newline < stop ? newline + 1 : stop;
            if (newline == stop && at < end && (*at == ' ' || *at == '\n')) ++at;
        }
        float width = 0;
        for (const auto& [first, last] : lines) width = std::max(width, font->CalcTextSizeA(pixels, FLT_MAX, 0, first, last).x);
        const float height = static_cast<float>(lines.size()) * pixels, pad = kPadding * scale, middle = corner.x + size.x / 2;
        const float top = bottom - height - pad * 2;
        list.AddRectFilled({middle - width / 2 - pad * 2, top}, {middle + width / 2 + pad * 2, bottom}, IM_COL32(0, 0, 0, 170), pad);
        float y = top + pad;
        for (const auto& [first, last] : lines) {
            const float half = font->CalcTextSizeA(pixels, FLT_MAX, 0, first, last).x / 2;
            list.AddText(font, pixels, {std::round(middle - half), std::round(y)}, IM_COL32_WHITE, first, last);
            y += pixels;
        }
        bottom = top - kGap * scale;
    }
}

void GuiView::play(const std::string& sound) {
    if (audio_ && !sound.empty()) audio_->play(StringId(sound), {.volume = 0.7f});
}

GuiView::Press GuiView::press(const GuiNode& node, const Place& place, bool enabled, bool usesSides) {
    const ImVec2 low = place.at(node.at);
    const ImVec2 high = place.at({node.at.x + node.size.x, node.at.y + node.size.y});
    Press result;
    if (!enabled || high.x - low.x < 1 || high.y - low.y < 1) return result;
    ImGui::SetCursorScreenPos(low);
    const bool ownLook = !node.chosen.empty(); // com imagem própria de escolhido, o contorno sobra
    if (ownLook) ImGui::PushStyleColor(ImGuiCol_NavCursor, IM_COL32_BLACK_TRANS);
    result.clicked = ImGui::InvisibleButton("botão", {high.x - low.x, high.y - low.y}, ImGuiButtonFlags_EnableNav);
    if (ownLook) ImGui::PopStyleColor();
    const ImGuiID id = ImGui::GetItemID();
    keptSeen_ |= id == kept_;
    const bool pointed = ImGui::IsItemHovered();
    result.held = ImGui::IsItemActive();
    hovered_ |= pointed || result.held;
    if (opening_ && (!focused_ || node.focus)) { // já aparece escolhido: Enter e Xis (A) servem sem apertar uma seta antes
        focused_ = true;
        ImGui::SetFocusID(id, ImGui::GetCurrentWindow());
        ImGui::SetNavCursorVisible(true);
        ImGui::GetCurrentContext()->NavHighlightItemUnderNav = true;
    }
    pointed_ |= pointed;
    result.chosen = pointed || result.held || (idle_ && id == kept_);
    if (pointed || (result.chosen && !chosen_)) {
        chosen_ = id;
        hint_ = node.hint;
    }
    result.brightness = result.held ? 0.8f : pointed ? 1.2f : 1.0f;
    if (result.chosen && usesSides) // com dono, as setas não passam a outro botão
        for (const auto& [key, side] : {std::pair{ImGuiKey_LeftArrow, -1}, std::pair{ImGuiKey_RightArrow, 1}}) {
            if (ImGui::IsKeyPressed(key, ImGuiInputFlags_Repeat, id)) result.side += side;
            ImGui::SetKeyOwner(key, id);
        }
    return result;
}

void GuiView::drawPlate(const GuiNode& node, const Place& place, const Press& press) {
    const std::string& shown = press.chosen && !node.chosen.empty() ? node.chosen : node.image;
    if (shown.empty()) return;
    if (const Image& loaded = image(shown); loaded.texture)
        ImGui::GetWindowDrawList()->AddImageRounded(uiTexture(loaded.texture), place.at(node.at), place.at({node.at.x + node.size.x, node.at.y + node.size.y}),
                                                    {0, 0}, {1, 1}, IM_COL32_WHITE, node.element->radius * place.scale);
}

std::string GuiView::drawButton(const GuiNode& node, const Place& place, bool enabled) {
    const Press now = press(node, place, enabled, !node.left.empty() || !node.right.empty());
    const ImVec2 low = place.at(node.at);
    const ImVec2 high = place.at({node.at.x + node.size.x, node.at.y + node.size.y});
    if (node.color.a > 0) ImGui::GetWindowDrawList()->AddRectFilled(low, high, packed(node.color, now.brightness), node.element->radius * place.scale);
    drawPlate(node, place, now);
    drawText(node, place, node.textColor);
    if (now.side != 0) return now.side < 0 ? node.left : node.right;
    if (!now.clicked) return {};
    constexpr float kBack = 0.25f; // com o mouse, o começo do botão é a seta para a esquerda
    if (!node.left.empty() && ImGui::IsMouseReleased(ImGuiMouseButton_Left) && ImGui::GetIO().MousePos.x < low.x + (high.x - low.x) * kBack) return node.left;
    return node.click.empty() ? node.right : node.click;
}

std::optional<float> GuiView::drawSlider(const GuiNode& node, const Place& place, bool enabled) {
    const GuiElement& element = *node.element;
    const Press now = press(node, place, enabled, true);
    drawPlate(node, place, now);
    const ImVec2 low = place.at({node.at.x + element.padding.x, node.at.y + element.padding.y});
    const ImVec2 high = place.at({node.at.x + node.size.x - element.padding.x, node.at.y + node.size.y - element.padding.y});
    const float width = std::max(high.x - low.x, 1.0f), at = low.x + width * node.fraction, radius = element.radius * place.scale;
    const float half = 4 * place.scale, tall = std::min(6 * place.scale, element.padding.y * place.scale); // do marcador: passa um pouco do trilho
    ImDrawList& list = *ImGui::GetWindowDrawList();
    list.AddRectFilled(low, high, packed(node.background), radius);
    list.PushClipRect(low, {at, high.y}, true);
    list.AddRectFilled(low, high, packed(node.color, now.brightness), radius);
    list.PopClipRect();
    list.AddRectFilled({at - half, low.y - tall}, {at + half, high.y + tall}, packed(node.textColor, now.brightness), std::min(radius, half));

    const bool dragged = now.held && ImGui::IsMouseDown(ImGuiMouseButton_Left);
    if (!dragged) slid_.reset();
    if (!dragged && now.side == 0) return std::nullopt;
    const float wanted = dragged ? node.least + (ImGui::GetIO().MousePos.x - low.x) / width * (node.most - node.least)
                                 : node.now + static_cast<float>(now.side) * element.step;
    const float value = std::clamp(node.least + std::round((wanted - node.least) / element.step) * element.step, node.least, node.most);
    if (value == node.now || (dragged && value == slid_)) return std::nullopt; // o servidor pode demorar a responder: pede uma vez só
    if (dragged) slid_ = value;
    return value;
}

bool GuiView::drawInput(const GuiScreen& screen, const GuiNode& node, const Place& place, bool enabled) {
    const GuiElement& element = *node.element;
    const auto [typed, fresh] = typed_[screen.name].try_emplace(element.name);
    std::string& text = typed->second;
    if (fresh) text = node.start;
    std::vector<char> buffer(size_t{element.maxLength} + 1);
    std::ranges::copy(text.substr(0, element.maxLength), buffer.begin());

    const ImVec2 low = place.at(node.at);
    ImGui::SetCursorScreenPos(low);
    ImGui::PushFont(font(element.font), element.textSize * place.scale / ImGui::GetStyle().FontScaleDpi);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {element.padding.x * place.scale, element.padding.y * place.scale});
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, element.radius * place.scale);
    ImGui::PushStyleColor(ImGuiCol_FrameBg, packed(node.color));
    ImGui::PushStyleColor(ImGuiCol_Text, packed(node.textColor));
    Color8 faint = node.textColor;
    faint.a /= 2;
    ImGui::PushStyleColor(ImGuiCol_TextDisabled, packed(faint));
    ImGui::SetNextItemWidth(node.size.x * place.scale);
    ImGui::BeginDisabled(!enabled);
    const bool entered = ImGui::InputTextWithHint("##campo", node.text.c_str(), buffer.data(), buffer.size(),
                                                  ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::EndDisabled();
    hovered_ |= ImGui::IsItemHovered() || ImGui::IsItemActive();
    typing_ |= ImGui::IsItemActive();
    ImGui::PopStyleColor(3);
    ImGui::PopStyleVar(2);
    ImGui::PopFont();
    text = buffer.data();
    return entered;
}

void GuiView::drawNodes(const GuiScreen& screen, const std::vector<GuiNode>& nodes, const Place& place, bool enabled,
                        std::vector<GuiClick>& clicks) {
    ImDrawList& list = *ImGui::GetWindowDrawList();
    const GuiElement* previous = nullptr;
    int repeated = 0;
    for (const GuiNode& node : nodes) {
        const GuiElement& element = *node.element;
        repeated = previous == &element ? repeated + 1 : 0;
        previous = &element;
        const ImVec2 low = place.at(node.at);
        const ImVec2 high = place.at({node.at.x + node.size.x, node.at.y + node.size.y});
        const float radius = element.radius * place.scale;
        ImGui::PushID(element.id); // o mesmo de um quadro para outro, ainda que outras peças sumam
        ImGui::PushID(repeated);
        bool clicked = false;
        std::string action = node.click;
        Json fields = Json::object();
        switch (element.type) {
        case Type::Panel:
            if (node.color.a > 0) list.AddRectFilled(low, high, packed(node.color), radius);
            break;
        case Type::Text: drawText(node, place, node.color); break;
        case Type::Image:
            if (const Image& loaded = image(node.image); loaded.texture && node.rotation != 0)
                drawTurned(uiTexture(loaded.texture, !element.smooth), low, high, node.rotation, packed(node.color));
            else if (loaded.texture)
                list.AddImageRounded(uiTexture(loaded.texture, !element.smooth), low, high, {0, 0}, {1, 1}, packed(node.color), radius);
            break;
        case Type::Bar:
            list.AddRectFilled(low, high, packed(node.background), radius);
            if (node.fraction > 0) { // recorta em vez de encolher, para a ponta continuar redonda
                list.PushClipRect(low, {low.x + (high.x - low.x) * node.fraction, high.y}, true);
                list.AddRectFilled(low, high, packed(node.color), radius);
                list.PopClipRect();
            }
            break;
        case Type::Quads: drawFigures({screen.name, element.id, repeated}, node, place); break;
        case Type::Video: clicked = drawVideo({screen.name, element.id, repeated}, node, place); break;
        case Type::Button:
            action = drawButton(node, place, enabled);
            clicked = true;
            break;
        case Type::Slider:
            if (const auto value = drawSlider(node, place, enabled)) {
                fields.set(element.name, static_cast<double>(*value));
                clicked = true;
            }
            break;
        case Type::Input: clicked = drawInput(screen, node, place, enabled); break;
        }
        if (clicked && !action.empty()) clicks.push_back({screen.name, element.id, std::move(action), std::move(fields)});
        if (element.clip) ImGui::PushClipRect(low, high, true);
        drawNodes(screen, node.children, place, enabled, clicks);
        if (element.clip) ImGui::PopClipRect();
        ImGui::PopID();
        ImGui::PopID();
    }
}

std::vector<GuiClick> GuiView::draw(const GuiLibrary& library, const GuiState& state, const Input& input, ImVec2 corner,
                                    ImVec2 size, const Commands& commands) {
    const Place place{corner, scaleOf(size)};
    const bool typed = std::exchange(typing_, false);
    hovered_ = false;
    forgetImages();
    for (auto& [key, video] : videos_) video.seen = false;
    for (auto& [key, figures] : figures_) figures.seen = false;
    feedKeys(input, commands, typed);
    if (!(place.scale > 0)) return {};

    const GuiScreen* top = nullptr; // a tela modal da frente
    music_ = 1;
    for (const GuiScreen& screen : library.screens())
        if (state.shown(screen)) {
            music_ = std::min(music_, screen.music);
            if (screen.modal) top = &screen;
        } else {
            typed_.erase(screen.name);
        }
    const std::string name = top ? top->name : "";
    if (name != modal_) {
        modal_ = name;
        opening_ = top != nullptr;
        focused_ = false;
        chosen_ = 0;
        idle_ = false;
        hint_.clear();
        accept_ = top ? top->accept : "";
        if (top) ImGui::SetWindowFocus();
    }
    ImGuiIO& io = ImGui::GetIO();
    if (top) io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard; // setas e Enter escolhem botões
    else io.ConfigFlags &= ~ImGuiConfigFlags_NavEnableKeyboard;

    // Uma peça fora da imagem não pode criar barras de rolagem na janela em volta.
    ImGuiWindow& window = *ImGui::GetCurrentWindow();
    const ImVec2 cursor = window.DC.CursorPos;
    const ImVec2 extent = window.DC.CursorMaxPos;
    ImGui::PushClipRect(corner, {corner.x + size.x, corner.y + size.y}, true);

    std::vector<GuiClick> clicks;
    const ImGuiID before = kept_ = std::exchange(chosen_, 0);
    pointed_ = keptSeen_ = false;
    const GuiPoint area{size.x / place.scale, size.y / place.scale};
    bool below = top != nullptr; // atrás da tela modal, nada responde
    for (const GuiScreen& screen : library.screens()) {
        if (!state.shown(screen)) continue;
        if (&screen == top) below = false;
        std::vector<GuiNode> nodes = resolveGui(screen, state);
        arrangeGui(nodes, area, [&](const GuiNode& node, float wrap) { return measure(node, wrap, place.scale); });
        ImGui::PushID(screen.name.c_str());
        drawNodes(screen, nodes, place, !below, clicks);
        ImGui::PopID();
    }
    std::erase_if(videos_, [](const auto& entry) { return !entry.second.seen; }); // a tela fechou
    std::erase_if(figures_, [](const auto& entry) { return !entry.second.seen; });
    const bool lost = top && !chosen_ && before && !keptSeen_; // o botão escolhido sumiu: escolhe outro no próximo quadro, como quando a tela abre
    if (!chosen_) chosen_ = before; // saiu dos botões: voltar ao mesmo não conta
    idle_ = !pointed_;
    if (top && !clicks.empty()) play(top->clickSound);
    else if (top && !opening_ && before && chosen_ != before) play(top->moveSound);
    opening_ = lost;
    if (lost) {
        focused_ = false;
        chosen_ = 0;
        hint_.clear();
    }
    if (top && top->wrap) { // o ImGui procura a partir da borda do conteúdo, que aqui é a da imagem
        window.ContentSize = {corner.x + size.x - window.DC.CursorStartPos.x, corner.y + size.y - window.DC.CursorStartPos.y};
        ImGui::NavMoveRequestTryWrapping(&window, ImGuiNavMoveFlags_LoopX | ImGuiNavMoveFlags_LoopY);
    }
    ImGui::PopClipRect();
    window.DC.CursorPos = cursor;
    window.DC.CursorMaxPos = extent;

    const bool back = top && (back_ || (ImGui::IsWindowFocused() && ImGui::IsKeyPressed(ImGuiKey_Escape, false)));
    if (back)
        if (std::string action = top->back.expand({&state, nullptr, {}, nullptr}); !action.empty()) {
            play(top->backSound);
            clicks.push_back({top->name, GuiClick::kBack, std::move(action), Json::object()});
        }
    if (top && !back && !typing_ && commands.pressed) // um botão do controle pode ser também o de voltar
        for (const auto& [key, click] : top->keys)
            if (commands.pressed(key)) clicks.push_back({top->name, GuiClick::kBack, click.expand({&state, nullptr, {}, nullptr}), Json::object()});
    for (GuiClick& click : clicks)
        for (const auto& [field, text] : typed_[click.screen]) click.fields.set(field, text);
    return clicks;
}

} // namespace eng
