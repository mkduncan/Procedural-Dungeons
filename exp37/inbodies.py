import sys, collections, statistics as st
# What runs inside the first "bodies" on its thread, and inside the first gather and walkcounts
d=sys.argv[1]
for s in ('42','777','2026'):
  for g in ('rock','new'):
    sums=collections.defaultdict(list)
    for i in range(1,6):
        L=[l.split() for l in open(f'{d}/{g}-{s}-{i}.log',errors='replace') if l.startswith('CLOCK ')]
        L=[(x[1],tuple(x[2:5]),float(x[5]),float(x[6]),x[8]) for x in L]
        b=min((l for l in L if l[0]=='bodies'),key=lambda l:l[2])
        inside=[l for l in L if l[4]==b[4] and l is not b and l[2]>=b[2] and l[2]+l[3]<=b[2]+b[3]+1e-6]
        acc=collections.Counter(); n=collections.Counter()
        for l in inside: acc[l[0]]+=l[3]; n[l[0]]+=1
        sums['bodies'].append(b[3])
        for k in ('plan','places','roof','dripstones','route'): sums[k].append(acc[k])
        sums['plans'].append(n['plan'])
        t=max((l for l in L if l[0]=='teleport'),key=lambda l:l[3]); wc=min((l for l in L if l[0]=='walkcounts'),key=lambda l:l[2])
        ga=min((l for l in L if l[0]=='gather'),key=lambda l:l[2])
        sums['tp->bodies'].append(b[2]-(t[2]+t[3])); sums['bodies->counts'].append(wc[2]-(b[2]+b[3])); sums['counts'].append(wc[3]); sums['counts->gather'].append(ga[2]-wc[2]-wc[3]); sums['gather'].append(ga[3])
    print(g,s,' '.join('%s %.1f'%(k,st.median(v)) for k,v in sums.items()))
