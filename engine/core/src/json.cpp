#include <engine/core/json.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <format>
#include <stdexcept>
#include <system_error>
#include <utility>

namespace eng {
namespace {

constexpr int kMaxDepth = 64; // evita estouro de pilha com arquivo malicioso
constexpr std::array kTypeNames{"nulo", "booleano", "número", "texto", "lista", "objeto"};

class Parser {
public:
    explicit Parser(std::string_view text) : text_(text) {
        if (text_.starts_with("\xEF\xBB\xBF")) position_ = 3; // marca UTF-8 de alguns editores
    }

    Json document() {
        Json value = parseValue(0);
        skipSpace();
        if (position_ != text_.size()) fail("conteúdo depois do fim");
        return value;
    }

private:
    [[noreturn]] void fail(std::string_view reason) const {
        const auto line = 1 + std::count(text_.begin(), text_.begin() + static_cast<std::ptrdiff_t>(position_), '\n');
        throw std::runtime_error(std::format("JSON, linha {}: {}", line, reason));
    }

    void skipSpace() {
        while (position_ < text_.size() && std::string_view(" \t\r\n").find(text_[position_]) != std::string_view::npos) ++position_;
    }
    char peek() const { return position_ < text_.size() ? text_[position_] : '\0'; }
    bool accept(char c) {
        skipSpace();
        if (peek() != c || position_ == text_.size()) return false;
        ++position_;
        return true;
    }
    void require(char c) {
        if (!accept(c)) fail(std::format("esperado '{}'", c));
    }
    bool acceptWord(std::string_view word) {
        if (!text_.substr(position_).starts_with(word)) return false;
        position_ += word.size();
        return true;
    }

    Json parseValue(int depth) {
        if (depth > kMaxDepth) fail("aninhamento excessivo");
        skipSpace();
        switch (peek()) {
        case '{': return parseObject(depth);
        case '[': return parseArray(depth);
        case '"': return parseString();
        case 't':
            if (acceptWord("true")) return true;
            break;
        case 'f':
            if (acceptWord("false")) return false;
            break;
        case 'n':
            if (acceptWord("null")) return {};
            break;
        default: return parseNumber();
        }
        fail("valor inválido");
    }

    Json parseObject(int depth) {
        require('{');
        Json object = Json::object();
        if (accept('}')) return object;
        do {
            skipSpace();
            std::string key = parseString();
            if (object.find(key)) fail(std::format("chave repetida \"{}\"", key));
            require(':');
            object.set(std::move(key), parseValue(depth + 1));
        } while (accept(','));
        require('}');
        return object;
    }

    Json parseArray(int depth) {
        require('[');
        Json array = Json::array();
        if (accept(']')) return array;
        do array.push(parseValue(depth + 1));
        while (accept(','));
        require(']');
        return array;
    }

    Json parseNumber() {
        // from_chars não depende do idioma do sistema (vírgula decimal).
        double value = 0;
        const char* begin = text_.data() + position_;
        const char* end = text_.data() + text_.size();
        const auto [stop, error] = std::from_chars(begin, end, value);
        if (error != std::errc{} || !std::isfinite(value)) fail("valor inválido");
        position_ += static_cast<size_t>(stop - begin);
        return value;
    }

    std::string parseString() {
        require('"');
        std::string out;
        for (;;) {
            if (position_ >= text_.size()) fail("texto sem fim");
            const char c = text_[position_++];
            if (c == '"') return out;
            if (static_cast<unsigned char>(c) < 0x20) fail("quebra de linha ou controle dentro de texto");
            if (c != '\\') {
                out += c;
                continue;
            }
            const char escape = peek();
            ++position_;
            switch (escape) {
            case '"':
            case '\\':
            case '/': out += escape; break;
            case 'b': out += '\b'; break;
            case 'f': out += '\f'; break;
            case 'n': out += '\n'; break;
            case 'r': out += '\r'; break;
            case 't': out += '\t'; break;
            case 'u': appendUtf8(out, parseCodePoint()); break;
            default: fail("escape inválido");
            }
        }
    }

    uint32_t parseHex4() {
        uint32_t value = 0;
        const std::string_view digits = text_.substr(std::min(position_, text_.size()), 4);
        const auto [stop, error] = std::from_chars(digits.data(), digits.data() + digits.size(), value, 16);
        if (digits.size() != 4 || error != std::errc{} || stop != digits.data() + 4) fail("escape \\u inválido");
        position_ += 4;
        return value;
    }

    uint32_t parseCodePoint() {
        const uint32_t first = parseHex4();
        if (first < 0xD800 || first > 0xDFFF) return first;
        if (first > 0xDBFF || !acceptWord("\\u")) fail("escape \\u inválido");
        const uint32_t second = parseHex4();
        if (second < 0xDC00 || second > 0xDFFF) fail("escape \\u inválido");
        return 0x10000 + ((first - 0xD800) << 10) + (second - 0xDC00);
    }

    static void appendUtf8(std::string& out, uint32_t code) {
        const auto tail = [&](int shift) { out += static_cast<char>(0x80 | ((code >> shift) & 0x3F)); };
        if (code < 0x80) {
            out += static_cast<char>(code);
        } else if (code < 0x800) {
            out += static_cast<char>(0xC0 | (code >> 6));
            tail(0);
        } else if (code < 0x10000) {
            out += static_cast<char>(0xE0 | (code >> 12));
            tail(6);
            tail(0);
        } else {
            out += static_cast<char>(0xF0 | (code >> 18));
            tail(12);
            tail(6);
            tail(0);
        }
    }

