#include <engine/gui/quads.h>

#include <engine/core/base64.h>
#include <engine/core/bytes.h>

#include <format>
#include <stdexcept>

namespace eng {

std::vector<GuiQuad> readGuiQuads(std::string_view text) {
    constexpr float kParts = 16; // de cada medida
    const auto data = fromBase64(text);
    if (!data) throw std::runtime_error("as figuras não vieram de um buffer");
    if (data->size() % kGuiQuadBytes != 0)
        throw std::runtime_error(std::format("{} bytes de figuras, e cada uma tem {}", data->size(), kGuiQuadBytes));
    std::vector<GuiQuad> quads(data->size() / kGuiQuadBytes);
    ByteReader in(*data);
    for (GuiQuad& quad : quads) {
        for (GuiQuad::Corner& corner : quad.corners) {
            const auto place = [&] { return static_cast<float>(static_cast<int16_t>(in.u16())) / kParts; };
            corner.at.x = place();
            corner.at.y = place();
            corner.image.x = static_cast<float>(in.u16());
            corner.image.y = static_cast<float>(in.u16());
            corner.color.r = in.u8();
            corner.color.g = in.u8();
            corner.color.b = in.u8();
            corner.color.a = in.u8();
        }
        quad.image = in.u16();
        const uint8_t blend = in.u8();
        if (blend > static_cast<uint8_t>(GuiQuad::Blend::Subtract)) throw std::runtime_error(std::format("não há a mistura {}", blend));
        quad.blend = static_cast<GuiQuad::Blend>(blend);
        quad.bright = (in.u8() & 1) != 0;
    }
    return quads;
}

} // namespace eng
