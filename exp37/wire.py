import io,sys
D=sys.argv[1]
def rd(p): return io.open(p,encoding='utf-8',newline='').read()
def wr(p,s): io.open(p,'w',encoding='utf-8',newline='').write(s)
def sub(p,a,b):
    s=rd(p); assert s.count(a)==1,(p,s.count(a),a); wr(p,s.replace(a,b))
P='tests/islwe_tests/drawn_is_solid.cpp'
wr(P,rd(P)+'\n'+rd(D+'/probe.cpp'))
M='tests/islwe_tests/main.cpp'
sub(M,'        drawn_is_solid(places_first_seed, places_last_seed, true);','        places_probe(places_first_seed, places_last_seed);')
H='tests/islwe_tests/test_harness.hpp'
sub(H,'void drawn_is_solid(','void places_probe(std::uint64_t first, std::uint64_t last);\nvoid drawn_is_solid(')
G='tests/islwe_tests/gate_3_sdf_surfacenets.cpp'
sub(G,'''                                (d <= Tree::kSolidMm) != (t <= Tree::kSolidMm)) {
                                ++wrong;
''','''                                (d <= Tree::kSolidMm) != (t <= Tree::kSolidMm)) {
                                ++wrong;
                                octree_probe(seed, Vec3Mm{cell.x * 512 + 256, cell.y * 512 + 256, cell.z * 512 + 256});
''')
s=rd(G); k='namespace islwe::tests {'+chr(10); assert k in s; wr(G,s.replace(k,k+'void octree_probe(const Seed128& seed, Vec3Mm g);'+chr(10),1))
