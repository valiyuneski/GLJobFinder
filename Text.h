#pragma once
#include <algorithm>
#include <cctype>
#include <string>
#include <vector>

namespace txt {

constexpr auto npos = std::string::npos;

inline std::string lower(std::string s) {
    for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
inline std::string trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
    return a == npos ? "" : s.substr(a, b - a + 1);
}
inline void replaceAll(std::string& s, const std::string& from, const std::string& to) {
    for (size_t p = 0; (p = s.find(from, p)) != npos; p += to.size()) s.replace(p, from.size(), to);
}
inline std::vector<std::string> splitList(const std::string& s) {
    std::vector<std::string> out; std::string cur;
    for (char c : s) {
        if (c == ',' || c == ';' || c == '\n') { if (!trim(cur).empty()) out.push_back(trim(cur)); cur.clear(); }
        else cur += c;
    }
    if (!trim(cur).empty()) out.push_back(trim(cur));
    return out;
}
inline std::string join(const std::vector<std::string>& v, const std::string& sep) {
    std::string r;
    for (size_t i = 0; i < v.size(); ++i) { if (i) r += sep; r += v[i]; }
    return r;
}
inline std::string urlEncode(const std::string& s) {
    static const char* hex = "0123456789ABCDEF";
    std::string o;
    for (unsigned char c : s) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') o += static_cast<char>(c);
        else { o += '%'; o += hex[c >> 4]; o += hex[c & 15]; }
    }
    return o;
}
inline std::string urlDecode(const std::string& s) {
    std::string o;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i + 2 < s.size() && std::isxdigit((unsigned char)s[i+1]) && std::isxdigit((unsigned char)s[i+2])) {
            o += static_cast<char>(std::stoi(s.substr(i + 1, 2), nullptr, 16)); i += 2;
        } else if (s[i] == '+') o += ' ';
        else o += s[i];
    }
    return o;
}
inline std::string decodeEntities(std::string s) {
    static const char* map[][2] = {
        {"&nbsp;", " "}, {"&lt;", "<"}, {"&gt;", ">"}, {"&quot;", "\""}, {"&#39;", "'"}, {"&apos;", "'"},
        {"&auml;", "ä"}, {"&ouml;", "ö"}, {"&uuml;", "ü"}, {"&Auml;", "Ä"}, {"&Ouml;", "Ö"},
        {"&Uuml;", "Ü"}, {"&szlig;", "ß"}, {"&#43;", "+"}, {"&amp;", "&"} /* last */ };
    for (auto& m : map) replaceAll(s, m[0], m[1]);
    return s;
}

// Remove <script>/<style> blocks and all tags, decode entities, collapse whitespace.
inline std::string stripTags(const std::string& h) {
    std::string lo = lower(h), out;
    out.reserve(h.size() / 2);
    size_t i = 0;
    while (i < h.size()) {
        if (h[i] == '<') {
            size_t e;
            if (lo.compare(i, 7, "<script") == 0) { e = lo.find("</script>", i); i = e == npos ? h.size() : e + 9; out += ' '; continue; }
            if (lo.compare(i, 6, "<style")  == 0) { e = lo.find("</style>", i);  i = e == npos ? h.size() : e + 8; out += ' '; continue; }
            e = h.find('>', i); i = e == npos ? h.size() : e + 1; out += ' '; continue;
        }
        out += h[i++];
    }
    out = decodeEntities(out);
    std::string r; bool sp = false;
    for (char c : out) {
        if (std::isspace(static_cast<unsigned char>(c))) { sp = true; continue; }
        if (sp && !r.empty()) r += ' ';
        sp = false; r += c;
    }
    return r;
}

// Whole-word match, case-insensitive. "Qt" matches "Qt6" but not "quite";
// "GUI" does not match "guide"; "C++" works because only the neighbours are checked.
inline bool containsWord(const std::string& hayLower, const std::string& needle) {
    std::string n = lower(needle);
    if (n.empty()) return false;
    for (size_t p = 0; (p = hayLower.find(n, p)) != npos; ++p) {
        bool okBefore = p == 0 || !std::isalnum(static_cast<unsigned char>(hayLower[p - 1]));
        size_t e = p + n.size();
        bool okAfter = e >= hayLower.size() || !std::isalpha(static_cast<unsigned char>(hayLower[e]));
        if (okBefore && okAfter) return true;
    }
    return false;
}

// ---------- URLs & links ----------
inline std::string originOf(const std::string& u) {
    size_t p = u.find("://"); if (p == npos) return "";
    size_t e = u.find('/', p + 3);
    return e == npos ? u : u.substr(0, e);
}
inline std::string hostOf(const std::string& u) {
    std::string o = originOf(u); size_t p = o.find("://");
    return p == npos ? "" : lower(o.substr(p + 3));
}
inline std::string resolveUrl(const std::string& base, std::string href) {
    size_t hash = href.find('#'); if (hash != npos) href.erase(hash);
    if (href.empty()) return "";
    if (href.rfind("http", 0) == 0) return href;
    if (href.rfind("//", 0) == 0) return "https:" + href;
    if (href[0] == '/') return originOf(base) + href;
    std::string b = base.substr(0, base.find('?'));
    size_t s = b.rfind('/');
    if (s == npos || s < 8) return originOf(base) + "/" + href;
    return b.substr(0, s + 1) + href;
}

struct Link { std::string url, text; };

inline std::vector<Link> extractLinks(const std::string& html, const std::string& base) {
    std::vector<Link> out;
    std::string lo = lower(html);
    size_t i = 0;
    while ((i = lo.find("<a ", i)) != npos) {
        size_t tagEnd = html.find('>', i);
        if (tagEnd == npos) break;
        std::string tag = html.substr(i, tagEnd - i), href;
        size_t h = lower(tag).find("href=");
        if (h != npos && h + 5 < tag.size() && (tag[h + 5] == '"' || tag[h + 5] == '\'')) {
            char q = tag[h + 5]; size_t e = tag.find(q, h + 6);
            if (e != npos) href = tag.substr(h + 6, e - h - 6);
        }
        size_t close = lo.find("</a>", tagEnd);
        if (close == npos) close = html.size();
        std::string inner = stripTags(html.substr(tagEnd + 1, close - tagEnd - 1));
        i = tagEnd + 1;
        std::string l = lower(href);
        if (!href.empty() && l.rfind("javascript", 0) != 0 && l.rfind("mailto", 0) != 0) {
            std::string u = resolveUrl(base, decodeEntities(href));
            if (!u.empty()) out.push_back({u, inner});
        }
    }
    return out;
}

// All <script type="application/ld+json"> payloads.
inline std::vector<std::string> extractLdJson(const std::string& html) {
    std::vector<std::string> out;
    std::string lo = lower(html);
    size_t i = 0;
    while ((i = lo.find("application/ld+json", i)) != npos) {
        size_t s = html.find('>', i); if (s == npos) break;
        size_t e = lo.find("</script>", s); if (e == npos) break;
        out.push_back(html.substr(s + 1, e - s - 1));
        i = e;
    }
    return out;
}

inline std::string pageTitle(const std::string& html) {
    std::string lo = lower(html);
    size_t a = lo.find("<title"); if (a == npos) return "";
    a = html.find('>', a); size_t b = lo.find("</title>", a);
    if (a == npos || b == npos) return "";
    return trim(decodeEntities(html.substr(a + 1, b - a - 1)));
}

} // namespace txt
