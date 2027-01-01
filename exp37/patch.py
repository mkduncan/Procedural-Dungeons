# patch.py: 4.72 draws what is above and below each pillar or heap that is not whole
import pathlib
p = pathlib.Path('tests/islwe_tests/roofs_hold.cpp')
t = p.read_bytes().decode('utf-8')
NL = '"' + chr(92) + 'n"'


def one(a, b):
    global t
    assert t.count(a) == 1, (t.count(a), a[:70])
    t = t.replace(a, b.replace('NL_', NL))


one('#include "infinite_world.hpp"\n', '#include "infinite_world.hpp"\n#include "infinite_world_internal.hpp"\n')
one("""    if (!bare_rock(foot))
        say(""", """    const auto draw = [&] {
        const auto here = [&](const ChunkPlan& q, float y) {
            std::array<std::shared_ptr<const ChunkPlan>, 27> only{};
            only[13] = std::shared_ptr<const ChunkPlan>(std::shared_ptr<void>{}, &q);
            return runtime::detail::ChunkEvalAccelerator::eval_plans_mm_d(r.st->world_key(), q.macro_shift, in_world(c, x, y, z), only, nullptr, {}, false) <= 0.0;
        };
        std::cout << "DOME seed " << s << " " << name_of(c) << " kind " << static_cast<int>(plan.archetype) << " care " << static_cast<int>(plan.roof_care) << " at " << x << "," << z << " r " << plan.roof_care_r
                  << " floor " << fl << " roof " << roof << " hub " << plan.hub_lx << "," << plan.hub_ly << "," << plan.hub_lz << " r " << plan.hub_rx << "," << plan.hub_ry << "," << plan.hub_rz
                  << " up " << plan.portal_up << " down " << plan.portal_down << " foot " << foot << " head " << head << NL_;
        for (const auto& lobe : plan.secondary_lobes)
            std::cout << "  lobe " << lobe.cx << "," << lobe.cy << "," << lobe.cz << " r " << lobe.rx << "," << lobe.ry << "," << lobe.rz << NL_;
        std::string all, own;
        for (float y = fl - 6.0f; y < fl + 36.0f; y += 0.5f) all += bare_rock(y) ? '#' : '.', own += here(plan, y) ? '#' : '.';
        std::cout << "  from 6 m below the floor, by 0.5 m: all " << all << NL_ << "                                    own " << own << NL_;
        for (int i = 0; i < 27; ++i) {
            const ChunkCoord3D o{c.x + i % 3 - 1, c.y + i / 9 - 1, c.z + i / 3 % 3 - 1};
            const auto other = r.st->ensure_plan(o.x, o.y, o.z);
            std::string line;
            for (float y = fl - 6.0f; y < fl + 36.0f; y += 0.5f) line += here(*other, y) ? '#' : '.';
            if (line.find('.') != std::string::npos) std::cout << "     " << name_of(o) << " kind " << static_cast<int>(other->archetype) << " up " << other->portal_up << " down " << other->portal_down << " " << line << NL_;
        }
    };
    if (!bare_rock(foot) || !bare_rock(head)) draw();
    if (!bare_rock(foot))
        say(""")
p.write_bytes(t.encode('utf-8'))
