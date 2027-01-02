import os, runpy, sys
os.environ["WHICH"] = "steps"
sys.argv = ["red_patch.py"]
runpy.run_path(os.environ["RUNNER_TEMP"] + "/exp/red_patch.py", run_name="__main__")
