#pragma once
#include <engine/core/blob.h>
#include <engine/core/color.h>
#include <engine/core/math.h>
#include <engine/core/string_id.h>
#include <engine/ecs/world.h>

// Um componente é uma struct comum. A função fields() lista seus dados uma única
// vez e serve para arquivo, rede e, no futuro, editor e scripts.
namespace eng {

// Relativo ao pai, se houver.
struct Transform {
    Vec3 position;
    Quat rotation;
    Vec3 scale{1, 1, 1};

    template <class V>
    void fields(V& v) {
        v("position", position);
        v("rotation", rotation);
        v("scale", scale);
    }
    bool operator==(const Transform&) const = default;
};

struct Name {
    StringId value;

    template <class V>
    void fields(V& v) {
        v("value", value);
    }
};

// Aparência: "cube" ou um arquivo .glb da pasta assets do jogo.
struct Model {
    StringId asset{"cube"};
    Color8 color;     // multiplica a cor do modelo
    StringId texture; // PNG opcional, no lugar da textura do modelo
    Vec3 offset;      // do modelo em relação à entidade, como um personagem com origem nos pés
    Quat rotation;    // idem: a frente da entidade é -Z, e a de muitos modelos, +Z
    StringId without; // partes que somem, com o que depende delas: nós de um modelo com esqueleto, separados por vírgula
    StringId only;    // as únicas que aparecem, com o que depende delas; vazio = todas
    StringId paint;   // partes com uma cor só delas, que multiplica a da imagem no lugar de toda luz: "HandL=#600000, Head=#400000"; "*" = todas

    template <class V>
    void fields(V& v) {
        v("asset", asset);
        v("color", color);
        v("texture", texture);
        v("offset", offset);
        v("rotation", rotation);
        v("without", without);
        v("only", only);
        v("paint", paint);
    }
};

// Como a superfície reage à luz. Sem este componente vale o que está no arquivo do modelo;
// o cubo é fosco.
struct Material {
    float roughness = 0.8f; // 0 espelhado, 1 fosco
    float metallic = 0;     // 1 = metal: reflete com a própria cor
    float glow = 0;         // luz própria; acima de 1, brilha em volta
    float opacity = 1;      // abaixo de 1, deixa ver através e não faz sombra
    StringId normalMap;     // PNG de relevo opcional, no lugar do relevo do modelo
    float flowX = 0;        // a textura corre sobre a peça, como em água ou em uma esteira: imagens por segundo, para a direita da imagem
    float flowY = 0;        // idem, para baixo dela

    template <class V>
    void fields(V& v) {
        v("roughness", roughness);
        v("metallic", metallic);
        v("glow", glow);
        v("opacity", opacity);
        v("normalMap", normalMap);
        v("flowX", flowX);
        v("flowY", flowY);
    }
};

// Luz só desta entidade, no lugar da luz da cena: a que vem de todos os lados e até três com direção. Cada cor é vermelho, verde e azul, de 0 a 1, e
// multiplica a da imagem como na tela; a soma não passa de 1. Serve para o que anda por um cenário com a luz já pintada.
struct Studio {
    Vec3 ambient;
    Vec3 color1, color2, color3;
    Vec3 toward1, toward2, toward3; // para onde cada luz aponta

    template <class V>
    void fields(V& v) {
        v("ambient", ambient);
        v("color1", color1);
        v("toward1", toward1);
        v("color2", color2);
        v("toward2", toward2);
        v("color3", color3);
        v("toward3", toward3);
    }
};

// Toca as animações do .glb da entidade. Os nomes são os do arquivo.
struct Animation {
    StringId clip;     // enquanto estiver preenchido, vale no lugar do andar (Gait)
    float speed = 1;
    bool loop = true;
    float blend = 0.2f; // segundos para passar de uma animação a outra
    float start = 0;    // de que segundo ela parte; ao contrário, conta do fim
    uint32_t again = 0; // cada vez que muda, a mesma animação começa de novo
    StringId action;    // toca uma vez, por cima do resto, cada vez que times aumenta
    StringId part;      // nó do modelo: a ação só move ele e o que depende dele, como do tronco para cima
    uint32_t times = 0;

