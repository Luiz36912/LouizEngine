#pragma once
#include <engine/core/math.h>

namespace eng {

struct Camera {
    Vec3 position;
    float yaw = 0;   // radianos; 0 olha para -Z, positivo gira para a esquerda
    float pitch = 0; // radianos; positivo olha para cima
    float fovY = radians(60);
    float nearPlane = 0.1f;
    float focus = 0; // só nas retas: a distância até o plano observado; a névoa começa nele

    // Quase sem perspectiva, para jogos 2D: vê height unidades de alto a baixo em volta de center, sem que nada diminua com a
    // distância. É uma câmera comum, muito longe e com muito zoom.
    static Camera flat(Vec3 center, float height, float yaw = 0, float pitch = 0);
    bool isFlat() const { return focus > 0; }

    Vec3 forward() const;
    Vec3 right() const;
    // Direção de um ponto da imagem; x e y vão de -1 a 1, para a direita e para cima.
    Vec3 ray(float x, float y, float aspect) const;
    Vec3 watched() const { return position + forward() * focus; } // de onde medir distâncias: nas retas, o centro do plano observado
    float distanceTo(Vec3 point) const; // nas retas, a partir do plano observado
    Mat4 view() const;
    Mat4 projection(float aspect) const;
};

} // namespace eng
