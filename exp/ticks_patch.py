import os, shutil
shutil.copy(os.environ["RUNNER_TEMP"] + "/exp/ticks_main.cpp", "apps/islwe_worldtool/main.cpp")
