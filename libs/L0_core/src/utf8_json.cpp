#include "islwe/core/utf8_json.hpp"

#include <charconv>
#include <cstdio>
#include <utility>

namespace islwe {

bool utf8_decode_next(std::string_view s, std::size_t& index, char32_t& cp_out) noexcept {
    if (index >= s.size()) return false;
    const auto b0 = static_cast<std::uint8_t>(s[index]);
    if (b0 <= 0x7Fu) {
        cp_out = b0;
        index += 1;
        return true;
    }
    if (b0 >= 0xC2u && b0 <= 0xDFu) {
        if (index + 1 >= s.size()) return false;
        const auto b1 = static_cast<std::uint8_t>(s[index + 1]);
        if ((b1 & 0xC0u) != 0x80u) return false;
        cp_out = (static_cast<char32_t>(b0 & 0x1Fu) << 6) | static_cast<char32_t>(b1 & 0x3Fu);
        index += 2;
        return true;
    }
    if (b0 >= 0xE0u && b0 <= 0xEFu) {
        if (index + 2 >= s.size()) return false;
        const auto b1 = static_cast<std::uint8_t>(s[index + 1]);
        const auto b2 = static_cast<std::uint8_t>(s[index + 2]);
        if ((b2 & 0xC0u) != 0x80u) return false;
        if (b0 == 0xE0u) {
            if (b1 < 0xA0u || b1 > 0xBFu) return false;
        } else if (b0 == 0xEDu) {
            if (b1 < 0x80u || b1 > 0x9Fu) return false; // Rejects UTF-16 surrogates U+D800.U+DFFF
        } else {
            if (b1 < 0x80u || b1 > 0xBFu) return false;
        }
        cp_out = (static_cast<char32_t>(b0 & 0x0Fu) << 12) | (static_cast<char32_t>(b1 & 0x3Fu) << 6) |
                 static_cast<char32_t>(b2 & 0x3Fu);
        index += 3;
        return true;
    }
    if (b0 >= 0xF0u && b0 <= 0xF4u) {
        if (index + 3 >= s.size()) return false;
        const auto b1 = static_cast<std::uint8_t>(s[index + 1]);
        const auto b2 = static_cast<std::uint8_t>(s[index + 2]);
        const auto b3 = static_cast<std::uint8_t>(s[index + 3]);
        if ((b2 & 0xC0u) != 0x80u || (b3 & 0xC0u) != 0x80u) return false;
        if (b0 == 0xF0u) {
            if (b1 < 0x90u || b1 > 0xBFu) return false;
        } else if (b0 == 0xF4u) {
            if (b1 < 0x80u || b1 > 0x8Fu) return false; // Rejects > U+10FFFF
        } else {
            if (b1 < 0x80u || b1 > 0xBFu) return false;
        }
        cp_out = (static_cast<char32_t>(b0 & 0x07u) << 18) | (static_cast<char32_t>(b1 & 0x3Fu) << 12) |
                 (static_cast<char32_t>(b2 & 0x3Fu) << 6) | static_cast<char32_t>(b3 & 0x3Fu);
        index += 4;
        return true;
    }
    return false;
}

bool utf8_is_well_formed(std::string_view s) noexcept {
    std::size_t idx = 0;
    char32_t cp = 0;
    while (idx < s.size()) {
        if (!utf8_decode_next(s, idx, cp)) return false;
    }
    return true;
}

void utf8_append_codepoint(std::string& out, char32_t cp) {
    if (cp <= 0x7Fu) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FFu) {
        out.push_back(static_cast<char>(0xC0u | (cp >> 6)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else if (cp <= 0xFFFFu) {
        if (cp >= 0xD800u && cp <= 0xDFFFu) cp = 0xFFFDu;
        out.push_back(static_cast<char>(0xE0u | (cp >> 12)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else if (cp <= 0x10FFFFu) {
        out.push_back(static_cast<char>(0xF0u | (cp >> 18)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else {
        utf8_append_codepoint(out, 0xFFFDu);
    }
}

namespace {

void append_escaped_json_string(std::string& out, std::string_view s) {
    out.push_back('"');
    for (const char raw_ch : s) {
        const auto ch = static_cast<unsigned char>(raw_ch);
        switch (ch) {
        case '"':
            out += "\\\"";
            break;
        case '\\':
            out += "\\\\";
            break;
        case '\b':
            out += "\\b";
            break;
        case '\f':
            out += "\\f";
            break;
        case '\n':
            out += "\\n";
            break;
        case '\r':
            out += "\\r";
            break;
        case '\t':
            out += "\\t";
            break;
        default:
            if (ch < 0x20u) {
                char buf[8];
                std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned>(ch));
                out += buf;
            } else {
                out.push_back(static_cast<char>(ch));
            }
            break;
        }
    }
    out.push_back('"');
}

void write_canonical(const JsonValue& v, std::string& out) {
    if (v.is_null()) {
        out += "null";
    } else if (v.is_bool()) {
        out += v.as_bool() ? "true" : "false";
    } else if (v.is_int()) {
        char buf[32];
        const auto res = std::to_chars(buf, buf + sizeof(buf), v.as_int());
        out.append(buf, res.ptr);
    } else if (v.is_string()) {
        append_escaped_json_string(out, v.as_string());
    } else if (v.is_array()) {
        out.push_back('[');
        const auto& arr = v.as_array();
        for (std::size_t i = 0; i < arr.size(); ++i) {
            if (i > 0) out.push_back(',');
            write_canonical(arr[i], out);
        }
        out.push_back(']');
    } else if (v.is_object()) {
        out.push_back('{');
        const auto& obj = v.as_object(); // std::map sorts keys strictly in raw UTF-8 byte order
        bool first = true;
        for (const auto& [k, val] : obj) {
            if (!first) out.push_back(',');
            first = false;
            append_escaped_json_string(out, k);
            out.push_back(':');
            write_canonical(val, out);
        }
        out.push_back('}');
    }
}

class JsonParser {
public:
    JsonParser(std::string_view s, const ParserLimits& limits) : s_(s), limits_(limits) {}

    Result<JsonValue> parse() {
        if (s_.size() > limits_.max_json_bytes) {
            return std::unexpected(Error{FailureKind::ParserBound, "parse_json", "json exceeds max_json_bytes"});
        }
        if (!utf8_is_well_formed(s_)) {
            return std::unexpected(Error{FailureKind::Utf8Invalid, "parse_json", "malformed utf-8 in json"});
        }
        skip_ws();
        auto val = parse_value(0);
        if (!val) return val;
        skip_ws();
        if (pos_ != s_.size()) {
            return std::unexpected(Error{FailureKind::InputValidation, "parse_json", "trailing json characters"});
        }
        return val;
    }

private:
    void skip_ws() noexcept {
        while (pos_ < s_.size()) {
            const char c = s_[pos_];
            if (c == ' ' || c == '\t' || c == '\n' || c == '\r')
                ++pos_;
            else
                break;
        }
    }

    Result<JsonValue> parse_value(std::size_t depth) {
        if (depth > limits_.max_json_depth) {
            return std::unexpected(Error{FailureKind::ParserBound, "parse_json", "json nesting too deep"});
        }
        skip_ws();
        if (pos_ >= s_.size()) {
            return std::unexpected(Error{FailureKind::InputValidation, "parse_json", "unexpected eof"});
        }
        const char c = s_[pos_];
        if (c == '{') return parse_object(depth + 1);
        if (c == '[') return parse_array(depth + 1);
        if (c == '"') {
            auto str = parse_string();
            if (!str) return std::unexpected(str.error());
            return Result<JsonValue>(std::in_place, std::move(*str));
        }
        if (c == 't') {
            if (s_.substr(pos_, 4) == "true") {
                pos_ += 4;
                return Result<JsonValue>(std::in_place, true);
            }
            return std::unexpected(Error{FailureKind::InputValidation, "parse_json", "invalid literal"});
        }
        if (c == 'f') {
            if (s_.substr(pos_, 5) == "false") {
                pos_ += 5;
                return Result<JsonValue>(std::in_place, false);
            }
            return std::unexpected(Error{FailureKind::InputValidation, "parse_json", "invalid literal"});
        }
        if (c == 'n') {
            if (s_.substr(pos_, 4) == "null") {
                pos_ += 4;
                return Result<JsonValue>(std::in_place, nullptr);
            }
            return std::unexpected(Error{FailureKind::InputValidation, "parse_json", "invalid literal"});
        }
        if (c == '-' || (c >= '0' && c <= '9')) {
            return parse_number();
        }
        return std::unexpected(Error{FailureKind::InputValidation, "parse_json", "unexpected token"});
    }

    Result<std::string> parse_string() {
        if (pos_ >= s_.size() || s_[pos_] != '"') {
            return std::unexpected(Error{FailureKind::InputValidation, "parse_json", "expected quote"});
        }
        ++pos_;
        std::string out;
        while (pos_ < s_.size()) {
            const unsigned char c = static_cast<unsigned char>(s_[pos_++]);
            if (c == '"') return out;
            if (c < 0x20u) {
                return std::unexpected(Error{FailureKind::InputValidation, "parse_json", "unescaped control char"});
            }
            if (c == '\\') {
                if (pos_ >= s_.size()) {
                    return std::unexpected(Error{FailureKind::InputValidation, "parse_json", "truncated escape"});
                }
                const char esc = s_[pos_++];
                switch (esc) {
                case '"':
                    out.push_back('"');
                    break;
                case '\\':
                    out.push_back('\\');
                    break;
                case '/':
                    out.push_back('/');
                    break;
                case 'b':
                    out.push_back('\b');
                    break;
                case 'f':
                    out.push_back('\f');
                    break;
                case 'n':
                    out.push_back('\n');
                    break;
                case 'r':
                    out.push_back('\r');
                    break;
                case 't':
                    out.push_back('\t');
                    break;
                case 'u': {
                    if (pos_ + 4 > s_.size()) {
                        return std::unexpected(Error{FailureKind::InputValidation, "parse_json", "short \\u escape"});
                    }
                    std::uint32_t u = 0;
                    auto res = std::from_chars(s_.data() + pos_, s_.data() + pos_ + 4, u, 16);
                    if (res.ec != std::errc{} || res.ptr != s_.data() + pos_ + 4) {
                        return std::unexpected(Error{FailureKind::InputValidation, "parse_json", "bad \\u hex"});
                    }
                    pos_ += 4;
                    if (u >= 0xD800u && u <= 0xDBFFu) {
                        if (pos_ + 6 > s_.size() || s_[pos_] != '\\' || s_[pos_ + 1] != 'u') {
                            return std::unexpected(
                                Error{FailureKind::Utf8Invalid, "parse_json", "unpaired high surrogate"});
                        }
                        std::uint32_t lo = 0;
                        auto res2 = std::from_chars(s_.data() + pos_ + 2, s_.data() + pos_ + 6, lo, 16);
                        if (res2.ec != std::errc{} || res2.ptr != s_.data() + pos_ + 6 || lo < 0xDC00u ||
                            lo > 0xDFFFu) {
                            return std::unexpected(
                                Error{FailureKind::Utf8Invalid, "parse_json", "invalid low surrogate"});
                        }
                        pos_ += 6;
                        const char32_t cp = 0x10000u + (((u - 0xD800u) << 10) | (lo - 0xDC00u));
                        utf8_append_codepoint(out, cp);
                    } else if (u >= 0xDC00u && u <= 0xDFFFu) {
                        return std::unexpected(Error{FailureKind::Utf8Invalid, "parse_json", "lone low surrogate"});
                    } else {
                        utf8_append_codepoint(out, static_cast<char32_t>(u));
                    }
                    break;
                }
                default:
                    return std::unexpected(Error{FailureKind::InputValidation, "parse_json", "bad escape"});
                }
            } else {
                out.push_back(static_cast<char>(c));
            }
        }
        return std::unexpected(Error{FailureKind::InputValidation, "parse_json", "unterminated string"});
    }

    Result<JsonValue> parse_number() {
        const std::size_t start = pos_;
        if (s_[pos_] == '-') ++pos_;
        if (pos_ >= s_.size() || s_[pos_] < '0' || s_[pos_] > '9') {
            return std::unexpected(Error{FailureKind::InputValidation, "parse_json", "invalid number"});
        }
        if (s_[pos_] == '0') {
            ++pos_;
        } else {
            while (pos_ < s_.size() && s_[pos_] >= '0' && s_[pos_] <= '9')
                ++pos_;
        }
        if (pos_ < s_.size() && (s_[pos_] == '.' || s_[pos_] == 'e' || s_[pos_] == 'E')) {
            return std::unexpected(Error{FailureKind::SchemaMismatch, "parse_json",
                                         "floating numbers disallowed in canonical integer json"});
        }
        std::int64_t val = 0;
        const auto res = std::from_chars(s_.data() + start, s_.data() + pos_, val);
        if (res.ec != std::errc{} || res.ptr != s_.data() + pos_) {
            return std::unexpected(Error{FailureKind::Overflow, "parse_json", "integer out of range"});
        }
        return Result<JsonValue>(std::in_place, val);
    }

    Result<JsonValue> parse_array(std::size_t depth) {
        ++pos_; // '['
        JsonValue::Array arr;
        skip_ws();
        if (pos_ < s_.size() && s_[pos_] == ']') {
            ++pos_;
            return Result<JsonValue>(std::in_place, std::move(arr));
        }
        for (;;) {
            auto elem = parse_value(depth);
            if (!elem) return elem;
            arr.push_back(std::move(*elem));
            skip_ws();
            if (pos_ >= s_.size()) {
                return std::unexpected(Error{FailureKind::InputValidation, "parse_json", "unterminated array"});
            }
            if (s_[pos_] == ']') {
                ++pos_;
                return Result<JsonValue>(std::in_place, std::move(arr));
            }
            if (s_[pos_] != ',') {
                return std::unexpected(Error{FailureKind::InputValidation, "parse_json", "expected comma"});
            }
            ++pos_;
        }
    }

    Result<JsonValue> parse_object(std::size_t depth) {
        ++pos_; // '{'
        JsonValue::Object obj;
        skip_ws();
        if (pos_ < s_.size() && s_[pos_] == '}') {
            ++pos_;
            return Result<JsonValue>(std::in_place, std::move(obj));
        }
        for (;;) {
            skip_ws();
            auto key = parse_string();
            if (!key) return std::unexpected(key.error());
            skip_ws();
            if (pos_ >= s_.size() || s_[pos_] != ':') {
                return std::unexpected(Error{FailureKind::InputValidation, "parse_json", "expected colon"});
            }
            ++pos_;
            auto val = parse_value(depth);
            if (!val) return val;
            if (!obj.emplace(std::move(*key), std::move(*val)).second) {
                return std::unexpected(Error{FailureKind::InputValidation, "parse_json", "duplicate object key"});
            }
            skip_ws();
            if (pos_ >= s_.size()) {
                return std::unexpected(Error{FailureKind::InputValidation, "parse_json", "unterminated object"});
            }
            if (s_[pos_] == '}') {
                ++pos_;
                return Result<JsonValue>(std::in_place, std::move(obj));
            }
            if (s_[pos_] != ',') {
                return std::unexpected(Error{FailureKind::InputValidation, "parse_json", "expected comma"});
            }
            ++pos_;
        }
    }

    std::string_view s_;
    ParserLimits limits_;
    std::size_t pos_{0};
};

} // namespace

std::string JsonValue::to_canonical_json() const {
    std::string out;
    out.reserve(64);
    write_canonical(*this, out);
    return out;
}

Result<JsonValue> parse_json(std::string_view input, const ParserLimits& limits) {
    JsonParser p(input, limits);
    return p.parse();
}

Result<TomlTable> parse_toml(std::string_view input, const ParserLimits& limits) {
    if (input.size() > limits.max_toml_bytes) {
        return std::unexpected(Error{FailureKind::ParserBound, "parse_toml", "toml exceeds limit"});
    }
    if (!utf8_is_well_formed(input)) {
        return std::unexpected(Error{FailureKind::Utf8Invalid, "parse_toml", "malformed utf-8 in toml"});
    }
    TomlTable table;
    std::string section;
    std::size_t pos = 0;
    auto trim = [](std::string_view sv) -> std::string_view {
        while (!sv.empty() && (sv.front() == ' ' || sv.front() == '\t' || sv.front() == '\r'))
            sv.remove_prefix(1);
        while (!sv.empty() && (sv.back() == ' ' || sv.back() == '\t' || sv.back() == '\r'))
            sv.remove_suffix(1);
        return sv;
    };
    while (pos < input.size()) {
        std::size_t nl = input.find('\n', pos);
        if (nl == std::string_view::npos) nl = input.size();
        std::string_view line = trim(input.substr(pos, nl - pos));
        pos = (nl < input.size()) ? (nl + 1) : input.size();
        if (line.empty() || line.front() == '#') continue;
        // Strip unquoted trailing comment
        bool in_q = false;
        for (std::size_t i = 0; i < line.size(); ++i) {
            if (line[i] == '"' && (i == 0 || line[i - 1] != '\\')) in_q = !in_q;
            if (!in_q && line[i] == '#') {
                line = trim(line.substr(0, i));
                break;
            }
        }
        if (line.empty()) continue;
        if (line.front() == '[') {
            if (line.back() != ']') {
                return std::unexpected(Error{FailureKind::InputValidation, "parse_toml", "malformed section header"});
            }
            section = std::string(trim(line.substr(1, line.size() - 2)));
            if (section.empty()) {
                return std::unexpected(Error{FailureKind::InputValidation, "parse_toml", "empty section header"});
            }
            continue;
        }
        const std::size_t eq = line.find('=');
        if (eq == std::string_view::npos) {
            return std::unexpected(Error{FailureKind::InputValidation, "parse_toml", "expected '=' in toml"});
        }
        const std::string_view key = trim(line.substr(0, eq));
        const std::string_view val_sv = trim(line.substr(eq + 1));
        if (key.empty() || val_sv.empty()) {
            return std::unexpected(Error{FailureKind::InputValidation, "parse_toml", "empty key or value in toml"});
        }
        const std::string full_key = section.empty() ? std::string(key) : (section + "." + std::string(key));
        if (table.find(full_key) != table.end()) {
            return std::unexpected(
                Error{FailureKind::InputValidation, "parse_toml", "duplicate toml key: " + full_key});
        }
        if (val_sv == "true") {
            table.emplace(full_key, JsonValue(true));
        } else if (val_sv == "false") {
            table.emplace(full_key, JsonValue(false));
        } else if (val_sv.front() == '"' && val_sv.back() == '"' && val_sv.size() >= 2) {
            const std::string_view raw_str = val_sv.substr(1, val_sv.size() - 2);
            std::string decoded;
            decoded.reserve(raw_str.size());
            for (std::size_t i = 0; i < raw_str.size(); ++i) {
                const unsigned char ch = static_cast<unsigned char>(raw_str[i]);
                if (ch < 0x20u && ch != '\t') {
                    return std::unexpected(
                        Error{FailureKind::InputValidation, "parse_toml", "unescaped control char in toml string"});
                }
                if (ch == '\\') {
                    if (i + 1u >= raw_str.size()) {
                        return std::unexpected(
                            Error{FailureKind::InputValidation, "parse_toml", "truncated escape in toml string"});
                    }
                    const char esc = raw_str[++i];
                    switch (esc) {
                    case '"':
                        decoded.push_back('"');
                        break;
                    case '\\':
                        decoded.push_back('\\');
                        break;
                    case 'b':
                        decoded.push_back('\b');
                        break;
                    case 'f':
                        decoded.push_back('\f');
                        break;
                    case 'n':
                        decoded.push_back('\n');
                        break;
                    case 'r':
                        decoded.push_back('\r');
                        break;
                    case 't':
                        decoded.push_back('\t');
                        break;
                    default:
                        return std::unexpected(
                            Error{FailureKind::InputValidation, "parse_toml", "unsupported escape in toml string"});
                    }
                } else {
                    decoded.push_back(static_cast<char>(ch));
                }
            }
            table.emplace(full_key, JsonValue(std::move(decoded)));
        } else {
            std::int64_t iv = 0;
            const auto res = std::from_chars(val_sv.data(), val_sv.data() + val_sv.size(), iv);
            if (res.ec != std::errc{} || res.ptr != val_sv.data() + val_sv.size()) {
                return std::unexpected(Error{FailureKind::InputValidation, "parse_toml", "invalid toml value"});
            }
            table.emplace(full_key, JsonValue(iv));
        }
    }
    return table;
}

JsonValue spec_ambiguity_to_json(const SpecAmbiguity& rec) {
    JsonValue obj = JsonValue::object();
    obj["spec_id"] = rec.spec_id;
    obj["section_anchor"] = rec.section_anchor;
    obj["unresolved_decision"] = rec.unresolved_decision;
    JsonValue candidates = JsonValue::array();
    for (const auto& c : rec.candidate_interpretations) {
        candidates.mutable_array().emplace_back(c);
    }
    obj["candidate_interpretations"] = std::move(candidates);
    JsonValue risks = JsonValue::array();
    for (const auto& r : rec.invariants_at_risk) {
        risks.mutable_array().emplace_back(r);
    }
    obj["invariants_at_risk"] = std::move(risks);
    return obj;
}

} // namespace islwe
