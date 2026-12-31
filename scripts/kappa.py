"""Names what differs in the knowledge of two worlds"""
p = "tests/islwe_tests/fights_go_on.cpp"
s = open(p, encoding="utf-8").read()
a = """    const auto& pa = a.w.E.population.inhabitants;
"""
assert s.count(a) == 1
s = s.replace(a, """    const auto all = [](const world::AgentKnowledge& k) {
        std::string t = std::to_string(k.visited_chunks.size()) + " rooms";
        for (const auto& b : k.beliefs) t += ", " + b.claim + " at " + std::to_string(b.last_updated.ticks) + " of " + std::to_string(b.confidence_q16);
        return t;
    };
    for (const auto& [id, known] : a.w.Kappa.agent_knowledge) {
        const auto other = b.w.Kappa.agent_knowledge.find(id);
        const std::string here = all(known), there = other == b.w.Kappa.agent_knowledge.end() ? std::string("nothing") : all(other->second);
        if (here != there) out += " {knows " + here.substr(here.size() > 300u ? here.size() - 300u : 0u) + " / " + there.substr(there.size() > 300u ? there.size() - 300u : 0u) + "}";
    }
""" + a)
open(p, "w", encoding="utf-8").write(s)
