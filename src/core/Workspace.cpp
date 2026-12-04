#include "Workspace.h"

#include <cstdio>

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
bool locate(const std::string& doc, int row, int index, size_t& begin, size_t& end, std::string& error) {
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
    char key[48];
    std::snprintf(key, sizeof key, "<val e=\"Name %02d\" v=\"", index);
    const size_t at = findOnce(doc, key, start, stop, found);
    if (at == std::string::npos) {
        error = found == 0 ? std::string("The file has no name for ") + section + " channel " +
                                 std::to_string(index + 1)
                           : std::string("The file has more than one name for ") + section + " channel " +
                                 std::to_string(index + 1);
        return false;
    }
    begin = at + std::char_traits<char>::length(key);
    end = doc.find('"', begin);
    if (end == std::string::npos || end > stop || doc.find('\n', begin) < end) {
        error = "The channel's name entry is not complete. The file may be damaged";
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
