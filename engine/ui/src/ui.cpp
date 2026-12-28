#include <engine/ui/ui.h>

#include <engine/core/file.h>
#include <engine/platform/window.h>

#include <imgui_impl_sdl3.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <span>
#include <stdexcept>

namespace eng {
namespace {

// Mesmo layout em shaders/ui.slang.
struct PushConstants {
    rhi::GpuAddress vertices;
    rhi::GpuAddress indices;
    float scale[2];
    float offset[2];
    uint32_t texture;
    uint32_t look;
};
static_assert(sizeof(PushConstants) == 40);
static_assert(sizeof(ImDrawVert) == 20 && sizeof(ImDrawIdx) == 4);

// Vão com a textura, nos 32 bits de cima do ImTextureID. Os mesmos números em shaders/ui.slang; kSubtracts só escolhe o pipeline.
enum Look : uint32_t { kSharp = 1, kValues = 2, kAdds = 4, kBright = 8, kLight = 16, kSubtracts = 32 };

ImTextureRef withLook(rhi::TextureHandle texture, uint32_t look) { return ImTextureRef(ImTextureID{look} << 32 | texture.id); }

ImageData copyPixels(ImTextureData& texture, int x, int y, int width, int height) {
    ImageData image;
    image.size = {static_cast<uint32_t>(width), static_cast<uint32_t>(height)};
    const size_t row = size_t{image.size.width} * 4;
    image.rgba.resize(row * image.size.height);
    for (int line = 0; line < height; ++line)
        std::memcpy(image.rgba.data() + static_cast<size_t>(line) * row, texture.GetPixelsAt(x, y + line), row);
    return image;
}

rhi::TextureHandle handleOf(ImTextureID id) { return {static_cast<uint32_t>(id)}; }

} // namespace

ImTextureRef uiTexture(rhi::TextureHandle texture, bool sharp) { return withLook(texture, sharp ? kSharp : 0u); }

ImTextureRef uiFigure(rhi::TextureHandle texture, bool sharp, UiBlend blend, bool bright) {
    const uint32_t mixed = blend == UiBlend::Cover ? 0u : blend == UiBlend::Add ? kAdds : kAdds | kSubtracts;
    return withLook(texture, kValues | mixed | (sharp ? kSharp : 0u) | (bright ? kBright : 0u));
}

Ui::Ui(Window& window, rhi::Device& device, const std::filesystem::path& resourceDir,
       const std::filesystem::path& layoutFile)
    : window_(window), device_(device), layoutFile_(toUtf8(layoutFile)) {
    shader_ = readFile(resourceDir / "shaders" / "ui.spv");
    pipeline_ = device_.createPipeline({.shader = shader_, .depth = false, .blend = rhi::Blend::Alpha, .cullBack = false});

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    io.ConfigWindowsMoveFromTitleBarOnly = true;
    io.IniFilename = layoutFile_.empty() ? nullptr : layoutFile_.c_str();
    io.BackendRendererName = "engine_rhi";
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures | ImGuiBackendFlags_RendererHasVtxOffset;
    const std::string font = toUtf8(resourceDir / "fonts" / "ui.ttf");
    if (!std::filesystem::exists(fromUtf8(font)) || !io.Fonts->AddFontFromFileTTF(font.c_str(), 15))
        throw std::runtime_error("fonte da interface não encontrada: " + font);

    ImGui::StyleColorsDark();
    ImGuiStyle& style = ImGui::GetStyle();
    const float scale = window_.scale();
    style.FontScaleDpi = scale;
    style.WindowRounding = style.FrameRounding = style.PopupRounding = style.TabRounding = 4;
    style.FramePadding = {8, 4};
    style.WindowMenuButtonPosition = ImGuiDir_None;
    style.ScaleAllSizes(scale);
    const auto paint = [&](std::initializer_list<ImGuiCol> parts, float level, float blue) {
        for (const ImGuiCol part : parts) style.Colors[part] = {level, level, level + blue, 1};
    };
    paint({ImGuiCol_WindowBg, ImGuiCol_PopupBg}, 0.13f, 0.01f);
    paint({ImGuiCol_MenuBarBg, ImGuiCol_TitleBg, ImGuiCol_TitleBgActive, ImGuiCol_Tab, ImGuiCol_TabDimmed}, 0.09f, 0.01f);
    paint({ImGuiCol_FrameBg, ImGuiCol_Button}, 0.21f, 0.02f);
    paint({ImGuiCol_TabSelected, ImGuiCol_TabDimmedSelected, ImGuiCol_Header}, 0.22f, 0.05f);
    paint({ImGuiCol_FrameBgHovered, ImGuiCol_ButtonHovered, ImGuiCol_HeaderHovered, ImGuiCol_TabHovered}, 0.28f, 0.10f);
    paint({ImGuiCol_FrameBgActive, ImGuiCol_ButtonActive, ImGuiCol_HeaderActive}, 0.32f, 0.18f);

    ImGui_ImplSDL3_InitForOther(static_cast<SDL_Window*>(window_.native().handle));
    ImGui_ImplSDL3_SetGamepadMode(ImGui_ImplSDL3_GamepadMode_Manual); // os controles são do jogo
    window_.onNativeEvent([](const void* event) { ImGui_ImplSDL3_ProcessEvent(static_cast<const SDL_Event*>(event)); });
}

Ui::~Ui() {
    window_.onNativeEvent({});
    ImGui_ImplSDL3_Shutdown();
    for (ImTextureData* texture : ImGui::GetPlatformIO().Textures) {
        texture->SetTexID(ImTextureID_Invalid);
        texture->SetStatus(ImTextureStatus_Destroyed);
    }
    for (const rhi::TextureHandle texture : textures_) device_.destroy(texture);
    for (const rhi::PipelineHandle pipeline : {pipeline_, cover_, subtract_})
        if (pipeline) device_.destroy(pipeline);
    ImGuiIO& io = ImGui::GetIO();
    io.BackendRendererName = nullptr;
    io.BackendFlags &= ~(ImGuiBackendFlags_RendererHasTextures | ImGuiBackendFlags_RendererHasVtxOffset);
    ImGui::DestroyContext();
}

void Ui::begin() {
    ImGui_ImplSDL3_NewFrame();
    ImGui::NewFrame();
}

void Ui::end() { ImGui::Render(); }

// O ImGui desenha as letras conforme aparecem e pede para enviá-las.
void Ui::updateTextures(rhi::CommandList& commands) {
    const ImDrawData* data = ImGui::GetDrawData();
    if (!data->Textures) return;
    for (ImTextureData* texture : *data->Textures) {
        switch (texture->Status) {
        case ImTextureStatus_WantCreate: {
            const auto created =
                device_.createTexture(copyPixels(*texture, 0, 0, texture->Width, texture->Height), {.mipmaps = false});
            textures_.push_back(created);
            texture->SetTexID(created.id);
            texture->SetStatus(ImTextureStatus_OK);
            break;
        }
        case ImTextureStatus_WantUpdates:
            for (const ImTextureRect& part : texture->Updates)
                commands.updateTexture(handleOf(texture->TexID), part.x, part.y,
                                       copyPixels(*texture, part.x, part.y, part.w, part.h));
            texture->SetStatus(ImTextureStatus_OK);
            break;
        case ImTextureStatus_WantDestroy:
            std::erase_if(textures_, [&](rhi::TextureHandle known) { return known.id == handleOf(texture->TexID).id; });
            device_.destroy(handleOf(texture->TexID));
            texture->SetTexID(ImTextureID_Invalid);
            texture->SetStatus(ImTextureStatus_Destroyed);
            break;
        default: break;
        }
    }
}

void Ui::draw(rhi::CommandList& commands, rhi::Color background) {
    updateTextures(commands);
    drawPass(commands, {.background = background, .color = {}, .resolve = {}, .depth = {}});
}

void Ui::drawOver(rhi::CommandList& commands) {
    updateTextures(commands);
    if (ImGui::GetDrawData()->TotalVtxCount == 0) return; // sem telas, sem custo
    drawPass(commands, {.background = rhi::Color{}, .color = {}, .resolve = {}, .depth = {}, .keep = true});
}

rhi::PipelineHandle Ui::pipelineFor(uint32_t look) {
    if (!(look & kValues)) return pipeline_;
    rhi::PipelineHandle& needed = look & kSubtracts ? subtract_ : cover_;
    if (!needed)
        needed = device_.createPipeline({.shader = shader_, .depth = false, .format = device_.screenValues() ? rhi::Format::ScreenValues : rhi::Format::Screen,
                                         .blend = look & kSubtracts ? rhi::Blend::Subtract : rhi::Blend::Premultiplied, .cullBack = false});
    return needed;
}

void Ui::drawPass(rhi::CommandList& commands, rhi::PassDesc pass) {
    commands.beginPass(pass);
    commands.setPipeline(pipeline_);
    pass.keep = true; // se for preciso outro
    uint32_t used = pipeline_.id;

    const ImDrawData& data = *ImGui::GetDrawData();
    const ImVec2 pixels = data.FramebufferScale; // por unidade de posição
    const Extent2D screen = commands.screenSize();
    const ImVec2 scale{2 * pixels.x / static_cast<float>(screen.width), -2 * pixels.y / static_cast<float>(screen.height)};

    for (const ImDrawList* list : data.CmdLists) {
        const auto vertexBytes = static_cast<size_t>(list->VtxBuffer.size_in_bytes());
        const auto indexBytes = static_cast<size_t>(list->IdxBuffer.size_in_bytes());
        if (vertexBytes == 0 || indexBytes == 0) continue;
        const rhi::Transient vertices = commands.allocate(vertexBytes);
        const rhi::Transient indices = commands.allocate(indexBytes);
        std::memcpy(vertices.data, list->VtxBuffer.Data, vertexBytes);
        std::memcpy(indices.data, list->IdxBuffer.Data, indexBytes);

        for (const ImDrawCmd& command : list->CmdBuffer) {
            if (command.UserCallback) continue; // não usamos
            const auto edge = [](float value, uint32_t limit) {
                return static_cast<uint32_t>(std::clamp(std::round(value), 0.0f, static_cast<float>(limit)));
            };
            const uint32_t left = edge((command.ClipRect.x - data.DisplayPos.x) * pixels.x, screen.width);
            const uint32_t top = edge((command.ClipRect.y - data.DisplayPos.y) * pixels.y, screen.height);
            const uint32_t right = edge((command.ClipRect.z - data.DisplayPos.x) * pixels.x, screen.width);
            const uint32_t bottom = edge((command.ClipRect.w - data.DisplayPos.y) * pixels.y, screen.height);
            if (right <= left || bottom <= top) continue;

            auto look = static_cast<uint32_t>(command.GetTexID() >> 32);
            const bool values = (look & kValues) && device_.screenValues();
            if (values != pass.values) {
                commands.endPass();
                pass.values = values;
                commands.beginPass(pass);
                used = 0;
            }
            if ((look & kValues) && !values) look |= kLight;
            if (const rhi::PipelineHandle needed = pipelineFor(look); needed.id != used) {
                commands.setPipeline(needed);
                used = needed.id;
            }
            commands.setScissor({left, top, {right - left, bottom - top}});

            const PushConstants push{vertices.address + uint64_t{command.VtxOffset} * sizeof(ImDrawVert),
                                     indices.address + uint64_t{command.IdxOffset} * sizeof(ImDrawIdx),
                                     {scale.x, scale.y},
                                     {-1 - data.DisplayPos.x * scale.x, 1 - data.DisplayPos.y * scale.y},
                                     handleOf(command.GetTexID()).id,
                                     look};
            commands.pushConstants(std::as_bytes(std::span(&push, 1)));
            commands.draw(command.ElemCount);
        }
    }
    commands.endPass();
}

} // namespace eng
