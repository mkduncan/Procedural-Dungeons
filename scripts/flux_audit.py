# flux_audit.py <ref> <root>: adds an audit of the balances to a copy of three files, in the tree <root>
import os,pathlib,re,subprocess,sys
R=sys.argv[2]; ref=sys.argv[1]
def show(p): return subprocess.run(["git","-C",R,"show",f"{ref}:{p}"],capture_output=True,check=True).stdout.decode("utf-8")
L="libs/L5_simulation/src/living_world.cpp"; H="libs/L5_simulation/src/hydro_gas_fire.cpp"; F="libs/L3_world/src/flux_ledger.cpp"
def once(t,a,b):
    assert t.count(a)==1,(t.count(a),a[:80]); return t.replace(a,b)
f=show(F)
f=once(f,"            if (cur < r.amount) {\n","            if (cur < r.amount) {\n                if (std::getenv(\"ISLWE_FLUX_AUDIT\") != nullptr) {\n                    std::fprintf(stderr, \"FLUX-REFUSED n=%zu index=%zu qty=%u sub=%u from=%016llx:%016llx to=%016llx:%016llx amount=%lld have=%lld before=%lld\\n\", receipts.size(), static_cast<std::size_t>(&r - receipts.data()), static_cast<unsigned>(r.quantity), static_cast<unsigned>(r.subtype_id), static_cast<unsigned long long>(r.from_owner.hi), static_cast<unsigned long long>(r.from_owner.lo), static_cast<unsigned long long>(r.to_owner.hi), static_cast<unsigned long long>(r.to_owner.lo), static_cast<long long>(r.amount), static_cast<long long>(cur), static_cast<long long>(balance(r.from_owner, r.quantity, r.subtype_id)));\n                }\n")
f="#include <cstdio>\n#include <cstdlib>\n"+f
h=show(H)
h=once(h,"StableId hydro_chamber_flux_owner(const world::World& w, std::uint32_t ci) noexcept {\n",'''void flux_audit(world::World& w, const std::vector<tx::FluxReceipt>* pending, const char* where) {
    static const bool on = std::getenv("ISLWE_FLUX_AUDIT") != nullptr;
    if (!on) return;
    using Key = std::array<std::uint64_t, 4>;
    static std::map<Key, std::int64_t> last;
    static std::map<Key, std::int64_t> peak;
    static int lines = 0;
    static int heat_lines = 0;
    std::map<Key, std::int64_t> net;
    auto key = [](StableId o, tx::ConservedQuantity q, std::uint32_t s) {
        return Key{o.hi, o.lo, static_cast<std::uint64_t>(q), s};
    };
    if (pending != nullptr) {
        for (const auto& r : *pending) {
            if (!r.from_owner.is_null()) net[key(r.from_owner, r.quantity, r.subtype_id)] -= r.amount;
            if (!r.to_owner.is_null()) net[key(r.to_owner, r.quantity, r.subtype_id)] += r.amount;
        }
    }
    auto check = [&](const char* what, std::uint32_t ci, ChunkCoord3D cc, StableId o, tx::ConservedQuantity q,
                     std::uint32_t s, std::int64_t real) {
        if (o.is_null()) return;
        const Key k = key(o, q, s);
        const auto nit = net.find(k);
        if (!w.flux_gate.has_balance(o, q, s) && nit == net.end()) return;
        const std::int64_t booked = w.flux_gate.balance(o, q, s) + (nit != net.end() ? nit->second : 0LL);
        const std::int64_t drift = booked - real;
        auto [it, fresh] = last.try_emplace(k, 0LL);
        (void)fresh;
        if (it->second == drift) return;
        const std::int64_t was = it->second;
        it->second = drift;
        const bool heat = (q == tx::ConservedQuantity::EnergyMilliJ);
        const std::int64_t size = drift < 0 ? -drift : drift;
        auto& top = peak[k];
        if (heat && size <= top * 4) return;
        top = std::max(top, size);
        int& n = heat ? heat_lines : lines;
        if (++n > (heat ? 60 : 300)) return;
        std::fprintf(stderr,
                     "FLUX-AUDIT tick=%lld after=%s %s ci=%u chunk=(%lld,%lld,%lld) id=%016llx sub=%u booked=%lld real=%lld "
                     "drift=%lld was=%lld\\n",
                     static_cast<long long>(w.Omega.now.ticks), where, what, ci, static_cast<long long>(cc.x),
                     static_cast<long long>(cc.y), static_cast<long long>(cc.z), static_cast<unsigned long long>(o.hi), s,
                     static_cast<long long>(booked), static_cast<long long>(real), static_cast<long long>(drift),
                     static_cast<long long>(was));
    };
    for (std::uint32_t ci = 0u; ci < static_cast<std::uint32_t>(w.Hcal.chambers.size()); ++ci) {
        const auto& ch = w.Hcal.chambers[ci];
        const StableId o = hydro_chamber_flux_owner(w, ci);
        check("water", ci, ch.chunk, o, tx::ConservedQuantity::WaterMilliliters, 0u, ch.water_mL);
        check("ice", ci, ch.chunk, o, tx::ConservedQuantity::MassMg, kMassSubtypeGlacialIce, ch.ice_mass_mg);
        check("dissolved", ci, ch.chunk, o, tx::ConservedQuantity::MassMg, kMassSubtypeDissolvedAmd, ch.dissolved_mass_mg);
        for (std::size_t s = 0; s < 8u; ++s)
            check("gas", ci, ch.chunk, o, tx::ConservedQuantity::GasMicromoles, static_cast<std::uint32_t>(s), total_ch_sp(ch, s));
        if (find_active_gas_grid_for_chamber(w, ci) == nullptr)
            check("heat", ci, ch.chunk, o, tx::ConservedQuantity::EnergyMilliJ, kEnergySubtypeThermal, chamber_gas_energy_mJ_exact(ch));
        check("wall", ci, ch.chunk, chamber_wall_flux_owner(w, ci), tx::ConservedQuantity::EnergyMilliJ, kEnergySubtypeThermal, chamber_wall_energy_mJ_exact(ch));
    }
    for (const auto& [cc, g] : w.Hcal.gas_grids) {
        const StableId o = gas_grid_flux_owner(cc);
        for (std::size_t s = 0; s < 8u; ++s)
            check("grid-gas", g.parent_chamber_idx, cc, o, tx::ConservedQuantity::GasMicromoles, static_cast<std::uint32_t>(s), total_gg_sp(g, s));
        check("grid-heat", g.parent_chamber_idx, cc, o, tx::ConservedQuantity::EnergyMilliJ, kEnergySubtypeThermal, sum_grid_thermal_mJ(g));
    }
    for (const auto& [cc, g] : w.Hcal.surge_grids) {
        std::int64_t sum = 0LL;
        for (std::int64_t v : g.water_mL) sum += v;
        check("flood", g.target_sump_node, cc, surge_grid_flux_owner(cc), tx::ConservedQuantity::WaterMilliliters, 0u, sum);
    }
    check("vapour", 0u, ChunkCoord3D{}, StableId{0x4843414Cull, 0x5641504Full}, tx::ConservedQuantity::WaterMilliliters, 0u, w.Hcal.conserved_vapor_sink_mL);
}

StableId hydro_chamber_flux_owner(const world::World& w, std::uint32_t ci) noexcept {
''')
h="#include <cstdio>\n#include <cstdlib>\n#include <map>\n"+h
l=show(L)
i=l.index("void step_world_tick(world::World& w, std::int64_t dt_ticks"); j=l.index("void apply_recorded_command(world::World& w, const RecordedCommand& cmd) {")
s=l[i:j]
A=lambda p,n:f"    flux_audit(w, {p}, \"{n}\");\n"
for n in (0,1,2,3): s=once(s,f"    record_stage({n}u, st_t0, st_t1);\n",f"    record_stage({n}u, st_t0, st_t1);\n"+A("nullptr",f"stage{n+1}"))
s=once(s,"    const world::WorldSnapshotHeader snap = w.snapshot_header();\n","    const world::WorldSnapshotHeader snap = w.snapshot_header();\n"+A("nullptr","before-step"))
for m in re.findall(r"(?<=\n)(    (?:\(void\))?(step_[a-z_]+)\(w, step_i32[^\n]*&tick_flux\);\n)",s): s=once(s,m[0],m[0]+A("&tick_flux",m[1]))
s=once(s,"    if (!tick_flux.empty()) {\n",A("&tick_flux","gate")+"    if (!tick_flux.empty()) {\n")
s=once(s,"    w.Omega.now = next_now;\n",A("nullptr","booked")+"    w.Omega.now = next_now;\n")
l=l[:i]+s+l[j:]
l,n=re.subn(r"(\n( +)apply_recorded_command\(w, (cmd|replay_log_\[replay_cursor_\+\+\])\);\n)",lambda m:m[1]+(m[2]+"flux_audit(w, nullptr, cmd.command_type.c_str());\n" if m[3]=="cmd" else m[2]+"flux_audit(w, nullptr, \"replayed\");\n"),l); assert n==3,n
k=l.index("namespace islwe::simulation {\n")+len("namespace islwe::simulation {\n")
l=l[:k]+"\nvoid flux_audit(world::World& w, const std::vector<tx::FluxReceipt>* pending, const char* where);\n"+l[k:]
for p,t in ((L,l),(H,h),(F,f)):
    (pathlib.Path(R)/p).write_text(t,encoding="utf-8",newline="\n")
print(s.count("flux_audit("))
