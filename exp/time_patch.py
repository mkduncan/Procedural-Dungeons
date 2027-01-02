# Lets the walk print where the time of each 6,000 steps went
p = "apps/islwe_game/main.cpp"
s = open(p, encoding="utf-8").read()


def put(old, new):
    global s
    assert s.count(old) == 1, (s.count(old), old)
    s = s.replace(old, new, 1)


put("                walk->after_step(w, *streamer_ptr, st, mixer.current_rt60());\n"
    "                if (!walk->paced()) streamer_ptr->flush_streaming();\n",
    "                const std::uint64_t as_t0 = platform::Platform::monotonic_time_us();\n"
    "                walk->after_step(w, *streamer_ptr, st, mixer.current_rt60());\n"
    "                t_add(10, elapsed_since(as_t0));\n"
    "                const std::uint64_t fl_t0 = platform::Platform::monotonic_time_us();\n"
    "                if (!walk->paced()) streamer_ptr->flush_streaming();\n"
    "                t_add(11, elapsed_since(fl_t0));\n")
put("            if (walk) walk->end_step(w, *streamer_ptr, st);\n", r'''            if (walk) {
                t_add(0, f_sim_movement_us);
                t_add(1, f_swt.creatures_us);
                t_add(2, f_swt.audio_us);
                t_add(3, f_swt.dcal_us);
                t_add(4, f_swt.env_us);
                t_add(5, f_swt.ps_cmd_us);
                t_add(6, f_swt.update_player_us);
                t_add(7, f_swt.cur_sync_us + f_swt.drain_tiers_us + f_swt.drain_sync_us);
                t_add(8, f_swt.drain_warm_us);
                t_add(9, f_world_tick_us);
                t_add(12, f_sim_input_us);
                if (++t_steps % 6000 == 0) {
                    static const char* const kNames[13] = {"movement", "creatures", "audio", "dcal", "env",
                                                           "command", "update_player", "join", "warm", "tick",
                                                           "walk", "flush", "input"};
                    std::printf("TIME %lld us a step:", t_steps);
                    for (int i = 0; i < 13; ++i) std::printf(" %s %.0f", kNames[i], t_parts[i] / 6000.0);
                    std::printf("\n");
                    std::printf("SIZES chambers %zu conduits %zu nodes %zu edges %zu spans %zu edits %zu surge %zu "
                                "gas %zu regions %zu lambda %zu fires %zu locks %zu events %zu psi %zu m %zu s %zu g %zu\n",
                                w.Hcal.chambers.size(), w.Hcal.conduits.size(), w.Gamma.nodes.size(),
                                w.Gamma.edges.size(), w.Rho.spans.size(), w.Dcal.sdf_edits.size(),
                                w.Hcal.surge_grids.size(), w.Hcal.gas_grids.size(), w.Rcal.regions.size(),
                                w.Lambda.regions.size(), w.Rho.fires.size(), w.H.locks.size(), w.Theta.events.size(),
                                w.Psi.chunks.size(), w.M.chunks.size(), w.S.chunks.size(), w.Gcal.chunk_cache.size());
                    if (t_steps == 6000 || t_steps == 36000 || t_steps == 72000) {
                        const auto snap = game::clone_world_for_async_save(w);
                        const std::filesystem::path to = "out/world_" + std::to_string(t_steps) + ".islwe";
                        auto sc = persistence::SaveContainer::create_new(to, snap);
                        if (!sc || !sc->save_world_snapshot(snap, true, nullptr)) std::printf("NOT SAVED");
                        const auto h = w.compute_authoritative_hash();
                        std::printf("SAVED %lld %02x%02x%02x%02x%02x%02x%02x%02x ", t_steps, h[0], h[1], h[2], h[3],
                                    h[4], h[5], h[6], h[7]);
                        std::puts("");
                    }
                    std::fflush(stdout);
                    for (double& v : t_parts) v = 0.0;
                }
            }
            if (walk) walk->end_step(w, *streamer_ptr, st);
''')
put("    while (!plat.input().quit_requested && !st.pause_menu.quit_requested && g_play_quit_signal == 0 &&\n"
    "           !(walk && walk->done())) {\n",
    "    double t_parts[13] = {};\n"
    "    long long t_steps = 0;\n"
    "    auto t_add = [&t_parts](int i, std::uint64_t us) { t_parts[i] += static_cast<double>(us); };\n"
    "    while (!plat.input().quit_requested && !st.pause_menu.quit_requested && g_play_quit_signal == 0 &&\n"
    "           !(walk && walk->done())) {\n")
open(p, "w", encoding="utf-8").write(s)
