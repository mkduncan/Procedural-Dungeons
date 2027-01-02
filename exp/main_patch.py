import os, shutil
shutil.copy(os.environ["RUNNER_TEMP"] + "/exp/stuck_main.cpp", "apps/islwe_worldtool/main.cpp")
