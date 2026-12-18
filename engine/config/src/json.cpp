#include "nexus/config/json.hpp"

#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>

namespace nexus::config {

namespace {

class Parser {
public:
    explicit Parser(std::string_view src) : src_(src) {}

    core::Result<JsonValue> parseRoot() {
        skipWs();
        auto res = parseValue(0);
        if (!res.ok) return res;
        skipWs();
        if (pos_ != src_.size()) {
            return core::Result<JsonValue>::failure("Trailing characters at byte " + std::to_string(pos_));
        }
        return res;
    }

private:
    static constexpr int kMaxDepth = 32;

    void skipWs() noexcept {
        while (pos_ < src_.size() && std::isspace(static_cast<unsigned char>(src_[pos_]))) {
            ++pos_;
        }
    }

    core::Result<JsonValue> parseValue(int depth) {
        if (depth > kMaxDepth) {
            return core::Result<JsonValue>::failure("JSON maximum nesting depth exceeded");
        }
        skipWs();
        if (pos_ >= src_.size()) {
            return core::Result<JsonValue>::failure("Unexpected end of JSON");
        }

        const char c = src_[pos_];
        if (c == '{') return parseObject(depth + 1);
        if (c == '[') return parseArray(depth + 1);
        if (c == '"') {
            auto s = parseString();
            if (!s.ok) return core::Result<JsonValue>::failure(s.error);
            return core::Result<JsonValue>::success(JsonValue(std::move(s.value)));
        }
        if (c == 't' && src_.substr(pos_, 4) == "true") {
            pos_ += 4;
            return core::Result<JsonValue>::success(JsonValue(true));
        }
        if (c == 'f' && src_.substr(pos_, 5) == "false") {
            pos_ += 5;
            return core::Result<JsonValue>::success(JsonValue(false));
        }
        if (c == 'n' && src_.substr(pos_, 4) == "null") {
            pos_ += 4;
            return core::Result<JsonValue>::success(JsonValue());
        }
        if (c == '-' || std::isdigit(static_cast<unsigned char>(c))) {
            return parseNumber();
        }
        return core::Result<JsonValue>::failure(
            std::string("Unexpected character '") + c + "' at byte " + std::to_string(pos_));
    }

    core::Result<std::string> parseString() {
        ++pos_; // skip opening '"'
        std::string out;
        while (pos_ < src_.size()) {
            const char c = src_[pos_++];
            if (c == '"') {
                return core::Result<std::string>::success(std::move(out));
            }
            if (static_cast<unsigned char>(c) < 0x20U) {
                return core::Result<std::string>::failure("Unescaped control character in string");
            }
            if (c == '\\') {
                if (pos_ >= src_.size()) {
                    return core::Result<std::string>::failure("Unterminated escape sequence");
                }
                const char esc = src_[pos_++];
                switch (esc) {
                    case '"':  out.push_back('"'); break;
                    case '\\': out.push_back('\\'); break;
                    case '/':  out.push_back('/'); break;
                    case 'b':  out.push_back('\b'); break;
                    case 'f':  out.push_back('\f'); break;
                    case 'n':  out.push_back('\n'); break;
                    case 'r':  out.push_back('\r'); break;
                    case 't':  out.push_back('\t'); break;
                    case 'u': {
                        if (pos_ + 4 > src_.size()) {
                            return core::Result<std::string>::failure("Invalid \\uXXXX escape");
                        }
                        unsigned int code = 0;
                        for (int i = 0; i < 4; ++i) {
                            const char hc = src_[pos_++];
                            code <<= 4U;
                            if (hc >= '0' && hc <= '9') code |= static_cast<unsigned int>(hc - '0');
                            else if (hc >= 'a' && hc <= 'f') code |= static_cast<unsigned int>(10 + hc - 'a');
                            else if (hc >= 'A' && hc <= 'F') code |= static_cast<unsigned int>(10 + hc - 'A');
                            else return core::Result<std::string>::failure("Invalid hex in \\uXXXX");
                        }
                        if (code <= 0x7FU) {
                            out.push_back(static_cast<char>(code));
                        } else if (code <= 0x7FFU) {
                            out.push_back(static_cast<char>(0xC0U | ((code >> 6U) & 0x1FU)));
                            out.push_back(static_cast<char>(0x80U | (code & 0x3FU)));
                        } else {
                            out.push_back(static_cast<char>(0xE0U | ((code >> 12U) & 0x0FU)));
                            out.push_back(static_cast<char>(0x80U | ((code >> 6U) & 0x3FU)));
                            out.push_back(static_cast<char>(0x80U | (code & 0x3FU)));
                        }
                        break;
                    }
                    default:
                        return core::Result<std::string>::failure("Invalid escape sequence");
                }
            } else {
                out.push_back(c);
            }
        }
        return core::Result<std::string>::failure("Unterminated JSON string");
    }

