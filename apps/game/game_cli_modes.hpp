#pragma once

#include "infinite_world.hpp"

#include "islwe/tools/tools_common.hpp"

#include <cstdint>
#include <string>

namespace islwe::game {

int emit_game_cli_error(const std::string& msg);
[[nodiscard]] Blake3Hash hash_chunk_mesh_entry(const runtime::ChunkMeshEntry& mesh);
int run_smoke(std::uint32_t threads);
int run_slice(const tools::CliArgs& args);
int run_hash_geometry(const tools::CliArgs& args);
int run_determinism_check(const tools::CliArgs& args, std::uint32_t threads);
int run_verify_budgets(const tools::CliArgs& args);
int run_inspect_presentation(const tools::CliArgs& args);
int run_replay_file(const tools::CliArgs& args);

} // namespace islwe::game
