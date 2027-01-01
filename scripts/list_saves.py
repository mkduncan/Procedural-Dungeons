"""list_saves.py <test.cpp> <folder>: lets the table of old saves in the test name each save of the folder."""
import pathlib, sys
p = pathlib.Path(sys.argv[1]); s = p.read_text()
files = sorted(f.name for f in pathlib.Path(sys.argv[2]).glob("*.islwe"))
i = s.index("constexpr std::array<OldSave"); j = s.index("}};", i) + 3
rows = "".join('{"%s", "", ""},' % f for f in files)
p.write_text(s[:i] + "constexpr std::array<OldSave, %d> kOldSaves = {{%s}};" % (len(files), rows) + s[j:])
