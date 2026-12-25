#!/usr/bin/env python3
"""Never merged: undo one repair in the working tree, to show that the live-play test then fails."""

import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
MAIN = "apps/islwe_game/main.cpp"
RUNTIME = "libs/L8_runtime/src/infinite_world_"

UNDO = {
    # A chunk joins the world when a worker has finished its plan, not at a fixed world step
    "chunk-schedule": [
        (MAIN, "const auto due = st.chunk_sync_queue.pop_due_sync_chunks(sim_step_index, 1u);",
         "(void)sim_step_index;\n    const auto due = st.chunk_sync_queue.pop_ready_sync_chunks(\n"
         "        1u, [&](ChunkCoord3D c) { return is_chunk_synced(c) || streamer.has_cached_plan(c, true); });", 1),
    ],
    # Only the first world step of a frame lets chunks join
    "once-per-frame": [
        (MAIN, "sim_clock.total_steps(), fixed_dt_s, lp_cut, &swt, true, offscreen ? nullptr : &music_composer);",
         "sim_clock.total_steps(), fixed_dt_s, lp_cut, &swt, live_step_in_frame == 1u,\n"
         "                        offscreen ? nullptr : &music_composer);", 1),
        (MAIN, "sim_clock.total_steps(), fixed_dt_s, lp_cut, &swt, true, &music_composer);",
         "sim_clock.total_steps(), fixed_dt_s, lp_cut, &swt,\n"
         "                                              static_cast<std::int64_t>(sim_clock.total_steps()) % steps_per_frame == 0,\n"
         "                                              &music_composer);", 1),
    ],
    # Creatures see the chunks whose plans are cached, not the chunks of the world
    "cached-plans": [
        (RUNTIME + "entities.cpp", "resident_chunks_snap.reserve(attached_world_->Gcal.chunk_cache.size());",
         "resident_chunks_snap.reserve(plans_.size());", 1),
        (RUNTIME + "entities.cpp", "for (const auto& [rc, ge] : attached_world_->Gcal.chunk_cache) {",
         "for (const auto& [rc, ge] : plans_) {", 1),
    ],
    # Workers and the picture register chunks for spawning
    "spawn-register": [
        (RUNTIME + "planning.cpp", "if (register_pending_spawn && !detail::g_in_async_job_dispatch && !spawned_entity_chunks_.count(key) &&",
         "(void)register_pending_spawn;\n            if (!spawned_entity_chunks_.count(key) &&", 2),
        (RUNTIME + "planning.cpp", "r <= 2LL) {", "(detail::g_in_async_job_dispatch || r <= 2LL)) {", 2),
        (RUNTIME + "scene.cpp", "        std::lock_guard<std::mutex> lk(cache_mtx_);\n        macro_snap = macro_shift_;\n        if (use_static_gpu) {",
         "        std::lock_guard<std::mutex> lk(cache_mtx_);\n        flush_pending_spawns_locked();\n        macro_snap = macro_shift_;\n        if (use_static_gpu) {", 1),
    ],
    # Edits of a neighbour chunk apply when a worker has prepared them; with one worker, at once
    "edit-schedule": [
        (RUNTIME + "meshing.cpp", "if (live_async && deterministic_defer && cc != cur_oc && cheb_dist(cc, cur_oc) == 1) {",
         "if (live_async && deterministic_defer && cc != cur_oc && cheb_dist(cc, cur_oc) == 1 && jobs_.worker_count() > 1u) {", 1),
        (RUNTIME + "meshing.cpp", "due_tick = dit->second;", "due_tick = prebaked_dcal_.count(cc) ? 0u : ~0ull;", 1),
    ],
    # Not from PR #151, found by this test: water that drips into the chamber below is not booked
    "unbooked-drip": [
        ("libs/L5_simulation/src/living_world.cpp", "    commit_or_append_flux(w, receipts, nullptr);\n}\n\ninline void credit_recipe_completion",
         "    receipts.clear();\n}\n\ninline void credit_recipe_completion", 1),
    ],
    # Not from PR #151, found by this test: the map brings creatures into the world, once per picture
    "map-registers": [
        (RUNTIME + "scene.cpp", "ensure_plan_impl(cx, cy, cz, nullptr, false);", "ensure_plan(cx, cy, cz);", 1),
        (MAIN, "    streamer.register_spawn_window();\n", "", 1),
    ],
    "nothing": [],
}

for rel, old, new, count in UNDO[sys.argv[1]]:
    path = ROOT / rel
    text = path.read_text(encoding="utf-8")
    assert text.count(old) == count, (rel, old, text.count(old))
    path.write_text(text.replace(old, new), encoding="utf-8", newline="\n")
