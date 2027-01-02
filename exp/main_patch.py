import os, shutil
shutil.copy(os.environ["RUNNER_TEMP"] + "/exp/bump_main.cpp", "apps/islwe_worldtool/main.cpp")
