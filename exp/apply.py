import os, subprocess
subprocess.run(["git", "apply", "--exclude=.github/*", os.environ["RUNNER_TEMP"] + "/exp/new8.diff"], check=True)
