#pragma once

#include "islwe/core/types.hpp"

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace islwe {

struct ParserLimits {
    std::size_t max_record_raw_bytes{67'108'864u};     // 64 MiB (§16.2)
    std::size_t max_record_payload_bytes{71'303'168u}; // 68 MiB stored record payload cap
    std::uint32_t max_decompression_ratio{64u};
    std::uint32_t max_directory_entries{262'144u};
    std::size_t max_json_depth{64u};
    std::size_t max_json_bytes{16'777'216u};
    std::size_t max_toml_bytes{4'194'304u};
    std::uint64_t max_file_bytes{16ull << 30};    // 16 GiB world container cap (§16.1)
    std::size_t max_tx_raw_bytes{256u << 20};     // 256 MiB transaction cap (§16.1)
    std::size_t max_pak_file_bytes{268'435'456u}; // 256 MiB .islwepak archive cap
};

// Strict RFC 3629 UTF-8 validation (§3.6.2)
[[nodiscard]] bool utf8_is_well_formed(std::string_view s) noexcept;
[[nodiscard]] bool utf8_decode_next(std::string_view s, std::size_t& index, char32_t& cp_out) noexcept;
void utf8_append_codepoint(std::string& out, char32_t cp);

// Canonical JSON (§3.6.2) - object keys strictly sorted by raw UTF-8 byte lexicographic order
struct JsonValue {
    using Object = std::map<std::string, JsonValue, std::less<>>;
    using Array = std::vector<JsonValue>;
    using Storage = std::variant<std::nullptr_t, bool, std::int64_t, std::string, Array, Object>;

    Storage value{nullptr};

    JsonValue() = default;
    JsonValue(std::nullptr_t) : value(nullptr) {}
    JsonValue(bool b) : value(b) {}
    JsonValue(std::int64_t i) : value(i) {}
    JsonValue(int i) : value(static_cast<std::int64_t>(i)) {}
    JsonValue(std::uint64_t u) : value(static_cast<std::int64_t>(u)) {}
    JsonValue(std::uint32_t u) : value(static_cast<std::int64_t>(u)) {}
    JsonValue(std::string s) : value(std::move(s)) {}
    JsonValue(std::string_view s) : value(std::string(s)) {}
    JsonValue(const char* s) : value(std::string(s ? s : "")) {}
    JsonValue(Array a) : value(std::move(a)) {}
    JsonValue(Object o) : value(std::move(o)) {}

    [[nodiscard]] static JsonValue object() { return JsonValue(Object{}); }
    [[nodiscard]] static JsonValue array() { return JsonValue(Array{}); }

    [[nodiscard]] bool is_null() const noexcept { return std::holds_alternative<std::nullptr_t>(value); }
    [[nodiscard]] bool is_bool() const noexcept { return std::holds_alternative<bool>(value); }
    [[nodiscard]] bool is_int() const noexcept { return std::holds_alternative<std::int64_t>(value); }
    [[nodiscard]] bool is_string() const noexcept { return std::holds_alternative<std::string>(value); }
    [[nodiscard]] bool is_array() const noexcept { return std::holds_alternative<Array>(value); }
    [[nodiscard]] bool is_object() const noexcept { return std::holds_alternative<Object>(value); }

    [[nodiscard]] bool as_bool(bool def = false) const noexcept { return is_bool() ? std::get<bool>(value) : def; }
    [[nodiscard]] std::int64_t as_int(std::int64_t def = 0) const noexcept {
        return is_int() ? std::get<std::int64_t>(value) : def;
    }
    [[nodiscard]] const std::string& as_string() const {
        static const std::string kEmpty;
        return is_string() ? std::get<std::string>(value) : kEmpty;
    }
    [[nodiscard]] const Array& as_array() const {
        static const Array kEmpty;
        return is_array() ? std::get<Array>(value) : kEmpty;
    }
    [[nodiscard]] const Object& as_object() const {
        static const Object kEmpty;
        return is_object() ? std::get<Object>(value) : kEmpty;
    }

    Object& mutable_object() {
        if (!is_object()) value = Object{};
        return std::get<Object>(value);
    }
    Array& mutable_array() {
        if (!is_array()) value = Array{};
        return std::get<Array>(value);
    }

    JsonValue& operator[](const std::string& key) { return mutable_object()[key]; }

    [[nodiscard]] std::string to_canonical_json() const;
};

[[nodiscard]] Result<JsonValue> parse_json(std::string_view input, const ParserLimits& limits = {});

// Minimal deterministic TOML subset parser (tables, strings, integers, booleans)
using TomlTable = std::map<std::string, JsonValue, std::less<>>;
[[nodiscard]] Result<TomlTable> parse_toml(std::string_view input, const ParserLimits& limits = {});

[[nodiscard]] JsonValue spec_ambiguity_to_json(const SpecAmbiguity& rec);

} // namespace islwe
