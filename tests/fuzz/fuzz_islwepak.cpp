#include "islwe/tools/tools_common.hpp"

#include <cstddef>
#include <cstdint>
#include <span>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    islwe::ParserLimits limits{};
    limits.max_record_raw_bytes = 4u * 1024u * 1024u;
    limits.max_record_payload_bytes = 4u * 1024u * 1024u;
    limits.max_pak_file_bytes = 4u * 1024u * 1024u;
    limits.max_directory_entries = 4096u;
    (void)islwe::tools::verify_islwepak_bytes(std::span<const std::uint8_t>(data, size), limits);
    return 0;
}
