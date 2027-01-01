
} // namespace
} // namespace islwe::tests

// Experiment, never merged: the hashes of old saves in the program of 3.6.0
namespace islwe::tests {
int g_assertions = 0;
int g_failures = 0;
std::set<std::pair<std::string_view, int>> g_check_sites;
std::set<std::pair<std::string_view, int>> g_gate_check_sites;
} // namespace islwe::tests

int main() {
    islwe::ScopedDeterministicFp fp;
    islwe::tests::old_worlds_keep_their_rock(std::filesystem::temp_directory_path());
    return 0;
}
