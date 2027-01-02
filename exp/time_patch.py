# Lets the walk print where the time of each 6,000 steps went
import sys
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
    "                t_parts[10] += elapsed_since(as_t0);\n"
    "                const std::uint64_t fl_t0 = platform::Platform::monotonic_time_us();\n"
    "                if (!walk->paced()) streamer_ptr->flush_streaming();\n"
    "                t_parts[11] += elapsed_since(fl_t0);\n")
put("            if (walk) walk->end_step(w, *streamer_ptr, st);\n",
    "            if (walk) {\n"
    "                t_parts[0] += f_sim_movement_us; t_parts[1] += f_swt.creatures_us; t_parts[2] += f_swt.audio_us;\n"
    "                t_parts[3] += f_swt.dcal_us; t_parts[4] += f_swt.env_us; t_parts[5] += f_swt.ps_cmd_us;\n"
    "                t_parts[6] += f_swt.update_player_us; t_parts[7] += f_swt.cur_sync_us + f_swt.drain_tiers_us + f_swt.drain_sync_us;\n"
    "                t_parts[8] += f_swt.drain_warm_us; t_parts[9] += f_world_tick_us; t_parts[12] += f_sim_input_us;\n"
    "                if (++t_steps % 6000 == 0) {\n"
    "                    const double per = 1.0 / 6000.0;\n"
    "                    std::printf(\"TIME %lld us a step: movement %.0f creatures %.0f audio %.0f dcal %.0f env %.0f command %.0f update_player %.0f join %.0f warm %.0f tick %.0f walk %.0f flush %.0f input %.0f\n\",\n"
    "                                (long long)t_steps, t_parts[0] * per, t_parts[1] * per, t_parts[2] * per, t_parts[3] * per, t_parts[4] * per, t_parts[5] * per, t_parts[6] * per,\n"
    "                                t_parts[7] * per, t_parts[8] * per, t_parts[9] * per, t_parts[10] * per, t_parts[11] * per, t_parts[12] * per);\n"
    "                    std::printf(\"SIZES chambers %zu conduits %zu nodes %zu edges %zu spans %zu edits %zu surge %zu gas %zu regions %zu lambda %zu fires %zu locks %zu balances? events %zu psi %zu m %zu s %zu g %zu\n\",\n"
    "                                w.Hcal.chambers.size(), w.Hcal.conduits.size(), w.Gamma.nodes.size(), w.Gamma.edges.size(), w.Rho.spans.size(), w.Dcal.sdf_edits.size(), w.Hcal.surge_grids.size(), w.Hcal.gas_grids.size(),\n"
    "                                w.Rcal.regions.size(), w.Lambda.regions.size(), w.Rho.fires.size(), w.H.locks.size(), w.Theta.events.size(), w.Psi.chunks.size(), w.M.chunks.size(), w.S.chunks.size(), w.Gcal.chunk_cache.size());\n"
    "                    std::fflush(stdout);\n"
    "                    for (double& v : t_parts) v = 0.0;\n"
    "                }\n"
    "            }\n"
    "            if (walk) walk->end_step(w, *streamer_ptr, st);\n")
put("    while (!plat.input().quit_requested && !st.pause_menu.quit_requested && g_play_quit_signal == 0 &&\n"
    "           !(walk && walk->done())) {\n",
    "    double t_parts[13] = {};\n    long long t_steps = 0;\n"
    "    while (!plat.input().quit_requested && !st.pause_menu.quit_requested && g_play_quit_signal == 0 &&\n"
    "           !(walk && walk->done())) {\n")
open(p, "w", encoding="utf-8").write(s)