    core::Result<JsonValue> parseNumber() {
        const std::size_t start = pos_;
        if (src_[pos_] == '-') ++pos_;
        if (pos_ >= src_.size() || !std::isdigit(static_cast<unsigned char>(src_[pos_]))) {
            return core::Result<JsonValue>::failure("Invalid JSON number");
        }
        while (pos_ < src_.size() && std::isdigit(static_cast<unsigned char>(src_[pos_]))) ++pos_;
        if (pos_ < src_.size() && src_[pos_] == '.') {
            ++pos_;
            if (pos_ >= src_.size() || !std::isdigit(static_cast<unsigned char>(src_[pos_]))) {
                return core::Result<JsonValue>::failure("Invalid fractional JSON number");
            }
            while (pos_ < src_.size() && std::isdigit(static_cast<unsigned char>(src_[pos_]))) ++pos_;
        }
        if (pos_ < src_.size() && (src_[pos_] == 'e' || src_[pos_] == 'E')) {
            ++pos_;
            if (pos_ < src_.size() && (src_[pos_] == '+' || src_[pos_] == '-')) ++pos_;
            if (pos_ >= src_.size() || !std::isdigit(static_cast<unsigned char>(src_[pos_]))) {
                return core::Result<JsonValue>::failure("Invalid exponent in JSON number");
            }
            while (pos_ < src_.size() && std::isdigit(static_cast<unsigned char>(src_[pos_]))) ++pos_;
        }
        const std::string token(src_.substr(start, pos_ - start));
        char* endPtr = nullptr;
        const double val = std::strtod(token.c_str(), &endPtr);
        if (!std::isfinite(val)) {
            return core::Result<JsonValue>::failure("Non-finite JSON number");
        }
        return core::Result<JsonValue>::success(JsonValue(val));
    }

    core::Result<JsonValue> parseArray(int depth) {
        ++pos_; // skip '['
        JsonValue::Array arr;
        skipWs();
        if (pos_ < src_.size() && src_[pos_] == ']') {
            ++pos_;
            return core::Result<JsonValue>::success(JsonValue(std::move(arr)));
        }
        while (pos_ < src_.size()) {
            auto elem = parseValue(depth);
            if (!elem.ok) return elem;
            arr.push_back(std::move(elem.value));
            skipWs();
            if (pos_ < src_.size() && src_[pos_] == ',') {
                ++pos_;
                continue;
            }
            if (pos_ < src_.size() && src_[pos_] == ']') {
                ++pos_;
                return core::Result<JsonValue>::success(JsonValue(std::move(arr)));
            }
            return core::Result<JsonValue>::failure("Expected ',' or ']' in JSON array");
        }
        return core::Result<JsonValue>::failure("Unterminated JSON array");
    }

