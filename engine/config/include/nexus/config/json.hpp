#pragma once

#include "nexus/core/types.hpp"

#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace nexus::config {

/**
 * Lightweight, strict RFC-8259 JSON DOM parser & serializer with recursion depth protection.
 */
class JsonValue {
public:
    enum class Type { Null, Bool, Number, String, Array, Object };

    using Array = std::vector<JsonValue>;
    using Object = std::map<std::string, JsonValue>;

    JsonValue() = default;
    explicit JsonValue(bool b) : type_(Type::Bool), boolVal_(b) {}
    explicit JsonValue(double n) : type_(Type::Number), numVal_(n) {}
    explicit JsonValue(std::string s) : type_(Type::String), strVal_(std::move(s)) {}
    explicit JsonValue(Array a) : type_(Type::Array), arrVal_(std::move(a)) {}
    explicit JsonValue(Object o) : type_(Type::Object), objVal_(std::move(o)) {}

    Type type() const noexcept { return type_; }
    bool isNull() const noexcept { return type_ == Type::Null; }
    bool isBool() const noexcept { return type_ == Type::Bool; }
    bool isNumber() const noexcept { return type_ == Type::Number; }
    bool isString() const noexcept { return type_ == Type::String; }
    bool isArray() const noexcept { return type_ == Type::Array; }
    bool isObject() const noexcept { return type_ == Type::Object; }

    bool asBool(bool fallback = false) const noexcept {
        return isBool() ? boolVal_ : fallback;
    }

    double asNumber(double fallback = 0.0) const noexcept {
        return isNumber() ? numVal_ : fallback;
    }

    float asFloat(float fallback = 0.0f) const noexcept {
        return isNumber() ? static_cast<float>(numVal_) : fallback;
    }

    int asInt(int fallback = 0) const noexcept {
        return isNumber() ? static_cast<int>(numVal_) : fallback;
    }

    const std::string& asString() const noexcept {
        static const std::string kEmpty{};
        return isString() ? strVal_ : kEmpty;
    }

    std::string asStringOr(const std::string& fallback) const {
        return isString() ? strVal_ : fallback;
    }

    const Array& asArray() const noexcept {
        static const Array kEmpty{};
        return isArray() ? arrVal_ : kEmpty;
    }

    const Object& asObject() const noexcept {
        static const Object kEmpty{};
        return isObject() ? objVal_ : kEmpty;
    }

    bool hasKey(const std::string& key) const noexcept {
        return isObject() && (objVal_.find(key) != objVal_.end());
    }

    const JsonValue& get(const std::string& key) const noexcept {
        static const JsonValue kNull{};
        if (!isObject()) return kNull;
        const auto it = objVal_.find(key);
        return (it != objVal_.end()) ? it->second : kNull;
    }

    std::string dump(int indent = -1) const;

    static core::Result<JsonValue> parse(std::string_view input);
    static core::Result<JsonValue> parseFile(const std::string& filePath);

private:
    void dumpImpl(std::string& out, int indent, int depth) const;

    Type type_{Type::Null};
    bool boolVal_{false};
    double numVal_{0.0};
    std::string strVal_{};
    Array arrVal_{};
    Object objVal_{};
};

} // namespace nexus::config
