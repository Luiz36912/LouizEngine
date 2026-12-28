#include "field_editor.h"

#include <engine/core/log.h>

#include <imgui_stdlib.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <optional>
#include <stdexcept>

namespace eng {
namespace {

struct Hint {
    std::string_view field; // "Componente.campo"
    const char* label;
    const char* tip = nullptr;
    // "a|b|c" ou "pasta:.ext" para escolher um arquivo; com "cube|" na frente, também o cubo. "@clips" e
    // "@nodes": animações e partes do modelo.
    std::string_view choices = {};
    bool light = false; // Vec3 que é cor de luz
    bool fraction = false; // número de 0 a 1
};

constexpr std::string_view kSounds = "assets:.wav.mp3.flac";

constexpr Hint kHints[] = {
    {"Transform.position", "Posição", "Em relação ao grupo, se houver"},
    {"Transform.rotation", "Rotação", "Em graus"},
    {"Transform.scale", "Escala"},
    {"Name.value", "Nome"},
    {"Model.asset", "Modelo", "Cubo ou um arquivo .glb", "cube|assets:.glb"},
    {"Model.color", "Cor", "Multiplica a cor do modelo"},
    {"Model.texture", "Textura", "PNG ou JPEG no lugar da textura do modelo", "assets:.png"},
    {"Model.offset", "Deslocamento", "Do modelo em relação ao objeto. Personagem com origem nos pés: Y = -metade da altura"},
    {"Model.without", "Sem estas partes", "Nós do modelo, separados por vírgula: somem com o que depende deles"},
    {"Model.only", "Só estas partes", "Nós do modelo, separados por vírgula: só eles aparecem, com o que depende deles; vazio = todos"},
    {"Model.paint", "Partes pintadas", "Nó=#RRGGBB, separados por vírgula: a cor multiplica a da imagem no lugar da luz; * = o modelo todo"},
    {"Model.rotation", "Giro do modelo", "Em graus. Muitos personagens precisam de 180 em Y para andar de frente"},
    {"Animation.clip", "Animação", "Vale no lugar do andar enquanto estiver preenchida", "@clips"},
    {"Animation.speed", "Velocidade"},
    {"Animation.loop", "Repete"},
    {"Animation.blend", "Transição (s)", "Para passar de uma animação a outra"},
    {"Animation.action", "Ação", "Tocada uma vez pelos scripts, com entity:play", "@clips"},
    {"Animation.part", "Parte da ação", "Só ela e o que depende dela se movem; vazio = o corpo todo", "@nodes"},
    {"Animation.times", "Vezes", "Quantas ações já foram tocadas"},
    {"Gait.idle", "Parado", nullptr, "@clips"},
    {"Gait.walk", "Andando", nullptr, "@clips"},
    {"Gait.run", "Correndo", nullptr, "@clips"},
    {"Gait.air", "No ar", nullptr, "@clips"},
    {"Gait.walkSpeed", "Velocidade ao andar", "Em que os pés não escorregam"},
    {"Gait.runSpeed", "Velocidade ao correr", "Em que os pés não escorregam"},
    {"Gait.sit", "Sentado", nullptr, "@clips"},
    {"Attachment.bone", "Parte", "Do modelo do grupo em que este objeto está; a posição passa a ser em relação a ela", "@nodes"},
    {"Attachment.target", "Número do dono", "Preenchido por entity:attach nos scripts; 0 = o grupo"},
    {"Material.roughness", "Aspereza", "0 espelhado, 1 fosco", {}, false, true},
    {"Material.metallic", "Metal", "1 = reflete com a própria cor", {}, false, true},
    {"Material.glow", "Luz própria", "Não ilumina os outros objetos. Acima de 1, brilha em volta"},
    {"Material.opacity", "Opacidade", "Abaixo de 1, deixa ver através e não faz sombra", {}, false, true},
    {"Studio.ambient", "Luz de todos os lados", "Vermelho, verde e azul, de 0 a 1"},
    {"Studio.color1", "Cor da luz 1"},
    {"Studio.toward1", "Para onde a luz 1 aponta"},
    {"Studio.color2", "Cor da luz 2"},
    {"Studio.toward2", "Para onde a luz 2 aponta"},
    {"Studio.color3", "Cor da luz 3"},
    {"Studio.toward3", "Para onde a luz 3 aponta"},
    {"Material.normalMap", "Relevo", "PNG de relevo (normal map), no lugar do relevo do modelo", "assets:.png"},
    {"Material.flowX", "Textura corre em X", "Imagens por segundo, para a direita da imagem, como em uma esteira; negativo = para a esquerda, 0 = parada"},
    {"Material.flowY", "Textura corre em Y", "Imagens por segundo, para baixo da imagem, como água que cai; negativo = para cima, 0 = parada"},
    {"Light.color", "Cor"},
    {"Light.intensity", "Força"},
    {"Light.range", "Alcance", "A partir daqui não ilumina"},
    {"Light.angle", "Abertura", "Do facho, em graus, para a frente do objeto (-Z). 0 = todas as direções"},
    {"Light.shadow", "Faz sombra", "As lâmpadas mais visíveis têm prioridade. Desligada, a luz atravessa paredes"},
    {"Light.painted", "Já pintada", "Acima de 0, a luz dela já está na cor do cenário com brilho próprio: não ilumina, só faz nele a sombra do que se move. O número é a luz que chega ali por outros lados"},
    {"Light.size", "Raio da luz", "Quanto maior, mais macia a sombra longe de quem a faz"},
    {"Particles.rate", "Quantidade", "Quantas nascem por segundo"},
    {"Particles.life", "Vida (s)"},
    {"Particles.speed", "Velocidade", "Negativa sai para baixo, como chuva"},
    {"Particles.spread", "Abertura", "Do jato, em graus, para cima do objeto (+Y). 360 = para todos os lados"},
    {"Particles.area", "Área", "Tamanho da caixa de onde saem, multiplicado pela escala; 0 = de um ponto"},
    {"Particles.gravity", "Gravidade", "Negativa faz subir, como fumaça"},
    {"Particles.drag", "Freio do ar"},
    {"Particles.size", "Tamanho"},
    {"Particles.endSize", "Tamanho no fim"},
    {"Particles.color", "Cor"},
    {"Particles.endColor", "Cor no fim"},
    {"Particles.opacity", "Opacidade", nullptr, {}, false, true},
    {"Particles.endOpacity", "Opacidade no fim", nullptr, {}, false, true},
    {"Particles.glow", "Luz própria", "0 = iluminadas pela cena. A partir de 1, somam ao que está atrás, como fogo"},
    {"Particles.stretch", "Risco (s)", "Quanto do movimento cada uma cobre, como em chuva e faíscas; 0 = redondas"},
    {"Particles.texture", "Imagem", "PNG no lugar do disco macio", "assets:.png"},
    {"Particles.burst", "Por jato", "Quantas saem de uma vez, com entity:burst() nos scripts"},
    {"Particles.times", "Jatos", "Quantos já houve; aumente para ver um"},
    {"Label.text", "Texto"},
    {"Label.color", "Cor"},
    {"Label.size", "Tamanho"},
    {"Label.height", "Altura", "Acima do centro do objeto"},
    {"Label.distance", "Alcance", "A partir daqui não se vê"},
    {"Sound.asset", "Arquivo", nullptr, kSounds},
    {"Sound.volume", "Volume"},
    {"Sound.distance", "Alcance", "A partir daqui não se ouve"},
    {"Sound.pitch", "Tom", "2 = mais agudo e na metade do tempo"},
    {"Sound.voice", "É uma voz", "No volume das vozes, e não no dos efeitos"},
    {"Video.asset", "Arquivo", "AVI, no lugar da textura do modelo; toca durante o teste", "assets:.avi"},
    {"Video.loop", "Repete"},
    {"Video.volume", "Volume"},
    {"Video.distance", "Alcance", "A partir daqui não toca"},
    {"Body.motion", "Movimento", "static: parado. dynamic: cai e é empurrado. kinematic: segue o objeto e empurra os outros",
     "static|dynamic|kinematic"},
    {"Body.shape", "Forma", "model: a malha do modelo. terrain: o Terreno do objeto. plants: um cilindro em cada uma das Plantas. tiles: os blocos do Mapa",
     "box|sphere|cylinder|capsule|model|terrain|plants|tiles"},
    {"Body.size", "Tamanho", "Multiplicado pela escala. Formas redondas: X é o diâmetro e Y a altura"},
    {"Body.offset", "Deslocamento", "Do centro da forma"},
    {"Body.mass", "Massa (kg)", "0 = calculada pelo volume"},
    {"Body.friction", "Atrito"},
    {"Body.bounce", "Quique", "0 não quica, 1 não perde altura"},
    {"Body.trigger", "Só detecta", "Avisa o contato, sem barrar"},
    {"Body.hitSound", "Som ao bater", nullptr, kSounds},
    {"Body.flat", "Preso ao plano (2D)", "Não sai do Z em que está e só gira em torno dele"},
    {"Body.mesh", "Malha da colisão", "Forma model: outra malha, só para barrar, em vez da do modelo", "assets:.glb"},
    {"Body.stops", "Barra", "all: tudo. bodies: quem anda e os outros corpos; tiros e câmera passam. rays: só tiros e câmera",
     "all|bodies|rays"},
    {"Sprite.image", "Imagem", "PNG; vazia = só a cor", "assets:.png"},
    {"Sprite.color", "Cor", "Multiplica a imagem"},
    {"Sprite.opacity", "Opacidade", nullptr, {}, false, true},
    {"Sprite.width", "Largura", "Multiplicada pela escala"},
    {"Sprite.height", "Altura", "Multiplicada pela escala"},
    {"Sprite.offset", "Deslocamento", "Do centro da imagem"},
    {"Sprite.columns", "Colunas", "Quadros lado a lado na imagem"},
    {"Sprite.rows", "Fileiras", "De quadros na imagem"},
    {"Sprite.frame", "Quadro", "O primeiro da animação, a partir de 1, da esquerda para a direita e de cima para baixo"},
    {"Sprite.frames", "Quantos quadros", "A animação usa; 1 = parada"},
    {"Sprite.speed", "Quadros por segundo"},
    {"Sprite.loop", "Repete", "Senão, para no último quadro"},
    {"Sprite.times", "Vezes", "Aumente para a animação recomeçar"},
    {"Sprite.flip", "Espelhada"},
    {"Sprite.billboard", "Vira para a câmera"},
    {"Sprite.smooth", "Suave", "Para fotos e desenhos; sem isto, os pontos ficam nítidos"},
    {"Sprite.additive", "Soma luz", "Soma ao que está atrás, em vez de cobrir: fogo, clarões"},
    {"Sprite.glow", "Luz própria", "1 = as cores da imagem; 0 = só a luz da cena; acima de 1, brilha em volta"},
    {"Sprite.layer", "Camada", "Entre as que estão no mesmo Z, a maior fica na frente"},
    {"Sprite.repeatX", "Repete em X", "Quantas vezes a imagem cabe na largura"},
    {"Sprite.repeatY", "Repete em Y", "Quantas vezes a imagem cabe na altura"},
    {"Sprite.follow", "Acompanha a câmera", "Para fundos distantes: 0 = nada, 1 = presa à tela", {}, false, true},
    {"SpriteGait.idle", "Parado", "Primeiro quadro"},
    {"SpriteGait.idleFrames", "Quadros parado"},
    {"SpriteGait.walk", "Andando", "Primeiro quadro"},
    {"SpriteGait.walkFrames", "Quadros andando"},
    {"SpriteGait.jump", "Subindo", "Primeiro quadro; 0 = como parado"},
    {"SpriteGait.jumpFrames", "Quadros subindo"},
    {"SpriteGait.fall", "Caindo", "Primeiro quadro; 0 = como subindo"},
    {"SpriteGait.fallFrames", "Quadros caindo"},
    {"SpriteGait.fourWays", "Quatro direções", "Visto de cima: na imagem, a primeira fileira anda para baixo, a segunda para cima e a terceira para o lado"},
    {"SpriteGait.action", "Ação", "Primeiro quadro; toca uma vez, com entity:playFrames() nos scripts"},
    {"SpriteGait.actionFrames", "Quadros da ação"},
    {"SpriteGait.times", "Ações", "Quantas já houve; aumente para ver uma"},
    {"Tiles.asset", "Arquivo", "Os blocos de cada casa", "assets:.tiles"},
    {"Tiles.color", "Cor", "Multiplica a imagem"},
    {"Tiles.opacity", "Opacidade", nullptr, {}, false, true},
    {"Tiles.size", "Tamanho do bloco"},
    {"Tiles.depth", "Profundidade", "Quanto os blocos que barram ocupam em Z"},
    {"Tiles.smooth", "Suave", "Para desenhos; sem isto, os pontos ficam nítidos"},
    {"Tiles.glow", "Luz própria", "1 = as cores da imagem; 0 = só a luz da cena"},
    {"Tiles.layer", "Camada", "Entre os que estão no mesmo Z, a maior fica na frente"},
    {"Terrain.asset", "Arquivo", "O relevo e a pintura", "assets:.terrain"},
    {"Terrain.color1", "Cor do chão 1"},
    {"Terrain.color2", "Cor do chão 2"},
    {"Terrain.color3", "Cor do chão 3"},
    {"Terrain.color4", "Cor do chão 4"},
    {"Terrain.texture1", "Textura 1", "PNG que se repete, multiplicado pela cor", "assets:.png"},
    {"Terrain.texture2", "Textura 2", "PNG que se repete, multiplicado pela cor", "assets:.png"},
    {"Terrain.texture3", "Textura 3", "PNG que se repete, multiplicado pela cor", "assets:.png"},
    {"Terrain.texture4", "Textura 4", "PNG que se repete, multiplicado pela cor", "assets:.png"},
    {"Terrain.normalMap1", "Relevo 1", "PNG de relevo (normal map)", "assets:.png"},
    {"Terrain.normalMap2", "Relevo 2", "PNG de relevo (normal map)", "assets:.png"},
    {"Terrain.normalMap3", "Relevo 3", "PNG de relevo (normal map)", "assets:.png"},
    {"Terrain.normalMap4", "Relevo 4", "PNG de relevo (normal map)", "assets:.png"},
    {"Terrain.tile", "Repetição", "Tamanho de uma repetição das texturas"},
    {"Terrain.roughness", "Aspereza", "0 = espelhado, 1 = fosco", {}, false, true},
    {"Terrain.cliff", "Chão das encostas", "De 1 a 4: aparece sozinho no que é íngreme; 0 = só o que foi pintado"},
    {"Terrain.cliffAngle", "Encosta a partir de", "Em graus"},
    {"Grass.channel", "Planta", "De 1 a 4: nasce onde ela foi pintada"},
    {"Grass.color", "Cor do pé"},
    {"Grass.tipColor", "Cor da ponta"},
    {"Grass.height", "Altura"},
    {"Grass.width", "Largura da folha"},
    {"Grass.density", "Folhas por unidade", "Em cada unidade quadrada"},
    {"Grass.distance", "Aparece até"},
    {"Grass.sway", "Vento", "Quanto balança"},
    {"Plants.asset", "Modelo", "Cubo ou um arquivo .glb", "cube|assets:.glb"},
    {"Plants.color", "Cor"},
    {"Plants.channel", "Planta", "De 1 a 4: nasce onde ela foi pintada"},
    {"Plants.spacing", "Distância entre elas"},
    {"Plants.minSize", "Tamanho mínimo", "Vezes o do modelo"},
    {"Plants.maxSize", "Tamanho máximo", "Vezes o do modelo"},
    {"Plants.maxSlope", "Inclinação máxima", "Em graus; não nascem onde é mais íngreme"},
    {"Plants.sink", "Entram no chão"},
    {"Plants.distance", "Aparecem até"},
    {"Plants.seed", "Sorteio", "Outro número, outra arrumação"},
    {"Character.speed", "Velocidade"},
    {"Character.jumpSpeed", "Força do pulo"},
    {"Character.radius", "Raio"},
    {"Character.height", "Altura"},
    {"Character.turnSpeed", "Velocidade do giro", "Graus por segundo; 0 = na hora"},
    {"Character.jumpSound", "Som do pulo", nullptr, kSounds},
    {"Character.landSound", "Som do pouso", nullptr, kSounds},
    {"Character.flat", "Visto de lado (2D)", "Só anda para os lados e pula"},
    {"Character.steer", "Gira e anda", "Os lados giram a pessoa; para a frente, ela anda aonde olha"},
    {"Joint.type", "Tipo", "hinge: gira em um eixo. slider: desliza em um eixo. ball: gira para todos os lados. rope: corda. fixed: não se mexe",
     "hinge|slider|ball|rope|fixed"},
    {"Joint.other", "Ligado a", "Nome do outro objeto; vazio = parado na cena"},
    {"Joint.anchor", "Ponto", "Da junta, em relação ao objeto e multiplicado pela escala dele"},
    {"Joint.axis", "Eixo", "Em relação ao objeto"},
    {"Joint.otherAnchor", "Outra ponta", "Só da corda: em relação ao outro objeto ou, sem ele, à cena"},
    {"Joint.min", "Mínimo", "Em graus na dobradiça. Mínimo igual ao máximo = livre"},
    {"Joint.max", "Máximo", "Na corda, o comprimento; 0 = a distância inicial"},
    {"Joint.spring", "Elástico", "Os limites cedem: oscilações por segundo; 0 = rígidos"},
    {"Joint.damping", "Amortecimento", "Quanto o elástico para de balançar", {}, false, true},
    {"Joint.friction", "Atrito", "Força contrária ao movimento"},
    {"Joint.motor", "Motor", "speed: mantém a velocidade. position: vai até a posição", "off|speed|position"},
    {"Joint.goal", "Destino do motor", "Graus ou unidades; por segundo, se for velocidade"},
    {"Joint.force", "Força do motor", "0 = a que for preciso"},
    {"Joint.breakForce", "Rompe com", "Força em N; 0 = nunca"},
    {"Joint.collide", "Colidem", "Os dois barram um ao outro"},
    {"Joint.width", "Grossura da corda", "0 = invisível"},
    {"Joint.color", "Cor da corda"},
    {"Joint.target", "Número do outro", "Preenchido pelo servidor"},
    {"Vehicle.acceleration", "Aceleração"},
    {"Vehicle.topSpeed", "Velocidade máxima"},
    {"Vehicle.reverseSpeed", "Velocidade da ré"},
    {"Vehicle.brakes", "Freios"},
    {"Vehicle.balance", "Centro de massa", "Em relação ao centro do corpo; mais baixo tomba menos"},
    {"Vehicle.maxTilt", "Tomba até", "Em graus; 180 = capota livremente"},
    {"Vehicle.leans", "Inclina nas curvas", "Para motos: equilibra-se sozinha"},
    {"Wheel.radius", "Raio"},
    {"Wheel.width", "Largura"},
    {"Wheel.steer", "Vira até", "Em graus; 0 = não vira"},
    {"Wheel.drive", "Tem tração"},
    {"Wheel.suspension", "Suspensão", "Quanto sobe e desce"},
    {"Wheel.grip", "Aderência"},
    {"Seat.driver", "Dirige", "O veículo em que está"},
    {"Seat.reach", "Alcance", "De onde se entra com a ação \"use\"; 0 = só pelos scripts"},
    {"Seat.exit", "Saída", "Onde a pessoa fica ao sair, em relação ao assento"},
    {"Joint.twist", "Torção", "Só em ball com máximo: quanto gira em torno do eixo, em graus"},
    {"Feet.left", "Pé esquerdo", "Parte do modelo; a perna são as duas de que ela depende"},
    {"Feet.right", "Pé direito", "Parte do modelo; a perna são as duas de que ela depende"},
    {"Feet.reach", "Alcance", "Quanto um pé pode subir ou descer"},
    {"Ragdoll.push", "Empurrão", "Em unidades por segundo"},
    {"Ragdoll.part", "Parte atingida", "Do modelo; vazia = o corpo todo"},
    {"Ragdoll.stiffness", "Rigidez", "0 = mole, 1 = quase duro", {}, false, true},
    {"Breakable.speed", "Batida que quebra", "Em unidades por segundo; 0 = só os scripts quebram"},
    {"Breakable.pieces", "Pedaços"},
    {"Breakable.seconds", "Somem em (s)"},
    {"Breakable.inside", "Cor de dentro"},
    {"Breakable.sound", "Som ao quebrar", nullptr, kSounds},
    {"Script.asset", "Arquivo", nullptr, "scripts:.luau"},
    {"Script.values", "Valores", "Em JSON; o script lê em \"values\""},
    {"Spin.degreesPerSecond", "Graus por segundo"},
    {"Slide.path", "Percurso", "Até onde vai, a partir da posição inicial"},
    {"Slide.seconds", "Duração (s)", "Ida e volta"},
    {"Player.number", "Número"},
    {"Camera.mode", "Modo", "follow: em volta do alvo. first: nos olhos dele. fixed: no lugar do alvo. flat: reta, para 2D", "follow|first|fixed|flat"},
    {"Camera.target", "Alvo", "Nome de um objeto; vazio = o jogador"},
    {"Camera.height", "Altura", "Do ponto observado, acima do centro do alvo"},
    {"Camera.side", "Lado", "Só em follow: para a direita, como sobre o ombro; negativo = esquerda"},
    {"Camera.yaw", "Giro", "Inicial, em graus"},
    {"Camera.pitch", "Inclinação", "Inicial, em graus"},
    {"Camera.minPitch", "Inclinação mínima"},
    {"Camera.maxPitch", "Inclinação máxima"},
    {"Camera.turn", "Pode girar"},
    {"Camera.captureMouse", "Prende o mouse", "Gira sem apertar nenhum botão"},
    {"Camera.distance", "Distância", "Em flat, quanto se vê de alto a baixo"},
    {"Camera.minDistance", "Distância mínima"},
    {"Camera.maxDistance", "Distância máxima"},
    {"Camera.fieldOfView", "Abertura", "Em graus"},
    {"Camera.near", "Corte de perto (m)", "Nada mais perto que isto aparece"},
    {"Camera.behind", "Às costas", "Só em follow: gira com o alvo; o mouse não vale"},
    {"Camera.room", "Folga", "Só em follow: o quanto precisa estar livre acima e abaixo do caminho dela. 0 = só o próprio caminho"},
    {"Camera.delay", "Atraso (s)", "Quanto leva para chegar: ao alvo, em flat; à distância e ao giro novos, em follow"},
    {"Camera.low", "Canto mínimo", "Só em flat: não mostra o que fica além"},
    {"Camera.high", "Canto máximo", "Só em flat: não mostra o que fica além"},
    {"Part.scene", "Cena", "O que há nela, em relação a este objeto. Ela não pode ter outras partes dentro", "scenes:.json"},
    {"Part.size", "Tamanho", "A caixa que ela ocupa, do chão para cima"},
    {"Part.distance", "Distância", "Existe enquanto há um jogador a menos que isto da caixa"},
    {"Part.mode", "Quando existe", "near: com alguém por perto. always: sempre. never: nunca. Os scripts podem trocar", "near|always|never"},
    {"Part.remember", "Lembra", "Ao voltar, está como ficou; desligado, como no arquivo"},
    {"SceneSettings.sunDirection", "Direção do sol", "Aponta para o sol"},
    {"SceneSettings.sunColor", "Cor do sol", nullptr, {}, true},
    {"SceneSettings.skyColor", "Cor do céu", nullptr, {}, true},
    {"SceneSettings.horizonColor", "Cor do horizonte", "Também é a cor da névoa", {}, true},
    {"SceneSettings.ambientSky", "Luz do céu", "Luz indireta vinda de cima", {}, true},
    {"SceneSettings.ambientGround", "Luz do chão", "Luz indireta vinda de baixo", {}, true},
    {"SceneSettings.indirectLight", "Luz indireta", "Quanto a luz que bate nas coisas ilumina as outras; 0 = a do céu e do chão chega igual em todo lugar"},
    {"SceneSettings.shadowDistance", "Distância das sombras"},
    {"SceneSettings.fogDistance", "Distância da névoa", "Aqui quase tudo já sumiu; 0 = sem névoa"},
    {"SceneSettings.exposure", "Exposição", "Clareia ou escurece a imagem toda"},
    {"SceneSettings.bloom", "Brilho", "Em volta do que passa do branco"},
    {"SceneSettings.music", "Música", nullptr, kSounds},
    {"SceneSettings.musicVolume", "Volume da música"},
    {"SceneSettings.fallLimit", "Limite de queda", "Abaixo disto, objetos somem e jogadores renascem"},
};

constexpr std::pair<std::string_view, const char*> kComponents[] = {
    {"Transform", "Lugar"},     {"Name", "Nome"},          {"Model", "Aparência"}, {"Sound", "Som"},        {"Video", "Vídeo"},
    {"Material", "Material"},   {"Studio", "Luz só dele"},   {"Light", "Luz"}, {"Particles", "Partículas"},         {"Label", "Etiqueta"},   {"Camera", "Câmera"},
    {"Body", "Colisão"},        {"Character", "Personagem"}, {"Script", "Script"},   {"Spin", "Girar"},
    {"Slide", "Vai e volta"},   {"Spawn", "Ponto de partida"}, {"Player", "Jogador"},
    {"Joint", "Junta"},         {"Vehicle", "Veículo"},      {"Wheel", "Roda"},       {"Seat", "Assento"},
    {"Seated", "Sentado"},      {"Driving", "Comandos do veículo"},
    {"Terrain", "Terreno"},     {"Grass", "Capim"},          {"Plants", "Plantas"},
    {"Part", "Parte do mundo"},  {"Sprite", "Imagem"},       {"SpriteGait", "Andar (imagem)"}, {"Tiles", "Mapa de blocos"},
    {"Animation", "Animação"},  {"Gait", "Andar"},         {"Attachment", "Preso a uma parte"},
    {"Feet", "Pés no chão"},      {"Gaze", "Para onde olha"},  {"Ragdoll", "Corpo mole"},   {"Breakable", "Quebrável"},
};

// Guarda decimais curtos no arquivo: 0.1 em vez de 0.10000012.
float tidy(float value) { return std::round(value * 10000) / 10000; }

} // namespace

const char* componentLabel(const std::string& name) {
    const auto found = std::ranges::find(kComponents, name, &std::pair<std::string_view, const char*>::first);
    return found == std::end(kComponents) ? name.c_str() : found->second;
}

std::optional<Json> FieldEditor::edit(const std::string& owner, const fields::Field& field, const void* data) {
    const std::string path = owner + "." + field.name;
    const auto found = std::ranges::find(kHints, path, &Hint::field);
    const Hint hint = found == std::end(kHints) ? Hint{path, field.name.c_str()} : *found;

    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(hint.label);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort))
        ImGui::SetTooltip("%s%s%s", hint.tip ? hint.tip : "", hint.tip ? "\n" : "", field.name.c_str());
    ImGui::TableNextColumn();
    ImGui::SetNextItemWidth(-FLT_MIN);
    ImGui::PushID(path.c_str());

    std::optional<Json> result;
    const void* source = static_cast<const std::byte*>(data) + field.offset;
    switch (field.kind) {
    case fields::Kind::Bool: {
        bool value = *static_cast<const bool*>(source);
        if (ImGui::Checkbox("##valor", &value)) result = fields::toJson(value);
        break;
    }
    case fields::Kind::Float: {
        float value = *static_cast<const float*>(source);
        const float speed = std::max(std::abs(value) * 0.01f, 0.01f);
        const bool changed = hint.fraction ? ImGui::SliderFloat("##valor", &value, 0, 1, "%.3g")
                                           : ImGui::DragFloat("##valor", &value, speed, 0, 0, "%.3g");
        if (changed && std::isfinite(value)) result = tidy(value);
        break;
    }
    case fields::Kind::Int: {
        int32_t value = *static_cast<const int32_t*>(source);
        if (ImGui::DragInt("##valor", &value, 0.1f)) result = fields::toJson(value);
        break;
    }
    case fields::Kind::Unsigned: {
        uint32_t value = *static_cast<const uint32_t*>(source);
        if (ImGui::DragScalar("##valor", ImGuiDataType_U32, &value, 0.1f)) result = fields::toJson(value);
        break;
    }
    case fields::Kind::Text: {
        const std::string& value = static_cast<const StringId*>(source)->text();
        result = hint.choices.empty() ? editText(value, false) : editChoice(value, hint.choices);
        break;
    }
    case fields::Kind::Vec3: {
        const Vec3 value = *static_cast<const Vec3*>(source);
        std::array parts{value.x, value.y, value.z};
        const bool changed =
            hint.light ? ImGui::ColorEdit3("##valor", parts.data(), ImGuiColorEditFlags_Float | ImGuiColorEditFlags_HDR)
                       : ImGui::DragFloat3("##valor", parts.data(), 0.05f, 0, 0, "%.6g");
        if (changed && std::isfinite(parts[0] + parts[1] + parts[2]))
            result = fields::toJson(Vec3{tidy(parts[0]), tidy(parts[1]), tidy(parts[2])});
        break;
    }
    case fields::Kind::Quat: result = editRotation(*static_cast<const Quat*>(source)); break;
    case fields::Kind::Color: {
        const Color8 value = *static_cast<const Color8*>(source);
        std::array parts{static_cast<float>(value.r) / 255, static_cast<float>(value.g) / 255,
                         static_cast<float>(value.b) / 255};
        if (ImGui::ColorEdit3("##valor", parts.data(), ImGuiColorEditFlags_DisplayHex)) {
            const auto channel = [](float part) {
                return static_cast<uint8_t>(std::lround(std::clamp(part, 0.0f, 1.0f) * 255));
            };
            result = fields::toJson(Color8{channel(parts[0]), channel(parts[1]), channel(parts[2]), value.a});
        }
        break;
    }
    case fields::Kind::Json: {
        const Json& value = *static_cast<const Json*>(source);
        std::string text = value.type() == Json::Type::Null ? "{}" : value.dump();
        while (text.ends_with('\n')) text.pop_back();
        if (const auto typed = editText(text, true)) {
            try {
                result = Json::parse(typed->string());
            } catch (const std::runtime_error& error) {
                log::error("{}: {}", path, error.what());
            }
        }
        break;
    }
    }
    ImGui::PopID();
    return result;
}

