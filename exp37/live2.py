import sys, pathlib
p = pathlib.Path(sys.argv[1])/'apps/islwe_game/main.cpp'
t = p.read_bytes().decode('utf-8'); nl = '\r\n' if '\r\n' in t else '\n'; t = t.replace('\r\n', '\n')
def sub(a, b):
    global t
    assert t.count(a) == 1, (t.count(a), a)
    t = t.replace(a, b)
sub("""        // The nearest creature; on the way out only one within reach, and only at every other decision
""", """        // The nearest creature; on the way out only one within reach, only at every other decision, and none while the
        // player gets no further
""")
sub("        if (hunting || decision % 2 == 0) {\n", "        if (hunting || (decision % 2 == 0 && without_progress < kFightLeaveBeDecisions)) {\n")
sub("constexpr std::int64_t kFightDigs = 2;\n", "constexpr std::int64_t kFightLeaveBeDecisions = 6; // Without progress; then it turns to no creature\nconstexpr std::int64_t kFightDigs = 2;\n")
p.write_bytes(t.replace('\n', nl).encode('utf-8'))
