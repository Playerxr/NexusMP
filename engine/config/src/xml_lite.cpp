#include "nexus/config/xml_lite.hpp"

#include <cctype>
#include <fstream>
#include <sstream>

namespace nexus::config {

namespace {

class XmlParser {
public:
    explicit XmlParser(std::string_view src) : src_(src) {}

    core::Result<XmlNode> parseDocument() {
        skipPrologAndWs();
        if (pos_ >= src_.size() || src_[pos_] != '<') {
            return core::Result<XmlNode>::failure("Expected XML root element '<'");
        }
        return parseElement(0);
    }

private:
    static constexpr int kMaxDepth = 32;

    void skipWs() noexcept {
        while (pos_ < src_.size() && std::isspace(static_cast<unsigned char>(src_[pos_]))) {
            ++pos_;
        }
    }

    void skipPrologAndWs() {
        while (pos_ < src_.size()) {
            skipWs();
            if (src_.substr(pos_, 4) == "<!--") {
                const auto end = src_.find("-->", pos_ + 4);
                pos_ = (end == std::string_view::npos) ? src_.size() : (end + 3);
                continue;
            }
            if (src_.substr(pos_, 2) == "<?") {
                const auto end = src_.find("?>", pos_ + 2);
                pos_ = (end == std::string_view::npos) ? src_.size() : (end + 2);
                continue;
            }
            break;
        }
    }

    std::string parseName() {
        const std::size_t start = pos_;
        while (pos_ < src_.size()) {
            const char c = src_[pos_];
            const bool ok = std::isalnum(static_cast<unsigned char>(c)) ||
                            c == '_' || c == '-' || c == ':' || c == '.';
            if (!ok) break;
            ++pos_;
        }
        return std::string(src_.substr(start, pos_ - start));
    }

    static std::string unescapeEntities(std::string_view raw) {
        std::string out;
        out.reserve(raw.size());
        for (std::size_t i = 0; i < raw.size(); ++i) {
            if (raw[i] == '&') {
                if (raw.substr(i, 4) == "&lt;") { out.push_back('<'); i += 3; continue; }
                if (raw.substr(i, 4) == "&gt;") { out.push_back('>'); i += 3; continue; }
                if (raw.substr(i, 5) == "&amp;") { out.push_back('&'); i += 4; continue; }
                if (raw.substr(i, 6) == "&quot;") { out.push_back('"'); i += 5; continue; }
                if (raw.substr(i, 6) == "&apos;") { out.push_back('\''); i += 5; continue; }
            }
            out.push_back(raw[i]);
        }
        return out;
    }

    core::Result<XmlNode> parseElement(int depth) {
        if (depth > kMaxDepth) {
            return core::Result<XmlNode>::failure("XML nesting depth exceeded");
        }
        if (pos_ >= src_.size() || src_[pos_] != '<') {
            return core::Result<XmlNode>::failure("Expected '<' at XML element start");
        }
        ++pos_; // '<'

        XmlNode node{};
        node.tag = parseName();
        if (node.tag.empty()) {
            return core::Result<XmlNode>::failure("Empty XML tag name");
        }

        // Parse attributes
        while (pos_ < src_.size()) {
            skipWs();
            if (pos_ >= src_.size()) {
                return core::Result<XmlNode>::failure("Unterminated XML tag <" + node.tag + ">");
            }
            if (src_.substr(pos_, 2) == "/>") {
                pos_ += 2;
                return core::Result<XmlNode>::success(std::move(node));
            }
            if (src_[pos_] == '>') {
                ++pos_;
                break;
            }
            const std::string attrName = parseName();
            if (attrName.empty()) {
                return core::Result<XmlNode>::failure("Malformed XML attribute in <" + node.tag + ">");
            }
            skipWs();
            if (pos_ >= src_.size() || src_[pos_] != '=') {
                return core::Result<XmlNode>::failure("Expected '=' after attribute '" + attrName + "'");
            }
            ++pos_;
            skipWs();
            if (pos_ >= src_.size() || (src_[pos_] != '"' && src_[pos_] != '\'')) {
                return core::Result<XmlNode>::failure("Expected quoted attribute value for '" + attrName + "'");
            }
            const char quote = src_[pos_++];
            const std::size_t valStart = pos_;
            while (pos_ < src_.size() && src_[pos_] != quote) ++pos_;
            if (pos_ >= src_.size()) {
                return core::Result<XmlNode>::failure("Unterminated attribute value for '" + attrName + "'");
            }
            node.attributes[attrName] = unescapeEntities(src_.substr(valStart, pos_ - valStart));
            ++pos_; // closing quote
        }

        // Parse child nodes & text until </tag>
        while (pos_ < src_.size()) {
            if (src_.substr(pos_, 4) == "<!--") {
                const auto end = src_.find("-->", pos_ + 4);
                pos_ = (end == std::string_view::npos) ? src_.size() : (end + 3);
                continue;
            }
            if (src_.substr(pos_, 2) == "</") {
                pos_ += 2;
                const std::string closeTag = parseName();
                skipWs();
                if (pos_ >= src_.size() || src_[pos_] != '>') {
                    return core::Result<XmlNode>::failure("Expected '>' in closing tag </" + closeTag);
                }
                ++pos_;
                if (closeTag != node.tag) {
                    return core::Result<XmlNode>::failure(
                        "Mismatched closing tag </" + closeTag + "> for <" + node.tag + ">");
                }
                return core::Result<XmlNode>::success(std::move(node));
            }
            if (src_[pos_] == '<') {
                auto child = parseElement(depth + 1);
                if (!child.ok) return child;
                node.children.push_back(std::move(child.value));
            } else {
                const std::size_t tStart = pos_;
                while (pos_ < src_.size() && src_[pos_] != '<') ++pos_;
                std::string chunk = unescapeEntities(src_.substr(tStart, pos_ - tStart));
                // Trim pure whitespace chunks between elements
                bool allWs = true;
                for (char c : chunk) {
                    if (!std::isspace(static_cast<unsigned char>(c))) {
                        allWs = false;
                        break;
                    }
                }
                if (!allWs) {
                    node.text += chunk;
                }
            }
        }
        return core::Result<XmlNode>::failure("Missing closing tag </" + node.tag + ">");
    }

    std::string_view src_;
    std::size_t pos_{0};
};

} // namespace

core::Result<XmlNode> XmlNode::parse(std::string_view xmlText) {
    XmlParser p(xmlText);
    return p.parseDocument();
}

core::Result<XmlNode> XmlNode::parseFile(const std::string& filePath) {
    std::ifstream ifs(filePath, std::ios::binary);
    if (!ifs) {
        return core::Result<XmlNode>::failure("Cannot open XML file: " + filePath);
    }
    std::ostringstream oss;
    oss << ifs.rdbuf();
    return parse(oss.str());
}

} // namespace nexus::config
