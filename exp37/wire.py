import io, sys
if sys.argv[1] == '0':  # The world is copied before the rock of its roofs has come down
    p = 'apps/islwe_game/play_core.cpp'
    s = io.open(p, encoding='utf-8', newline='').read()
    a = """    persistence::PlayerStateSnapshot player = build_player_state_snapshot(w, streamer, st);
    return {std::move(player), clone_world_for_async_save(w)};
"""
    assert s.count(a) == 1
    io.open(p, 'w', encoding='utf-8', newline='').write(s.replace(a, """    world::World world = clone_world_for_async_save(w);
    return {build_player_state_snapshot(w, streamer, st), std::move(world)};
"""))
