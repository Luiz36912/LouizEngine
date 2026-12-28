#include <engine/gui/resolve.h>

#include <algorithm>
#include <cmath>
#include <utility>

namespace eng {
namespace {

using Layout = GuiElement::Layout;
using Align = GuiElement::Align;

// De dentro para fora: cada peça do tamanho pedido ou do conteúdo.
void measureNode(GuiNode& node, const GuiMeasure& measure) {
    const GuiElement& element = *node.element;
    GuiPoint content;
    if (element.type == GuiElement::Type::Panel) {
        const bool row = element.layout == Layout::Row;
        for (GuiNode& child : node.children) {
            measureNode(child, measure);
            const GuiPoint size = child.size;
            if (element.layout == Layout::Free) {
                content.x = std::max(content.x, size.x + std::abs(child.position.x));
                content.y = std::max(content.y, size.y + std::abs(child.position.y));
            } else if (row) {
                content = {content.x + size.x, std::max(content.y, size.y)};
            } else {
                content = {std::max(content.x, size.x), content.y + size.y};
            }
        }
        if (element.layout != Layout::Free && node.children.size() > 1)
            (row ? content.x : content.y) += element.gap * static_cast<float>(node.children.size() - 1);
    } else if (element.type != GuiElement::Type::Bar && element.type != GuiElement::Type::Slider) {
        content = measure(node, std::max(node.asked.x - element.padding.x * 2, 0.0f));
        if ((element.type == GuiElement::Type::Image || element.type == GuiElement::Type::Quads) && (node.asked.x > 0) != (node.asked.y > 0) && content.x > 0 && content.y > 0) // com uma medida só, a outra segue a imagem
            content = node.asked.x > 0 ? GuiPoint{node.asked.x, content.y * node.asked.x / content.x} : GuiPoint{content.x * node.asked.y / content.y, node.asked.y};
    }
    node.size = {node.asked.x > 0 ? node.asked.x : content.x + element.padding.x * 2,
                 node.asked.y > 0 ? node.asked.y : content.y + element.padding.y * 2};
}

float shift(Align align, float room) {
    return align == Align::Start ? 0 : align == Align::Center ? room / 2 : room;
}

void placeFree(GuiNode& node, GuiPoint corner, GuiPoint area) {
    const GuiElement& element = *node.element;
    if (element.fillWidth) node.size.x = area.x;
    if (element.fillHeight) node.size.y = area.y;
    node.at = {corner.x + element.anchor.x * (area.x - node.size.x) + node.position.x,
               corner.y + element.anchor.y * (area.y - node.size.y) + node.position.y};
}

// De fora para dentro: o lugar de cada filho, agora que o tamanho do pai é conhecido.
void placeChildren(GuiNode& node) {
    const GuiElement& element = *node.element;
    const GuiPoint corner{node.at.x + element.padding.x, node.at.y + element.padding.y};
    const GuiPoint area{std::max(node.size.x - element.padding.x * 2, 0.0f),
                        std::max(node.size.y - element.padding.y * 2, 0.0f)};
    if (element.layout == Layout::Free) {
        for (GuiNode& child : node.children) {
            placeFree(child, corner, area);
            placeChildren(child);
        }
        return;
    }

    // "along" é o eixo da fila; quem preenche nele divide o que sobrar.
    const bool row = element.layout == Layout::Row;
    const auto along = [row](GuiPoint& point) -> float& { return row ? point.x : point.y; };
    const auto across = [row](GuiPoint& point) -> float& { return row ? point.y : point.x; };
    const auto fillsAlong = [row](const GuiNode& child) { return row ? child.element->fillWidth : child.element->fillHeight; };
    const auto fillsAcross = [row](const GuiNode& child) { return row ? child.element->fillHeight : child.element->fillWidth; };
    GuiPoint room = area;
    float used = 0;
    float fillers = 0;
    for (GuiNode& child : node.children) {
        if (fillsAlong(child)) ++fillers;
        else used += along(child.size);
    }
    if (!node.children.empty()) used += element.gap * static_cast<float>(node.children.size() - 1);
    const float share = fillers > 0 ? std::max(along(room) - used, 0.0f) / fillers : 0;

    GuiPoint cursor = corner;
    for (GuiNode& child : node.children) {
        if (fillsAlong(child)) along(child.size) = share;
        if (fillsAcross(child)) across(child.size) = across(room);
        child.at = cursor;
        across(child.at) += shift(element.align, across(room) - across(child.size));
        child.at = {child.at.x + child.position.x, child.at.y + child.position.y};
        along(cursor) += along(child.size) + element.gap;
        placeChildren(child);
    }
}

} // namespace

void arrangeGui(std::vector<GuiNode>& nodes, GuiPoint area, const GuiMeasure& measure) {
    for (GuiNode& node : nodes) {
        measureNode(node, measure);
        placeFree(node, {}, area);
        placeChildren(node);
    }
}

} // namespace eng
