#include "islwe/core/utf8_json.hpp"

#include <cstddef>
#include <cstdint>
#include <string_view>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    const std::string_view sv(reinterpret_cast<const char*>(data), size);
    islwe::ParserLimits limits{};
    limits.max_json_bytes = 256u * 1024u;
    limits.max_toml_bytes = 256u * 1024u;

    (void)islwe::utf8_is_well_formed(sv);
    auto j = islwe::parse_json(sv, limits);
    if (j) {
        const std::string canon = j->to_canonical_json();
        (void)islwe::parse_json(canon, limits);
    }
    (void)islwe::parse_toml(sv, limits);
    return 0;
}
