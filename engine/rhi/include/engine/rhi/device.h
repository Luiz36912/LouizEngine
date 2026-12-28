#pragma once
#include <engine/core/image.h>
#include <engine/core/types.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

// Os shaders leem buffers por endereço (ponteiros nas push constants) e
// texturas por índice (TextureHandle::id), sem vincular recursos a cada desenho.
namespace eng::rhi {

struct Color {
    float r = 0, g = 0, b = 0, a = 1;
};

struct DeviceDesc {
    NativeWindow window;
    Extent2D size;
    bool vsync = true;
    bool validation = false; // checagens da API gráfica; caro, só para desenvolvimento
};

// id 0 = inválido
struct PipelineHandle {
    uint32_t id = 0;
    explicit operator bool() const { return id != 0; }
};
struct BufferHandle {
    uint32_t id = 0;
    explicit operator bool() const { return id != 0; }
};
struct TextureHandle {
    uint32_t id = 0; // também é o índice da textura nos shaders
    explicit operator bool() const { return id != 0; }
};

using GpuAddress = uint64_t;

inline constexpr size_t kMaxPushConstants = 128;

enum class Format {
    Screen, // o mesmo da tela: 8 bits, sRGB
    ScreenValues, // idem, mas o shader escreve os números da imagem, e não luz: as misturas saem como em um editor de imagens
    Hdr,    // luz linear, pode passar de 1
    Mask,   // um canal, de 0 a 1
};

enum class Blend {
    None,
    Alpha,         // transparência pelo alfa
    Premultiplied, // idem, com a cor já multiplicada: permite reflexo em cima de vidro
    Subtract,      // tira a cor do que está atrás
};

inline constexpr uint32_t kSmoothSamples = 4; // amostras por pixel para suavizar bordas; toda GPU aceita

struct GraphicsPipelineDesc {
    std::span<const std::byte> shader; // binário no formato do backend (SPIR-V no Vulkan)
    const char* vertexEntry = "vertexMain";
    const char* fragmentEntry = "fragmentMain"; // nullptr = grava só profundidade
    bool depth = true;                          // testa e grava profundidade invertida (1 perto, 0 longe);
                                                // false só em passes sem profundidade
    bool depthWrite = true;                     // false = só testa
    Format format = Format::Screen;             // do destino de cor
    uint32_t samples = 1;                       // 1 ou kSmoothSamples; igual ao dos destinos
    Blend blend = Blend::None;
    bool cullBack = true;                       // não desenha o verso dos triângulos
    bool depthClamp = false;                    // mantém o que está antes do plano próximo
    float depthBias = 0;                        // negativo afasta da câmera
    float depthBiasSlope = 0;
};

struct TextureDesc {
    bool mipmaps = true; // versões reduzidas para distância
    bool srgb = true;    // false = os números são dados, como em mapas de relevo
};

enum class TextureState { ColorTarget, DepthTarget, ShaderRead };

// Os destinos são limpos no início (a menos que keep) e devem estar no estado ColorTarget ou DepthTarget.
struct PassDesc {
    std::optional<Color> background; // vazio = passe só de profundidade
    TextureHandle color;             // vazio = tela
    TextureHandle resolve;           // recebe a média das amostras de color
    TextureHandle depth;             // vazio = sem profundidade
    uint32_t depthLayer = 0;
    bool keep = false; // desenha por cima do que já está em color; background só precisa existir
    bool keepDepth = false; // idem, para a profundidade
    bool values = false;    // na tela: os pipelines são de Format::ScreenValues; só se Device::screenValues()
};

// Em pixels, a partir do canto superior esquerdo.
struct Rect {
    uint32_t x = 0;
    uint32_t y = 0;
    Extent2D size;
};

// Memória visível à CPU e à GPU, válida só no quadro atual. Escreva em sequência
// e nunca leia: a leitura é muito lenta.
struct Transient {
    void* data = nullptr;
    GpuAddress address = 0;
};

// Válida somente entre beginFrame() e endFrame().
// Convenção: Y para cima; face frontal em sentido anti-horário.
class CommandList {
public:
    virtual Extent2D screenSize() const = 0; // pode diferir do tamanho atual da janela
    virtual Transient allocate(size_t size) = 0;

    // Fora de um passe:
    virtual void transition(TextureHandle texture, TextureState state) = 0; // só destinos de desenho
    virtual void updateBuffer(BufferHandle buffer, size_t offset, std::span<const std::byte> data) = 0; // em múltiplos de 4 bytes
    // Troca um pedaço de uma textura criada sem versões reduzidas.
    virtual void updateTexture(TextureHandle texture, uint32_t x, uint32_t y, const ImageData& image) = 0;

    virtual void beginPass(const PassDesc& desc) = 0;
    virtual void endPass() = 0;
    virtual void setScissor(const Rect& area) = 0; // até endPass(), só desenha dentro da área

    virtual void setPipeline(PipelineHandle pipeline) = 0;
    virtual void setIndexBuffer(BufferHandle buffer) = 0; // índices uint32_t
    virtual void setMirrored(bool mirrored) = 0; // até endPass(): a escala negativa inverte o sentido dos triângulos
    virtual void pushConstants(std::span<const std::byte> data) = 0;
    virtual void draw(uint32_t vertexCount) = 0;
    virtual void drawIndexed(uint32_t indexCount, uint32_t instanceCount) = 0;

protected:
    ~CommandList() = default;
};

// Os recursos não destruídos explicitamente vivem até a destruição do Device.
class Device {
public:
    virtual ~Device() = default;

    virtual PipelineHandle createPipeline(const GraphicsPipelineDesc& desc) = 0;

    // Buffer na memória da GPU, que só muda por updateBuffer(). Bloqueia até copiar: use no carregamento.
    virtual BufferHandle createBuffer(std::span<const std::byte> data) = 0;
    virtual GpuAddress address(BufferHandle buffer) const = 0;

    // Com mais de uma amostra por pixel, só servem de destino: shaders não podem ler.
    virtual TextureHandle createDepthTarget(Extent2D size, uint32_t layers = 1, uint32_t samples = 1) = 0;
    virtual TextureHandle createColorTarget(Extent2D size, Format format = Format::Screen, uint32_t samples = 1) = 0;

    // Também bloqueia.
    virtual TextureHandle createTexture(const ImageData& image, const TextureDesc& desc = {}) = 0;
    virtual TextureHandle createTexture(const PackedImage& image) = 0; // só se packedTextures()
    virtual bool packedTextures() const = 0;

    // Seguros a qualquer momento: a GPU termina de usar o recurso antes.
    virtual void destroy(PipelineHandle pipeline) = 0;
    virtual void destroy(BufferHandle buffer) = 0;
    virtual void destroy(TextureHandle texture) = 0;

    // Devolve nullptr quando não há imagem disponível (janela minimizada ou
    // redimensionando); nesse caso pule o quadro e não chame endFrame().
    virtual CommandList* beginFrame() = 0;
    virtual void endFrame() = 0;

    virtual void resize(Extent2D size) = 0;
    virtual void setVsync(bool on) = 0; // DeviceDesc::vsync
    virtual void waitIdle() = 0;

    virtual bool screenValues() const = 0; // a tela também aceita os números da imagem: Format::ScreenValues
    virtual bool integratedGpu() const = 0; // divide a memória com a CPU; costuma ser bem mais lenta

    // Erros apontados pela validação desde a criação.
    virtual uint32_t validationErrors() const = 0;
};

} // namespace eng::rhi