    template <class V>
    void fields(V& v) {
        v("clip", clip);
        v("speed", speed);
        v("loop", loop);
        v("blend", blend);
        v("start", start);
        v("again", again);
        v("action", action);
        v("part", part);
        v("times", times);
    }
};

// A pose inteira, dada pronta por um script (entity:pose), no lugar de Animation e de Gait. Nos scripts, "Pose".
struct ScriptPose {
    Blob parts;            // de packPose(), em engine/animation/pose_data.h
    bool relative = false; // cada parte em relação à de cima; senão, ao modelo
    uint32_t cut = 0;      // cada vez que muda, a pose troca de uma vez, sem passar pelas do meio

    // Só na tela: a pose de antes, e quanto já se andou dela até esta.
    Blob before;
    float mix = 1;

    template <class V>
    void fields(V& v) {
        v("parts", parts);
        v("relative", relative);
        v("cut", cut);
    }
};

// O peso de cada forma do modelo (morph targets), dado por um script (entity:shape); sem ele, valem os do arquivo.
struct ScriptShapes {
    Blob weights;     // de packShapes(), em engine/animation/pose_data.h
    uint32_t cut = 0; // como em ScriptPose

    // Só na tela, idem.
    Blob before;
    float mix = 1;

    template <class V>
    void fields(V& v) {
        v("weights", weights);
        v("cut", cut);
    }
};

// Uma cor por parte do modelo, dada por um script (entity:tint): multiplica a dela, como Model::color, e a luz continua valendo.
struct ScriptTints {
    Blob colors; // de packTints(), idem

    template <class V>
    void fields(V& v) {
        v("colors", colors);
    }
};

// Escolhe sozinho entre parado, andando, correndo e no ar, conforme o movimento da entidade.
struct Gait {
    StringId idle{"Idle"};
    StringId walk{"Walk"};
    StringId run{"Run"};
    StringId air{"Jump"};
    StringId sit{"Sit"}; // sentado, em um Seat
    float walkSpeed = 3; // velocidades em que os pés das animações não escorregam
    float runSpeed = 10;

    template <class V>
    void fields(V& v) {
        v("idle", idle);
        v("walk", walk);
        v("run", run);
        v("air", air);
        v("sit", sit);
        v("walkSpeed", walkSpeed);
        v("runSpeed", runSpeed);
    }
};

// Ajusta as pernas ao que está sob cada pé, como em degraus e rampas. Só aparência.
struct Feet {
    StringId left{"FootL"}; // nós do modelo; a perna são os dois de que cada um depende: coxa e canela
    StringId right{"FootR"};
    float reach = 0.45f; // quanto um pé pode subir ou descer

    template <class V>
    void fields(V& v) {
        v("left", left);
        v("right", right);
        v("reach", reach);
    }
};

// Vira uma parte do modelo por cima da animação, como a cabeça que acompanha alguém ou a torre de um tanque. O que depende dela vai junto.
struct Gaze {
    StringId part{"Head"}; // nó do modelo; vários, separados por vírgula, dividem o giro entre si, do primeiro ao último, como um pescoço
    float yaw = 0;         // graus, em relação ao corpo: para a esquerda de quem olha
    float pitch = 0;       // graus: para cima

    template <class V>
    void fields(V& v) {
        v("part", part);
        v("yaw", yaw);
        v("pitch", pitch);
    }
};

// O corpo cai mole, conforme o esqueleto do modelo, e volta à animação quando o componente sai. O tombo é só
// aparência, calculada em cada computador: a entidade fica onde está, sem barrar ninguém.
struct Ragdoll {
    Vec3 push;     // empurrão, em unidades por segundo
    StringId part; // nó que o recebe; vazio = o corpo todo
    float stiffness = 0.15f; // 0 mole, 1 quase duro