    core::Result<JsonValue> parseObject(int depth) {
        ++pos_; // skip '{'
        JsonValue::Object obj;
        skipWs();
        if (pos_ < src_.size() && src_[pos_] == '}') {
            ++pos_;
            return core::Result<JsonValue>::success(JsonValue(std::move(obj)));
        }
        while (pos_ < src_.size()) {
            skipWs();
            if (pos_ >= src_.size() || src_[pos_] != '"') {
                return core::Result<JsonValue>::failure("Expected string key in JSON object");
            }
            auto key = parseString();
            if (!key.ok) return core::Result<JsonValue>::failure(key.error);
            skipWs();
            if (pos_ >= src_.size() || src_[pos_] != ':') {
                return core::Result<JsonValue>::failure("Expected ':' after key in JSON object");
            }
            ++pos_;
            auto val = parseValue(depth);
            if (!val.ok) return val;
            obj[std::move(key.value)] = std::move(val.value);
            skipWs();
            if (pos_ < src_.size() && src_[pos_] == ',') {
                ++pos_;
                continue;
            }
            if (pos_ < src_.size() && src_[pos_] == '}') {
                ++pos_;
                return core::Result<JsonValue>::success(JsonValue(std::move(obj)));
            }
            return core::Result<JsonValue>::failure("Expected ',' or '}' in JSON object");
        }
        return core::Result<JsonValue>::failure("Unterminated JSON object");
    }

    std::string_view src_;
    std::size_t pos_{0};
};

void appendEscapedString(std::string& out, const std::string& s) {
    out.push_back('"');
    for (unsigned char c : s) {
        switch (c) {
            case '"':  out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20U) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned int>(c));
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(c));
                }
        }
    }
    out.push_back('"');
}

} // namespace

core::Result<JsonValue> JsonValue::parse(std::string_view input) {
    Parser p(input);
    return p.parseRoot();
}

core::Result<JsonValue> JsonValue::parseFile(const std::string& filePath) {
    std::ifstream ifs(filePath, std::ios::binary);
    if (!ifs) {
        return core::Result<JsonValue>::failure("Unable to open JSON file: " + filePath);
    }
    std::ostringstream oss;
    oss << ifs.rdbuf();
    return parse(oss.str());
}

std::string JsonValue::dump(int indent) const {
    std::string out;
    dumpImpl(out, indent, 0);
    return out;
}

void JsonValue::dumpImpl(std::string& out, int indent, int depth) const {
    switch (type_) {
        case Type::Null:
            out += "null";
            break;
        case Type::Bool:
            out += (boolVal_ ? "true" : "false");
            break;
        case Type::Number: {
            std::ostringstream oss;
            oss << numVal_;
            out += oss.str();
            break;
        }
        case Type::String:
            appendEscapedString(out, strVal_);
            break;
        case Type::Array: {
            if (arrVal_.empty()) {
                out += "[]";
                break;
            }
            out.push_back('[');
            for (std::size_t i = 0; i < arrVal_.size(); ++i) {
                if (indent >= 0) {
                    out.push_back('\n');
                    out.append(static_cast<std::size_t>((depth + 1) * indent), ' ');
                }
                arrVal_[i].dumpImpl(out, indent, depth + 1);
                if (i + 1 < arrVal_.size()) out.push_back(',');
            }
            if (indent >= 0) {
                out.push_back('\n');
                out.append(static_cast<std::size_t>(depth * indent), ' ');
            }
            out.push_back(']');
            break;
        }
        case Type::Object: {
            if (objVal_.empty()) {
                out += "{}";
                break;
            }
            out.push_back('{');
            std::size_t idx = 0;
            for (const auto& [k, v] : objVal_) {
                if (indent >= 0) {
                    out.push_back('\n');
                    out.append(static_cast<std::size_t>((depth + 1) * indent), ' ');
                }
                appendEscapedString(out, k);
                out += (indent >= 0 ? ": " : ":");
                v.dumpImpl(out, indent, depth + 1);
                if (++idx < objVal_.size()) out.push_back(',');
            }
            if (indent >= 0) {
                out.push_back('\n');
                out.append(static_cast<std::size_t>(depth * indent), ' ');
            }
            out.push_back('}');
            break;
        }
    }
}

} // namespace nexus::config
