#include "Workspace.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <utility>

namespace rme::workspace {

namespace {

// Finds 'needle' exactly once in doc[from, to). Returns its position, or npos (count in 'found').
size_t findOnce(const std::string& doc, const std::string& needle, size_t from, size_t to, int& found) {
    found = 0;
    size_t at = std::string::npos;
    for (size_t p = doc.find(needle, from); p != std::string::npos && p + needle.size() <= to;
         p = doc.find(needle, p + 1)) {
        if (++found == 1) at = p;
    }
    return found == 1 ? at : std::string::npos;
}

// The value of channel 'index' in 'row': [begin, end) of the text between the quotes.
bool locate(const std::string& doc, int row, int index, size_t& begin, size_t& end, std::string& error,
            const char* entry = "Name") {
    const char* section = sectionName(row);
    if (!*section || index < 0) {
        error = "There is no such channel";
        return false;
    }
    const std::string open = std::string("<") + section + ">";
    const std::string close = std::string("</") + section + ">";
    int found = 0;
    const size_t start = findOnce(doc, open, 0, doc.size(), found);
    if (start == std::string::npos) {
        error = found == 0 ? std::string("The file has no ") + section + " section. Is it a TotalMix FX workspace?"
                           : std::string("The file has more than one ") + section +
                                 " section, so the channel cannot be found safely";
        return false;
    }
    const size_t stop = doc.find(close, start);
    if (stop == std::string::npos) {
        error = std::string("The file's ") + section + " section is not complete. The file may be damaged";
        return false;
    }
    char key[64];
    std::snprintf(key, sizeof key, "<val e=\"%s %02d\" v=\"", entry, index);
    const std::string what = std::string(entry) == "Name" ? "name" : "\"" + std::string(entry) + "\" entry";
    const size_t at = findOnce(doc, key, start, stop, found);
    if (at == std::string::npos) {
        error = found == 0 ? "The file has no " + what + " for " + section + " channel " +
                                 std::to_string(index + 1)
                           : "The file has more than one " + what + " for " + section + " channel " +
                                 std::to_string(index + 1);
        return false;
    }
    begin = at + std::char_traits<char>::length(key);
    end = doc.find('"', begin);
    if (end == std::string::npos || end > stop || doc.find('\n', begin) < end) {
        error = "The channel's " + what + " is not complete. The file may be damaged";
        return false;
    }
    return true;
}

std::string unescape(const std::string& s) {
    static const struct { const char* from; char to; } kEntities[] = {
        {"&amp;", '&'}, {"&lt;", '<'}, {"&gt;", '>'}, {"&quot;", '"'}, {"&apos;", '\''}};
    std::string out;
    for (size_t i = 0; i < s.size();) {
        bool done = false;
        if (s[i] == '&')
            for (const auto& e : kEntities)
                if (s.compare(i, std::char_traits<char>::length(e.from), e.from) == 0) {
                    out += e.to;
                    i += std::char_traits<char>::length(e.from);
                    done = true;
                    break;
                }
        if (!done) out += s[i++];
    }
    return out;
}

}  // namespace

const char* sectionName(int row) {
    switch (row) {
        case 0: return "Inputs";
        case 1: return "Playbacks";
        case 2: return "Outputs";
        default: return "";
    }
}

std::string checkName(const std::string& name) {
    if (name.size() > kMaxNameLength)
        return "The name is " + std::to_string(name.size()) + " characters long. TotalMix FX allows at most " +
               std::to_string(kMaxNameLength) + ".";
    for (unsigned char c : name) {
        // TotalMix FX's own files hold plain ASCII names; other characters may not survive.
        if (c < 0x20 || c > 0x7e)
            return "The name has a character TotalMix FX may not keep, such as an accented letter. Use plain "
                   "letters, digits, spaces and punctuation.";
        if (c == '"' || c == '<' || c == '>' || c == '&')
            return "The name has a character TotalMix Access cannot write safely: double quotes, less than, "
                   "greater than or ampersand. Leave it out or use another character.";
    }
    if (!name.empty() && (name.front() == ' ' || name.back() == ' '))
        return "The name starts or ends with a space. Remove the space.";
    return {};
}

bool readChannelName(const std::string& doc, int row, int index, std::string& name, std::string& error) {
    size_t begin = 0, end = 0;
    if (!locate(doc, row, index, begin, end, error)) return false;
    name = unescape(doc.substr(begin, end - begin));
    return true;
}

bool setChannelName(std::string& doc, int row, int index, const std::string& name, std::string& error) {
    const std::string problem = checkName(name);
    if (!problem.empty()) {
        error = problem;
        return false;
    }
    size_t begin = 0, end = 0;
    if (!locate(doc, row, index, begin, end, error)) return false;
    doc.replace(begin, end - begin, name);
    return true;
}

namespace {

constexpr int kOutputBase = 2;  // the file's numbers for outputs start at 2

bool firstValue(const std::string& doc, int output, const char* entry, int& value, std::string& error) {
    size_t begin = 0, end = 0;
    if (!locate(doc, 2, output, begin, end, error, entry)) return false;
    value = static_cast<int>(std::atof(doc.substr(begin, end - begin).c_str()));
    return true;
}

bool setMirrorValue(std::string& doc, int output, int value, std::string& error) {
    size_t begin = 0, end = 0;
    if (!locate(doc, 2, output, begin, end, error, "Mirror To")) return false;
    const size_t comma = doc.find(',', begin);
    doc.replace(begin, (comma < end ? comma : end) - begin, std::to_string(value) + ".00");
    return true;
}

// How many channels a row has.
int channels(const std::string& doc, int row) {
    int n = 0;
    size_t begin = 0, end = 0;
    std::string ignored;
    while (locate(doc, row, n, begin, end, ignored)) ++n;
    return n;
}

// One output's entries in the Mixer section: [begin, end) of the lines of all its sources.
bool mixBlock(const std::string& doc, int output, int sources, size_t& begin, size_t& end, std::string& error) {
    int found = 0;
    const size_t open = findOnce(doc, "<Mixer>", 0, doc.size(), found);
    const size_t close = open == std::string::npos ? open : doc.find("</Mixer>", open);
    if (close == std::string::npos) {
        error = "The file has no complete Mixer section, so the mix cannot be copied";
        return false;
    }
    begin = end = std::string::npos;
    bool master = false;
    for (size_t line = doc.find('\n', open) + 1; line < close;) {
        size_t next = doc.find('\n', line);
        next = next == std::string::npos ? close : next + 1;
        const std::string text = doc.substr(line, next - line);
        int d = -1, s = -1;
        const size_t quote = text.find("e=\"");
        const size_t digit = quote == std::string::npos ? quote : text.find_first_of("0123456789", quote);
        if (digit != std::string::npos) {
            char* after = nullptr;
            d = static_cast<int>(std::strtol(text.c_str() + digit, &after, 10));
            if (*after == ' ') s = static_cast<int>(std::strtol(after, nullptr, 10));
        }
        if (d == output + kOutputBase && s >= 0) {
            if (master && s < sources) {
                error = "The Mixer section is not in the expected order, so the mix cannot be copied safely";
                return false;
            }
            if (s >= sources) {
                if (begin == std::string::npos) begin = line;
                if (!master) end = line;
                master = true;
            } else if (begin == std::string::npos) {
                begin = line;
            }
        } else if (begin != std::string::npos && !master) {
            break;  // the output's lines ended without its own volume
        }
        line = next;
    }
    if (!master) {
        error = "The file has no volume for Outputs channel " + std::to_string(output + 1) +
                ", so the mix cannot be copied safely";
        return false;
    }
    return true;
}

// The entries of a mixBlock: source and kind (an index in kMixKinds) to the text of the values.
constexpr struct { const char* name; const char* none; } kMixKinds[] = {
    {"Slider", "-300.00"}, {"Pan", "0.00"}, {"Group Flags", "0.00"}};
using MixEntries = std::map<std::pair<int, int>, std::string>;

bool parseMix(const std::string& block, int output, MixEntries& entries, std::string& error) {
    for (size_t line = 0; line < block.size();) {
        size_t next = block.find('\n', line);
        next = next == std::string::npos ? block.size() : next + 1;
        const std::string text = block.substr(line, next - line);
        line = next;
        bool known = false;
        for (int k = 0; k < 3 && !known; ++k) {
            char key[48];
            std::snprintf(key, sizeof key, "<val e=\"%s %02d ", kMixKinds[k].name, output + kOutputBase);
            const size_t at = text.find(key);
            if (at == std::string::npos) continue;
            const size_t begin = text.find("v=\"", at);
            const size_t end = begin == std::string::npos ? begin : text.find('"', begin + 3);
            if (end == std::string::npos) break;
            const int source = std::atoi(text.c_str() + at + std::char_traits<char>::length(key));
            known = entries.emplace(std::pair(source, k), text.substr(begin + 3, end - begin - 3)).second;
        }
        if (!known) {
            error = "The Mixer section has an entry TotalMix Access does not know, so the mix cannot be copied safely";
            return false;
        }
    }
    return true;
}

}  // namespace

bool readMirror(const std::string& doc, int output, int& source, std::string& error) {
    int value = 0;
    if (!firstValue(doc, output, "Mirror To", value, error)) return false;
    source = value >= kOutputBase ? value - kOutputBase : -1;
    return true;
}

bool setMirror(std::string& doc, int from, int to, std::string& error) {
    if (from == to) {
        error = "An output cannot follow itself";
        return false;
    }
    int fromStereo = 0, toStereo = 0, source = -1;
    if (!firstValue(doc, from, "Stereo", fromStereo, error) || !firstValue(doc, to, "Stereo", toStereo, error)) return false;
    if (fromStereo != toStereo) {
        error = "One of the outputs is stereo and the other is mono. Make both stereo or both mono in TotalMix FX first";
        return false;
    }
    if (!readMirror(doc, from, source, error)) return false;
    if (source >= 0) {
        error = "The output to follow is a mirror of another output itself. Follow that other output instead";
        return false;
    }
    const int outputs = channels(doc, 2);
    for (int i = 0; i < outputs; ++i) {
        if (!readMirror(doc, i, source, error)) return false;
        if (source == to) {
            error = "Another output is already following the output you want to change. Remove that mirror first";
            return false;
        }
    }
    const int sources = channels(doc, 0) + channels(doc, 1);
    std::string out = doc;
    {  // the mix: a stereo output keeps its mix in the entries of its first channel
        size_t begin = 0, end = 0;
        if (!mixBlock(out, from, sources, begin, end, error)) return false;
        MixEntries followed, target;
        if (!parseMix(out.substr(begin, end - begin), from, followed, error)) return false;
        if (!mixBlock(out, to, sources, begin, end, error)) return false;
        if (!parseMix(out.substr(begin, end - begin), to, target, error)) return false;
        // An entry that is not there means no level, pan in the centre or no flags.
        auto none = [](int kind, size_t count) {
            std::string v;
            for (size_t i = 0; i < count; ++i) v += std::string(kMixKinds[kind].none) + ",";
            return v;
        };
        for (const auto& [key, values] : followed)
            target.emplace(key, none(key.second, static_cast<size_t>(std::count(values.begin(), values.end(), ','))));
        std::string mix;
        for (auto& [key, values] : target) {
            const auto it = followed.find(key);
            const std::string first = it == followed.end() ? kMixKinds[key.second].none : it->second.substr(0, it->second.find(','));
            const size_t comma = values.find(',');
            values = first + (comma == std::string::npos ? std::string() : values.substr(comma));
            // TotalMix FX leaves out pans and flags that are 0 everywhere.
            if (key.second != 0 && values.find_first_of("123456789") == std::string::npos) continue;
            char entry[64];
            std::snprintf(entry, sizeof entry, "\t\t\t<val e=\"%s %02d %02d\" v=\"", kMixKinds[key.second].name,
                          to + kOutputBase, key.first);
            mix += entry + values + "\"/>\n";
        }
        out.replace(begin, end - begin, mix);
    }
    for (int c = 0; c < (toStereo ? 2 : 1); ++c)
        if (!setMirrorValue(out, to + c, from + kOutputBase, error)) return false;
    doc = out;
    return true;
}

bool removeMirror(std::string& doc, int output, std::string& error) {
    int stereo = 0, source = -1;
    if (!readMirror(doc, output, source, error) || !firstValue(doc, output, "Stereo", stereo, error)) return false;
    if (source < 0) {
        error = "That output is not a mirror in this workspace";
        return false;
    }
    std::string out = doc;
    for (int c = 0; c < (stereo ? 2 : 1); ++c)
        if (!setMirrorValue(out, output + c, 0, error)) return false;
    doc = out;
    return true;
}

std::string quickWorkspaceFile(int slot) { return "preset" + std::to_string(slot) + ".tmws"; }

std::vector<std::string> quickWorkspaceNames(const std::string& prefs) {
    std::vector<std::string> out(kMaxQuickWorkspace);
    for (int slot = 1; slot <= kMaxQuickWorkspace; ++slot) {
        const std::string key = "<val e=\"PresetName" + std::to_string(slot) + "\" v=\"";
        const size_t at = prefs.find(key);
        if (at == std::string::npos) continue;
        const size_t begin = at + key.size();
        const size_t end = prefs.find('"', begin);
        if (end == std::string::npos) continue;
        out[slot - 1] = unescape(prefs.substr(begin, end - begin));
    }
    return out;
}

}  // namespace rme::workspace
