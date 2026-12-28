#include <engine/tiles/boxes.h>

#include <algorithm>
#include <cstddef>

namespace eng {

std::vector<TileBox> tileBoxes(const TileMapData& map) {
    std::vector<TileBox> done;
    std::vector<TileBox> open; // terminam na fileira de baixo e ainda podem crescer para cima
    std::vector<TileBox> row;
    std::vector<TileBox> next;
    for (uint32_t y = 0; y < map.height(); ++y) {
        row.clear();
        for (uint32_t x = 0; x < map.width(); ++x) {
            const TileKind kind = map.kind(static_cast<int>(x), static_cast<int>(y));
            if (kind == TileKind::Air) continue;
            const bool joins = (kind == TileKind::Solid || kind == TileKind::Platform) && !row.empty() &&
                               row.back().kind == kind && row.back().x + row.back().width == x;
            if (joins) ++row.back().width;
            else row.push_back({kind, x, y, 1, 1});
        }
        next.clear();
        size_t below = 0; // as duas listas estão em ordem de x
        for (const TileBox& piece : row) {
            if (piece.kind != TileKind::Solid) {
                done.push_back(piece);
                continue;
            }
            while (below < open.size() && open[below].x < piece.x) done.push_back(open[below++]);
            if (below < open.size() && open[below].x == piece.x && open[below].width == piece.width) {
                next.push_back(open[below++]);
                ++next.back().height;
            } else {
                next.push_back(piece);
            }
        }
        done.insert(done.end(), open.begin() + static_cast<std::ptrdiff_t>(below), open.end());
        open.swap(next);
    }
    done.insert(done.end(), open.begin(), open.end());
    return done;
}

} // namespace eng