    std::string_view text_;
    size_t position_ = 0;
};

void writeString(std::string& out, std::string_view text) {
    out += '"';
    for (const char c : text) {
        if (c == '"' || c == '\\') (out += '\\') += c;
        else if (c == '\n') out += "\\n";
        else if (static_cast<unsigned char>(c) < 0x20) out += std::format("\\u{:04x}", static_cast<unsigned>(c));
        else out += c;
    }
    out += '"';
}

} // namespace

Json::Json(float value) : type_(Type::Number) {
    if (!std::isfinite(value)) throw std::runtime_error("JSON não representa número infinito ou inválido");
    std::array<char, 32> buffer;
    const auto written = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value);
    std::from_chars(buffer.data(), written.ptr, number_);
}

Json Json::array() {
    Json value;
    value.type_ = Type::Array;
    return value;
}
Json Json::object() {
    Json value;
    value.type_ = Type::Object;
    return value;
}
Json Json::parse(std::string_view text) { return Parser(text).document(); }

void Json::expect(Type type) const {
    if (type_ != type)
        throw std::runtime_error(std::format("esperado {}, encontrado {}", kTypeNames[static_cast<size_t>(type)],
                                             kTypeNames[static_cast<size_t>(type_)]));
}

bool Json::boolean() const {
    expect(Type::Bool);
    return bool_;
}
double Json::number() const {
    expect(Type::Number);
    return number_;
}
uint32_t Json::unsignedInteger() const {
    const double value = number();
    if (value < 0 || value > UINT32_MAX || value != std::floor(value))
        throw std::runtime_error(std::format("esperado inteiro não negativo, encontrado {}", value));
    return static_cast<uint32_t>(value);
}
int32_t Json::integer() const {
    const double value = number();
    if (value < INT32_MIN || value > INT32_MAX || value != std::floor(value))
        throw std::runtime_error(std::format("esperado inteiro, encontrado {}", value));
    return static_cast<int32_t>(value);
}
const std::string& Json::string() const {
    expect(Type::String);
    return string_;
}
std::span<const Json> Json::items() const {
    if (type_ != Type::Object) expect(Type::Array);
    return items_;
}
const std::vector<std::string>& Json::keys() const {
    expect(Type::Object);
    return keys_;
}
const Json* Json::find(std::string_view key) const {
    expect(Type::Object);
    const auto found = std::ranges::find(keys_, key);
    return found == keys_.end() ? nullptr : &items_[static_cast<size_t>(found - keys_.begin())];
}
const Json& Json::at(std::string_view key) const {
    if (const Json* value = find(key)) return *value;
    throw std::runtime_error(std::format("falta a chave \"{}\"", key));
}
const Json& Json::at(size_t index) const {
    expect(Type::Array);
    if (index >= items_.size()) throw std::runtime_error(std::format("lista sem o elemento {}", index));
    return items_[index];
}
void Json::push(Json value) {
    expect(Type::Array);
    items_.push_back(std::move(value));
}
void Json::set(std::string key, Json value) {
    expect(Type::Object);
    if (const auto found = std::ranges::find(keys_, key); found != keys_.end()) {
        items_[static_cast<size_t>(found - keys_.begin())] = std::move(value);
        return;
    }
    keys_.push_back(std::move(key));
    items_.push_back(std::move(value));
}

std::string Json::dump() const {
    std::string out;
    write(out, 0);
    out += '\n';
    return out;
}

bool Json::writeFlat(std::string& out, size_t limit) const {
    if (type_ != Type::Array && type_ != Type::Object) {
        write(out, 0);
        return out.size() <= limit;
    }
    const bool object = type_ == Type::Object;
    out += object ? '{' : '[';
    for (size_t i = 0; i < items_.size(); ++i) {
        if (i > 0) out += ", ";
        if (object) {
            writeString(out, keys_[i]);
            out += ": ";
        }
        if (!items_[i].writeFlat(out, limit)) return false; // para cedo: não repete trabalho em árvores grandes
    }
    out += object ? '}' : ']';
    return out.size() <= limit;
}

void Json::write(std::string& out, int depth) const {
    constexpr size_t kLineLimit = 110;
    if (type_ == Type::Array || type_ == Type::Object) {
        const size_t start = out.size();
        if (writeFlat(out, start + kLineLimit)) return;
        out.resize(start);
    }
    const auto newLine = [&](int level) { out.append(1, '\n').append(static_cast<size_t>(level) * 2, ' '); };
    switch (type_) {
    case Type::Null: out += "null"; return;
    case Type::Bool: out += bool_ ? "true" : "false"; return;
    case Type::Number: {
        std::array<char, 32> buffer;
        out.append(buffer.data(), std::to_chars(buffer.data(), buffer.data() + buffer.size(), number_).ptr);
        return;
    }
    case Type::String: writeString(out, string_); return;
    case Type::Array: {
        out += '[';
        for (size_t i = 0; i < items_.size(); ++i) {
            if (i > 0) out += ',';
            newLine(depth + 1);
            items_[i].write(out, depth + 1);
        }
        newLine(depth);
        out += ']';
        return;
    }
    case Type::Object:
        out += '{';
        for (size_t i = 0; i < items_.size(); ++i) {
            if (i > 0) out += ',';
            newLine(depth + 1);
            writeString(out, keys_[i]);
            out += ": ";
            items_[i].write(out, depth + 1);
        }
        newLine(depth);
        out += '}';
        return;
    }
}

} // namespace eng
