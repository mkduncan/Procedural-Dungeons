import os, pathlib, re, shutil
here = pathlib.Path(os.environ["RUNNER_TEMP"]) / "exp"
shutil.copy(here / "sizes_main.cpp", "apps/islwe_worldtool/main.cpp")
h = pathlib.Path("libs/L8_runtime/include/infinite_world.hpp")
h.write_text(re.sub(r"^(\s*)private:", r"\1public:", h.read_text(encoding="utf-8"), flags=re.M), encoding="utf-8")