    template <class V>
    void fields(V& v) {
        v("push", push);
        v("part", part);
        v("stiffness", stiffness);
    }
};

// Parte-se em pedaços com uma batida forte ou por um script. Só com Model sem esqueleto.
struct Breakable {
    float speed = 0;     // batida que quebra, em unidades por segundo; 0 = só os scripts quebram
    uint32_t pieces = 12;
    float seconds = 8;   // até os pedaços sumirem
    Color8 inside{150, 140, 130}; // cor de dentro
    StringId sound;      // da pasta assets

    template <class V>
    void fields(V& v) {
        v("speed", speed);
        v("pieces", pieces);
        v("seconds", seconds);
        v("inside", inside);
        v("sound", sound);
    }
};

// Cada vez que count muda, a entidade foi levada a outro lugar de uma vez: a imagem não desliza até lá. A engine preenche.
struct Leap {
    uint32_t count = 0;

    template <class V>
    void fields(V& v) {
        v("count", count);
    }
};

// O que resta de algo que se quebrou: cada computador mostra os pedaços no lugar do modelo. A engine preenche.
struct Broken {
    Vec3 point;    // de onde veio a batida, na cena
    Vec3 velocity; // que ele tinha
    float force = 3; // unidades por segundo com que os pedaços se afastam de point

    template <class V>
    void fields(V& v) {
        v("point", point);
        v("velocity", velocity);
        v("force", force);
    }
};

// Como um jogador está se movendo, para o Gait dele. A engine preenche.
struct Moving {
    float speed = 0; // que ele tenta andar; não conta ser levado por uma plataforma
    bool grounded = true;
    bool seated = false;

    template <class V>
    void fields(V& v) {
        v("speed", speed);
        v("grounded", grounded);
        v("seated", seated);
    }
    bool operator==(const Moving&) const = default;
};

// Prende a entidade a uma parte do modelo de outra, como um chapéu na cabeça. O Transform passa a ser
// em relação a essa parte. Só na aparência: não combine com Body.
struct Attachment {
    StringId bone;       // nome do nó no .glb; vazio = o modelo inteiro
    uint32_t target = 0; // Networked::id da outra; 0 = o pai na cena
    Entity owner;        // a mesma, neste computador; não vai para arquivo nem rede

    template <class V>
    void fields(V& v) {
        v("bone", bone);
        v("target", target);
    }
};

// Lugar onde uma pessoa se senta: banco, volante, canhão. O Transform é o meio do corpo dela, sentada, olhando para -Z.
struct Seat {
    bool driver = false; // dirige o Vehicle em que está
    float reach = 3;     // de que distância se entra com a ação "use"; 0 = só pelos scripts
    Vec3 exit{-2, 0, 0}; // onde fica ao sair, em relação ao assento

    template <class V>
    void fields(V& v) {
        v("driver", driver);
        v("reach", reach);
        v("exit", exit);
    }
};

// Está sentado: o Transform acompanha o assento, e o corpo não barra ninguém. A engine preenche.
struct Seated {
    uint32_t target = 0; // Networked::id do que leva o assento: o veículo, ou o próprio assento
    Vec3 position;       // do assento em relação a ele, sem escala
    Quat rotation;
    bool driver = false;
    Entity carrier; // target, neste computador; não vai para arquivo nem rede
    Entity seat;    // só no servidor

    template <class V>
    void fields(V& v) {
        v("target", target);
        v("position", position);
        v("rotation", rotation);
        v("driver", driver);
    }
};

// Lâmpada. As que mais aparecem na tela fazem sombra, até um limite que depende da qualidade gráfica.
struct Light {
    Color8 color;
    float intensity = 4;
    float range = 12; // a partir daqui não ilumina
    float angle = 0;  // abertura do facho em graus, para a frente (-Z); 0 = todas as direções
    bool shadow = true; // sem ela, ilumina também o que está atrás de paredes
    float painted = 0;  // acima de 0, a luz dela já está na cor do cenário (glow): não ilumina, só faz nele a sombra do resto. É a luz que chega ali por outros lados, na medida de intensity
    float size = 0;     // raio da luz: com ele, a sombra fica mais macia quanto mais longe de quem a faz

