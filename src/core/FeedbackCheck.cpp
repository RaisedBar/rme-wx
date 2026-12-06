#include "FeedbackCheck.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <functional>

#include "Scale.h"

namespace rme::feedback {
namespace {

std::string folded(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    std::string out = s.substr(a, b - a);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

constexpr size_t kLabelLength = 11;  // TotalMix FX shortens submix labels to this

bool up(double db) { return db > scale::kFaderMinDb; }

// The level of 'strip' in 'submix', or minus infinity if not known.
double levelOf(const Levels& levels, const std::string& submix, const std::string& strip) {
    const auto it = levels.find({submix, strip});
    return it == levels.end() ? scale::kFaderMinDb : it->second;
}

// The strip number in "/1/trackname3" or "/1/volume3" after 'prefix', or 0.
int stripNumber(const std::string& address, const std::string& prefix) {
    if (address.rfind(prefix, 0) != 0 || address.size() == prefix.size()) return 0;
    const std::string rest = address.substr(prefix.size());
    if (!std::all_of(rest.begin(), rest.end(), [](char c) { return std::isdigit(static_cast<unsigned char>(c)); }))
        return 0;
    return std::atoi(rest.c_str());
}

}  // namespace

bool sameName(const std::string& submix, const std::string& strip) {
    const std::string a = folded(submix), b = folded(strip);
    if (a.empty() || b.empty()) return false;
    if (a == b) return true;
    return a.size() >= kLabelLength && b.rfind(a, 0) == 0;
}

bool defaultName(const std::string& name) {
    // Letters, one space, a number, and optionally "/" and another number: "AN 3", "MA 37/38".
    const std::string n = folded(name);
    size_t i = 0;
    while (i < n.size() && std::isalpha(static_cast<unsigned char>(n[i]))) ++i;
    if (i == 0 || i >= n.size() || n[i] != ' ') return false;
    auto digits = [&](size_t& at) {
        const size_t from = at;
        while (at < n.size() && std::isdigit(static_cast<unsigned char>(n[at]))) ++at;
        return at > from;
    };
    ++i;
    if (!digits(i)) return false;
    if (i < n.size() && n[i] == '/') {
        ++i;
        if (!digits(i)) return false;
    }
    return i == n.size();
}

std::vector<FxPair> suggestPairs(const std::vector<std::string>& submixes, const std::vector<std::string>& inputs) {
    std::vector<FxPair> out;
    for (const auto& s : submixes) {
        if (defaultName(s)) continue;  // the same on both rows without being an effect
        std::vector<std::string> matches;
        for (const auto& i : inputs)
            if (sameName(s, i) && std::find(matches.begin(), matches.end(), i) == matches.end()) matches.push_back(i);
        if (matches.size() == 1) out.push_back({s, matches.front()});
    }
    return out;
}

void LiveLevels::onReceive(const OscMessage& m) {
    const std::string& a = m.address;
    if (a.rfind("/1/", 0) != 0) return;
    if (a == "/1/labelSubmix") {
        if (m.hasString() && m.text() != submix_) {
            submix_ = m.text();
            changed_ = true;
        }
    } else if (a == "/1/busInput" || a == "/1/busPlayback" || a == "/1/busOutput") {
        if (m.hasNumber() && m.number() > 0.5f) {
            row_ = a == "/1/busInput" ? 0 : a == "/1/busPlayback" ? 1 : 2;
            changed_ = true;
        }
    } else if (const int k = stripNumber(a, "/1/trackname"); k > 0) {
        if (m.hasString()) {
            names_[k] = m.text();
            changed_ = true;
        }
    } else if (const int v = stripNumber(a, "/1/volume"); v > 0) {
        if (m.hasNumber()) {
            db_[v] = scale::faderToDb(m.number());
            changed_ = true;
        }
    }
}

bool LiveLevels::commit(Levels& levels) const {
    if (row_ != 0 || submix_.empty()) return false;
    bool changed = false;
    for (const auto& [k, name] : names_) {
        if (name.empty()) continue;
        const auto it = db_.find(k);
        if (it == db_.end()) continue;
        auto& slot = levels[{submix_, name}];
        if (slot != it->second) {
            slot = it->second;
            changed = true;
        }
    }
    return changed;
}

bool LiveLevels::takeChanged() {
    const bool c = changed_;
    changed_ = false;
    return c;
}

std::vector<Loop> findLoops(const std::vector<FxPair>& pairs, const Levels& levels, size_t maxLength) {
    // Edge i -> j: pair i's return is up in pair j's send. Each cycle is found from its lowest
    // pair, so it is listed once.
    const size_t n = pairs.size();
    std::vector<Loop> out;
    std::vector<size_t> path;
    auto edge = [&](size_t i, size_t j) { return levelOf(levels, pairs[j].send, pairs[i].ret); };
    std::function<void(size_t, size_t)> walk = [&](size_t start, size_t at) {
        for (size_t next = start; next < n; ++next) {
            if (!up(edge(at, next))) continue;
            if (next == start) {
                Loop l;
                l.pairs = path;
                for (size_t i = 0; i < path.size(); ++i) l.db.push_back(edge(path[i], path[(i + 1) % path.size()]));
                out.push_back(l);
                continue;
            }
            if (path.size() >= maxLength || std::find(path.begin(), path.end(), next) != path.end()) continue;
            path.push_back(next);
            walk(start, next);
            path.pop_back();
        }
    };
    for (size_t s = 0; s < n; ++s) {
        path = {s};
        walk(s, s);
    }
    std::stable_sort(out.begin(), out.end(), [](const Loop& a, const Loop& b) { return a.pairs.size() < b.pairs.size(); });
    return out;
}

std::string describe(const Loop& loop, const std::vector<FxPair>& pairs) {
    if (loop.pairs.size() == 1) {
        const FxPair& p = pairs[loop.pairs[0]];
        return "Feedback loop: the " + p.ret + " return is at " + scale::formatDb(loop.db[0]) + " in its own send, the " +
               p.send + " submix.";
    }
    std::string text = "Feedback loop through " + std::to_string(loop.pairs.size()) + " effects: ";
    for (size_t i = 0; i < loop.pairs.size(); ++i) {
        const FxPair& from = pairs[loop.pairs[i]];
        const FxPair& to = pairs[loop.pairs[(i + 1) % loop.pairs.size()]];
        if (i > 0) text += i + 1 == loop.pairs.size() ? ", and " : ", ";
        text += "the " + from.ret + " return is at " + scale::formatDb(loop.db[i]) + " in the " + to.send + " submix";
    }
    return text + ".";
}

std::string loopKey(const Loop& loop, const std::vector<FxPair>& pairs) {
    std::string key;
    for (size_t i : loop.pairs) key += pairs[i].send + "\x1f" + pairs[i].ret + "\x1e";
    return key;
}

std::string report(const std::vector<FxPair>& pairs, const Levels& levels, const std::vector<std::string>& unchecked) {
    const auto loops = findLoops(pairs, levels);
    std::string text;
    if (loops.empty()) {
        text = "No feedback loops found.\n";
    } else {
        text = std::to_string(loops.size()) + (loops.size() == 1 ? " feedback loop" : " feedback loops") + " found:\n";
        for (const auto& l : loops) text += describe(l, pairs) + "\n";
    }
    text += "\nEffect pairs checked, each a send submix and its return on the Inputs row:\n";
    for (const auto& p : pairs) {
        if (std::find(unchecked.begin(), unchecked.end(), p.send) != unchecked.end()) continue;
        text += p.send + " submix, " + p.ret + " return\n";
    }
    if (!unchecked.empty()) {
        text += "\nNot checked, because TotalMix FX has no submix of that name now:\n";
        for (const auto& s : unchecked) text += s + "\n";
    }
    // Every return that is up in any send, so the routing can be seen even without a loop.
    std::string routed;
    for (const auto& r : pairs)
        for (const auto& s : pairs) {
            const double db = levelOf(levels, s.send, r.ret);
            if (up(db)) routed += "The " + r.ret + " return is at " + scale::formatDb(db) + " in the " + s.send + " submix\n";
        }
    text += routed.empty() ? "\nNo return is sent to any of these submixes.\n"
                           : "\nReturns sent to these submixes:\n" + routed;
    return text;
}

std::string summary(const std::vector<FxPair>& pairs, const Levels& levels) {
    const auto loops = findLoops(pairs, levels);
    if (loops.empty()) return "No feedback loops found";
    if (loops.size() == 1) return describe(loops.front(), pairs);
    return std::to_string(loops.size()) + " feedback loops found";
}

}  // namespace rme::feedback
