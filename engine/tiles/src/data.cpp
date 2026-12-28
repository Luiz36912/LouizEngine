#include <engine/tiles/data.h>

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <format>
#include <stdexcept>
#include <utility>

namespace eng {
namespace {

void check(uint32_t width, uint32_t height) {
    if (width < 1 || height < 1 || width > TileMapData::kMaxSide || height > TileMapData::kMaxSide)
        throw std::invalid_argument(std::format("o mapa precisa ter de 1 a {} casas em cada lado", TileMapData::kMaxSide));
}

void checkImage(uint32_t columns, uint32_t rows) {
    if (columns < 1 || rows < 1 || columns > TileMapData::kMaxTiles || rows > TileMapData::kMaxTiles ||
        columns * rows > TileMapData::kMaxTiles)
        throw std::invalid_argument(std::format("a imagem precisa ter de 1 a {} blocos", TileMapData::kMaxTiles));
}

} // namespace

TileMapData::TileMapData(uint32_t width, uint32_t height, std::string image, uint32_t columns, uint32_t rows)
    : width_(width), height_(height), image_(std::move(image)), columns_(columns), rows_(rows) {
    check(width, height);
    checkImage(columns, rows);
    cells_.assign(size_t{width} * height, 0);
    kinds_.assign(size_t{columns} * rows, TileKind::Solid);
    changed();
}

void TileMapData::changed() {
    static std::atomic<uint64_t> next{1};
    revision_ = next++;
}

void TileMapData::setTile(int x, int y, uint16_t tile) {
    if (!contains(x, y) || tile > tiles() || cells_[at(x, y)] == tile) return;
    cells_[at(x, y)] = tile;
    changed();
}

void TileMapData::setKind(uint16_t tile, TileKind kind) {
    if (tile == 0 || tile > tiles() || kinds_[tile - 1u] == kind) return;
    kinds_[tile - 1u] = kind;
    changed();
}

void TileMapData::resize(uint32_t width, uint32_t height) {
    check(width, height);
    if (width == width_ && height == height_) return;
    std::vector<uint16_t> cells(size_t{width} * height, 0);
    for (uint32_t y = 0; y < std::min(height, height_); ++y)
        std::copy_n(cells_.begin() + static_cast<std::ptrdiff_t>(size_t{y} * width_), std::min(width, width_),
                    cells.begin() + static_cast<std::ptrdiff_t>(size_t{y} * width));
    cells_ = std::move(cells);
    width_ = width;
    height_ = height;
    changed();
}

void TileMapData::setImage(std::string image, uint32_t columns, uint32_t rows) {
    checkImage(columns, rows);
    image_ = std::move(image);
    columns_ = columns;
    rows_ = rows;
    kinds_.resize(tiles(), TileKind::Solid);
    for (uint16_t& cell : cells_)
        if (cell > tiles()) cell = 0;
    changed();
}

} // namespace eng