std::optional<Json> FieldEditor::editText(const std::string& current, bool multiline) {
    const ImGuiID id = ImGui::GetID("##texto");
    std::string text = typing_ == id ? typed_ : current;
    if (multiline) {
        const auto lines = std::clamp(std::ranges::count(text, '\n') + 1, std::ptrdiff_t{2}, std::ptrdiff_t{12});
        const float height = ImGui::GetTextLineHeight() * static_cast<float>(lines) + ImGui::GetStyle().FramePadding.y * 2;
        ImGui::InputTextMultiline("##texto", &text, {-FLT_MIN, height});
    } else {
        ImGui::InputText("##texto", &text);
    }
    if (ImGui::IsItemActive()) {
        typing_ = id;
        typed_ = text;
    }
    if (!ImGui::IsItemDeactivated()) return std::nullopt;
    typing_ = 0;
    if (!ImGui::IsItemDeactivatedAfterEdit() || text == current) return std::nullopt;
    return Json(text);
}

std::optional<Json> FieldEditor::editChoice(const std::string& current, std::string_view choices) {
    std::optional<Json> result;
    if (!ImGui::BeginCombo("##valor", current.empty() ? "(nenhum)" : current.c_str())) return result;
    const auto option = [&](const std::string& value) {
        if (ImGui::Selectable(value.empty() ? "(nenhum)" : value.c_str(), value == current)) result = Json(value);
    };
    if (choices.starts_with('@')) {
        option({});
        if (rig_ && choices == "@clips")
            for (const Clip& clip : rig_->clips) option(clip.name.text());
        if (rig_ && choices == "@nodes")
            for (const RigNode& node : rig_->nodes)
                if (!node.name.empty()) option(node.name.text());
        if (!rig_) ImGui::TextDisabled("O modelo não tem animações");
        ImGui::EndCombo();
        return result;
    }
    bool files = false;
    for (size_t start = 0; start <= choices.size();) {
        const size_t end = std::min(choices.find('|', start), choices.size());
        const std::string_view choice = choices.substr(start, end - start);
        start = end + 1;
        if (const size_t colon = choice.find(':'); colon != std::string_view::npos) {
            files = true;
            for (const std::string& file : assets_.inFolder(choice.substr(0, colon), choice.substr(colon + 1))) option(file);
        } else {
            option(std::string(choice));
        }
    }
    if (files && choices.find("cube") == std::string_view::npos) option({});
    ImGui::EndCombo();
    return result;
}

std::optional<Json> FieldEditor::editRotation(Quat current) {
    const ImGuiID id = ImGui::GetID("##valor");
    if (turning_ != id || !(turned_ == current)) {
        turning_ = id;
        turned_ = current;
        angles_ = toEuler(current);
        angles_ = {tidy(angles_.x) + 0.0f, tidy(angles_.y) + 0.0f, tidy(angles_.z) + 0.0f}; // sem -0
    }
    std::array parts{angles_.x, angles_.y, angles_.z};
    if (!ImGui::DragFloat3("##valor", parts.data(), 0.5f, 0, 0, "%.5g") ||
        !std::isfinite(parts[0] + parts[1] + parts[2]))
        return std::nullopt;
    angles_ = {parts[0], parts[1], parts[2]};
    turned_ = normalize(fromEuler(angles_));
    return fields::toJson(turned_);
}

} // namespace eng
