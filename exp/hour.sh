#!/bin/bash
# An hour's walk: whether the body hangs, whether the eye is in the rock, and how much longer a step takes at the end
S=$1
./builds/all/islwe_game --play --seed "$S" --quality low --walk 3600 --walk-paced 0 --walk-fault none --walk-out out/walk > out/log.txt 2>&1 || true
rm -f out/walk/*.bmp
grep -E '^walk: ' out/log.txt | grep -E 'hang|held|eye in|get out|states|through|pace' | head -120 || true
python3 - <<'P'
import json
w = json.load(open('out/walk/walk.json'))
print(json.dumps(w['way'])[:3000]); print(w['pace']['step_us']); print(w['pace']['check_us'])
for k, v in w.items():
    t = json.dumps(v)
    print('KEY', k, t[:700])
P
python3 exp/walk_report.py body out/walk/walk.json || echo BODY FAILED
python3 exp/walk_report.py steady out/walk/walk.json || echo STEADY FAILED