    template <class V>
    void fields(V& v) {
        v("color", color);
        v("intensity", intensity);
        v("range", range);
        v("angle", angle);
        v("shadow", shadow);
        v("painted", painted);
        v("size", size);
    }
};

// Fogo, fumaça, faíscas, chuva: muitos pontos que nascem aqui, para cima do objeto (+Y), e somem sozinhos. Só
// aparência: atravessam tudo.
struct Particles {
    float rate = 30;   // quantas nascem por segundo
    float life = 1.5f; // segundos
    float speed = 2;   // negativa sai para baixo
    float spread = 30; // abertura do jato em graus; 360 = para todos os lados
    Vec3 area;         // tamanho da caixa de onde saem, multiplicado pela escala; 0 = de um ponto
    float gravity = 0; // m/s² para baixo; negativa faz subir
    float drag = 0;    // quanto o ar freia
    float size = 0.3f; // ao nascer e no fim, assim como a cor e a opacidade
    float endSize = 0.3f;
    Color8 color;
    Color8 endColor;
    float opacity = 1;
    float endOpacity = 0;
    float glow = 0;    // luz própria: 0 = iluminada pela cena; a partir de 1, soma ao que está atrás, como fogo
    float stretch = 0; // segundos de movimento que cada uma cobre, para riscos como chuva e faíscas
    StringId texture;  // PNG opcional, no lugar do disco macio
    uint32_t burst = 0; // quantas saem de uma vez, a cada aumento de times
    uint32_t times = 0;

    template <class V>
    void fields(V& v) {
        v("rate", rate);
        v("life", life);
        v("speed", speed);
        v("spread", spread);
        v("area", area);
        v("gravity", gravity);
        v("drag", drag);
        v("size", size);
        v("endSize", endSize);
        v("color", color);
        v("endColor", endColor);
        v("opacity", opacity);
        v("endOpacity", endOpacity);
        v("glow", glow);
        v("stretch", stretch);
        v("texture", texture);
        v("burst", burst);
        v("times", times);
    }
};

// Som contínuo vindo da entidade, como motor ou cachoeira.
struct Sound {
    StringId asset; // WAV, MP3 ou FLAC da pasta assets
    float volume = 1;
    float distance = 30; // a partir daqui não se ouve; 0 = igual em todo lugar, como uma voz que narra
    float pitch = 1;     // 2 = mais agudo e na metade do tempo; muda aos poucos, como um motor
    bool loop = true;    // falso: toca uma vez
    bool paused = false; // depois, continua de onde parou
    bool music = false;  // igual em todo lugar, no volume das músicas, e para enquanto há um vídeo na tela
    bool voice = false;  // no volume das vozes, e não no dos efeitos

    template <class V>
    void fields(V& v) {
        v("asset", asset);
        v("volume", volume);
        v("distance", distance);
        v("pitch", pitch);
        v("loop", loop);
        v("paused", paused);
        v("music", music);
        v("voice", voice);
    }
};

// Vídeo no lugar da textura do modelo, como em uma televisão. O som vem da entidade.
struct Video {
    StringId asset; // AVI da pasta assets
    bool loop = true;
    float volume = 1;
    float distance = 30; // a partir daqui não toca

    template <class V>
    void fields(V& v) {
        v("asset", asset);
        v("loop", loop);
        v("volume", volume);
        v("distance", distance);
    }
};

// Texto por cima da entidade, sempre virado para quem olha, como o nome de um jogador. Aparece
// mesmo atrás de paredes.
struct Label {
    StringId text;
    Color8 color;
    float size = 18;     // em pontos, como nas telas do jogo
    float height = 1.5f; // acima do centro
    float distance = 40; // a partir daqui não se vê

    template <class V>
    void fields(V& v) {
        v("text", text);
        v("color", color);
        v("size", size);
        v("height", height);
        v("distance", distance);
    }
};

// Use setParent() para alterar. Não é enviado pela rede.
struct Parent {
    Entity entity;
};

// Marca o que o servidor mantém igual em todos os clientes. O número identifica a
// entidade na rede; as da cena recebem 1, 2, 3... na ordem do arquivo.
struct Networked {
    uint32_t id = 0;
};

} // namespace eng
