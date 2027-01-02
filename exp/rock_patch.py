import os, subprocess
subprocess.run(["git", "apply", "--whitespace=nowarn", os.environ["RUNNER_TEMP"] + "/exp/rock.diff"], check=True)
