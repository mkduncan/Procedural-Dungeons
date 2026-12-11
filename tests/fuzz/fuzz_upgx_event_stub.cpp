#include "islwe/world/channels.hpp"
#include "islwe/world/flux_ledger.hpp"

#include <cstddef>
#include <cstdint>
#include <span>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    const std::span<const std::uint8_t> raw_span(data, size);

    if (const auto upgx = islwe::tx::deserialize_upgx_batch(raw_span, 4u * 1024u * 1024u); upgx.has_value()) {
        const auto roundtrip = islwe::tx::serialize_upgx_batch(*upgx);
        if (roundtrip && roundtrip->empty() && !upgx->empty()) {
            return 0;
        }
    }

    if (const auto stubs = islwe::world::deserialize_event_stub_batch(raw_span); stubs.has_value()) {
        const auto roundtrip = islwe::world::serialize_event_stub_batch(*stubs);
        if (roundtrip.empty() && !stubs->empty()) {
            return 0;
        }
    }
    return 0;
}
