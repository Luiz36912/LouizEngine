#include <engine/gui/resolve.h>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <stdexcept>
#include <system_error>

namespace eng {
namespace {

constexpr size_t kMaxItems = 200; // por lista

// Um valor errado vindo de script não derruba a tela.
Color8 colorOf(const GuiTemplate& text, const GuiScope& scope) {
    try {
        return parseGuiColor(text.expand(scope));
    } catch (const std::runtime_error&) {
        return {255, 0, 255, 255}; // magenta, como nos modelos com problema
    }
}

double numberOf(const GuiTemplate& text, const GuiScope& scope) {
    const std::string digits = text.expand(scope);
    double value = 0;
    const auto parsed = std::from_chars(digits.data(), digits.data() + digits.size(), value);
    return parsed.ec == std::errc{} && std::isfinite(value) ? value : 0;
}

void resolveList(const std::vector<GuiElement>& elements, const GuiScope& scope, std::vector<GuiNode>& out);

void resolveOne(const GuiElement& element, const GuiScope& scope, std::vector<GuiNode>& out) {
    if (!element.visible.test(scope)) return;
    GuiNode& node = out.emplace_back();
    node.element = &element;
    node.text = element.text.expand(scope);
    const bool video = element.type == GuiElement::Type::Video;
    node.image = (video ? element.video : element.image).expand(scope);
    node.quads = element.quads.expand(scope);
    node.chosen = element.chosen.expand(scope);
    node.click = (video ? element.end : element.click).expand(scope);
    node.left = element.left.expand(scope);
    node.right = element.right.expand(scope);
    node.hint = element.hint.expand(scope);
    if (element.type == GuiElement::Type::Input) node.start = element.value.expand(scope);
    node.focus = element.focus && element.focus->test(scope);
    node.color = colorOf(element.color, scope);
    node.textColor = colorOf(element.textColor, scope);
    if (element.type == GuiElement::Type::Bar) {
        node.background = colorOf(element.background, scope);
        const double max = numberOf(element.max, scope);
        node.fraction = max > 0 ? static_cast<float>(std::clamp(numberOf(element.value, scope) / max, 0.0, 1.0)) : 0;
    }
    if (element.type == GuiElement::Type::Slider) {
        node.background = colorOf(element.background, scope);
        node.least = static_cast<float>(numberOf(element.min, scope));
        node.most = std::max(static_cast<float>(numberOf(element.max, scope)), node.least);
        node.now = std::clamp(static_cast<float>(numberOf(element.value, scope)), node.least, node.most);
        node.fraction = node.most > node.least ? (node.now - node.least) / (node.most - node.least) : 0;
    }
    const auto pick = [&](const GuiTemplate& value, float fixed) {
        constexpr double kFar = 1e6; // longe da tela, mas ainda com precisão
        return value.empty() ? fixed : static_cast<float>(std::clamp(numberOf(value, scope), -kFar, kFar));
    };
    node.position = {pick(element.positionX, element.position.x), pick(element.positionY, element.position.y)};
    node.asked = {pick(element.sizeX, element.size.x), pick(element.sizeY, element.size.y)};
    if (!element.rotation.empty()) node.rotation = static_cast<float>(std::fmod(numberOf(element.rotation, scope), 360));
    std::vector<GuiNode> children; // fora de node: out pode crescer
    resolveList(element.children, scope, children);
    node.children = std::move(children);
}

void resolveList(const std::vector<GuiElement>& elements, const GuiScope& scope, std::vector<GuiNode>& out) {
    for (const GuiElement& element : elements) {
        if (element.items.empty()) {
            resolveOne(element, scope, out);
            continue;
        }
        const Json* list = scope.find(element.items);
        if (!list || !list->isArray()) continue;
        const size_t count = std::min(list->items().size(), kMaxItems);
        for (size_t i = 0; i < count; ++i) {
            const GuiScope inner{scope.state, &list->at(i), Json(static_cast<uint32_t>(i + 1)), &scope};
            resolveOne(element, inner, out);
        }
    }
}

bool contains(const std::vector<GuiNode>& nodes, const GuiClick& click) {
    return std::ranges::any_of(nodes, [&](const GuiNode& node) {
        const bool sends = click.action == node.click || click.action == node.left || click.action == node.right;
        return (node.element->id == click.element && !click.action.empty() && sends) || contains(node.children, click);
    });
}

} // namespace

std::vector<GuiNode> resolveGui(const GuiScreen& screen, const GuiState& state) {
    std::vector<GuiNode> result;
    resolveList(screen.elements, {&state, nullptr, {}, nullptr}, result);
    return result;
}

bool possibleClick(const GuiClick& click, const GuiLibrary& library, const GuiState& state) {
    const GuiScreen* screen = library.find(click.screen);
    if (!screen || !state.shown(*screen) || click.action.empty()) return false;
    if (click.element == GuiClick::kBack) {
        const auto sends = [&](const GuiTemplate& action) { return action.expand({&state, nullptr, {}, nullptr}) == click.action; };
        return sends(screen->back) || std::ranges::any_of(screen->keys, [&](const auto& key) { return sends(key.second); });
    }
    return contains(resolveGui(*screen, state), click);
}

} // namespace eng
