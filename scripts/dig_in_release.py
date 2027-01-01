#!/usr/bin/env python3
"""Experiment, never merged: somebody digs in a released package and saves with F5. dig_in_release.py <package> <seed> <out>"""
import os, pathlib, signal, subprocess, sys, tempfile, time
sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import verify_packaged_quit_save as qs

KEY_R, KEY_F5 = 19 + 8, 63 + 8


def main() -> int:
    package, seed, out = pathlib.Path(sys.argv[1]).resolve(), sys.argv[2], pathlib.Path(sys.argv[3]).resolve()
    help_text = subprocess.run([str(package / "bin" / "islwe_game"), "--help"], capture_output=True, text=True).stdout
    with tempfile.TemporaryDirectory() as td:
        env = dict(os.environ, XDG_DATA_HOME=td, ISLWE_VK_VALIDATION="0", ISLWE_NO_MESSAGEBOX="1")
        port = qs._pick_free_port()
        cmd = [str(package / "bin" / "islwe_game"), "--world", str(out), "--new", "--seed", seed, "--pitch-deg", "-72",
               "--input-listen", str(port), "--play"]
        for flag in ("--no-messagebox", "--force-fast-start"):
            if flag in help_text:
                cmd.append(flag)
        print(" ".join(cmd), flush=True)
        proc = subprocess.Popen(cmd, cwd=str(package), env=env)
        try:
            qa = qs._QaClient(port, timeout_s=240.0)
            keys = qs._XcbKeySender()

            def say(what: str, **op: object) -> None:
                print(what, qa.send(op), flush=True)

            time.sleep(8.0)
            say("start", op="look", dyaw_mrad=0, dpitch_mrad=0)
            for place in range(4):
                for dig in range(3):
                    keys._tap(KEY_R)
                    time.sleep(2.5)
                say("dug", op="look", dyaw_mrad=400, dpitch_mrad=300)
                keys._tap(KEY_R)
                time.sleep(2.5)
                keys.set_w(True)
                time.sleep(2.0)
                keys.set_w(False)
                time.sleep(1.0)
                say("walked", op="look", dyaw_mrad=700, dpitch_mrad=-300)
            before = out.stat()
            keys._tap(KEY_F5)
            for _ in range(60):
                time.sleep(1.0)
                now = out.stat()
                if (now.st_mtime_ns, now.st_size) != (before.st_mtime_ns, before.st_size):
                    break
            else:
                print("F5 wrote nothing")
                return 1
            time.sleep(4.0)
            print("saved", out.stat().st_size, "bytes, process", proc.poll(), flush=True)
            return 0
        finally:
            proc.send_signal(signal.SIGKILL)
            proc.wait()


if __name__ == "__main__":
    raise SystemExit(main())
