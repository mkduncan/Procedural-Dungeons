// Experiment, never merged: the longest time that the gate takes for the receipts of one step, in half an hour of steps
#include "islwe/world/flux_ledger.hpp"
#include <chrono>
#include <cstdio>
#include <vector>
int main() {
    using namespace islwe;
    tx::ConservationGate gate;
    std::vector<tx::FluxReceipt> step(360);
    double longest = 0.0, all = 0.0;
    int at = 0;
    std::uint64_t id = 0;
    for (int i = 0; i < 20 * 60 * 30; ++i) {
        for (std::size_t k = 0; k < step.size(); ++k)
            step[k] = {StableId{++id * 0x9E3779B97F4A7C15ull, id}, StableId{1u, 1u}, StableId{}, StableId{2u, k + 1u}, i * 6'000LL, tx::ConservedQuantity::GasMicromoles, 0u, 1LL};
        const auto a = std::chrono::steady_clock::now();
        if (!gate.commit_batch(step, gate.revision())) return 1;
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - a).count();
        all += ms;
        if (ms > longest) longest = ms, at = i;
    }
    std::printf("GATE 36000 steps of 360 receipts: longest %.2f ms at step %d, mean %.3f ms, knows %zu receipts\n", longest, at, all / 36000, gate.committed_receipts().size());
}
