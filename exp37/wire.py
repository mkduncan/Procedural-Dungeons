import io
p='libs/L8_runtime/src/infinite_world_places.cpp'
s=io.open(p,encoding='utf-8',newline='').read()
a='''    const auto touches = [&](const auto& way) { return gap_m(g, way) < 0.0f; };
'''
assert s.count(a)==1
s=s.replace(a,a.replace('return gap_m(g, way) < 0.0f;','return gap_m(g, way) < -1000.0f;'))
io.open(p,'w',encoding='utf-8',newline='').write(s)
