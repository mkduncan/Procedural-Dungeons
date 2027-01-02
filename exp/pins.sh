#!/bin/bash
for b in base new; do ./builds/$b/islwe_worldtool pins > out/pins_$b.txt || echo "ENDS WITH $? IN $b"; done
for what in PIN SMALL; do
  for b in base new; do grep "^$what" out/pins_$b.txt > $b.txt || true; done
  cmp base.txt new.txt && echo "SAME $what $(wc -l < base.txt)" || { echo "OTHER $what"; diff base.txt new.txt | head -20; }
done
grep "^SMALL" out/pins_base.txt | head -24
for what in PART LINE; do
  for b in base new; do grep "^$what" out/pins_$b.txt > $b.txt || true; done
  cmp base.txt new.txt && echo "SAME $what $(wc -l < base.txt)" || { echo "OTHER $what"; diff base.txt new.txt | head -60; }
done
