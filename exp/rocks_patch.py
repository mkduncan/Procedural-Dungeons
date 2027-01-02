import os, pathlib
p = pathlib.Path("tests/islwe_tests/worlds_keep_their_generator.cpp"); t = p.read_text(encoding="utf-8")
def rep(a, b):
    global t
    assert t.count(a) == 1, (t.count(a), a)
    t = t.replace(a, b)
rep("""    for (const auto& l : p.lights)
        n.fine(l.lx, l.ly, l.lz, l.radius, l.r, l.g, l.b, l.intensity);
""", "")
MARK = "// --- What follows needs 3.7.0 ---"
rep(MARK, pathlib.Path(os.environ["RUNNER_TEMP"] + "/exp/sixas.txt").read_text(encoding="utf-8") + MARK)
rep("""    old_worlds_keep_their_rock(dir);
}

} // namespace islwe""", """    old_worlds_keep_their_rock(dir);
    worlds_of_3_7_0_keep_their_rock();
}

} // namespace islwe""")
if "#include <array>" not in t:
    t = t.replace("#include <algorithm>\n", "#include <algorithm>\n#include <array>\n", 1)
p.write_text(t, encoding="utf-8")
