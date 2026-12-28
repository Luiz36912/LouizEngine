#pragma once
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace eng {

// Valor JSON. Objetos preservam a ordem das chaves, para o arquivo salvo não
// embaralhar. Os acessos lançam std::runtime_error se o tipo não for o esperado.
class Json {
public:
    enum class Type { Null, Bool, Number, String, Array, Object };

    Json() = default;
    Json(bool value) : type_(Type::Bool), bool_(value) {}
    Json(double value) : type_(Type::Number), number_(value) {}
    Json(float value); // guarda a forma decimal curta: 0.1f vira 0.1
    Json(int32_t value) : Json(static_cast<double>(value)) {}
    Json(uint32_t value) : Json(static_cast<double>(value)) {}
    Json(std::string value) : type_(Type::String), string_(std::move(value)) {}
    Json(const char* value) : Json(std::string(value)) {}
    static Json array();
    static Json object();

    // Lança std::runtime_error com a linha do erro.
    static Json parse(std::string_view text);
    // Indentado, com listas e objetos curtos em uma linha; termina com quebra de linha.
    std::string dump() const;
    bool operator==(const Json&) const = default; // objetos: também a ordem das chaves

    Type type() const { return type_; }
    bool isObject() const { return type_ == Type::Object; }
    bool isArray() const { return type_ == Type::Array; }

    bool boolean() const;
    double number() const;
    float real() const { return static_cast<float>(number()); }
    uint32_t unsignedInteger() const; // também exige inteiro entre 0 e 2^32-1
    int32_t integer() const;
    const std::string& string() const;

    std::span<const Json> items() const;            // elementos ou valores do objeto
    const std::vector<std::string>& keys() const;   // na mesma ordem de items()
    const Json* find(std::string_view key) const;   // nullptr se faltar
    const Json& at(std::string_view key) const;     // lança se faltar
    const Json& at(size_t index) const;             // lança se passar do fim

    void push(Json value);
    void set(std::string key, Json value); // substitui se já existir

private:
    void expect(Type type) const;
    void write(std::string& out, int depth) const;
    bool writeFlat(std::string& out, size_t limit) const; // false se passar do limite

    Type type_ = Type::Null;
    bool bool_ = false;
    double number_ = 0;
    std::string string_;
    std::vector<Json> items_;
    std::vector<std::string> keys_;
};

} // namespace eng
