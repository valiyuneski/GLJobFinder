#pragma once
#include <string>
#include <vector>
#include "Agent.h"

namespace report {

inline std::string esc(const std::string& s) {
    std::string o;
    for (char c : s) {
        switch (c) {
            case '&': o += "&amp;"; break; case '<': o += "&lt;"; break;
            case '>': o += "&gt;"; break;  case '"': o += "&quot;"; break;
            default: o += c;
        }
    }
    return o;
}

inline std::string build(const std::vector<agent::Job>& jobs, const std::string& plz, int km,
                         const std::vector<std::string>& must = {}) {
    std::string h = R"(<!doctype html><html lang="de"><head><meta charset="utf-8">
<style>
:root{--bg:#0d1020;--card:#151a30;--line:#262d4d;--fg:#e8eaf8;--mut:#8d95bd;--acc:#8b6cff;--ok:#32d296;--warn:#ffb454}
*{box-sizing:border-box}body{margin:0;padding:28px;background:radial-gradient(1200px 600px at 10% -10%,#25205a 0,transparent 60%),var(--bg);
color:var(--fg);font:14px/1.5 "Segoe UI",system-ui,-apple-system,sans-serif}
h1{margin:0 0 4px;font-size:24px;font-weight:650;letter-spacing:.2px}
.sub{color:var(--mut);margin-bottom:22px}
.card{background:rgba(21,26,48,.85);border:1px solid var(--line);border-radius:16px;overflow:hidden;box-shadow:0 20px 50px rgba(0,0,0,.35)}
table{width:100%;border-collapse:collapse}
th{padding:14px 16px;text-align:left;font-size:11px;text-transform:uppercase;letter-spacing:1.2px;color:var(--mut);background:#111530;border-bottom:1px solid var(--line)}
td{padding:14px 16px;border-bottom:1px solid var(--line);vertical-align:top}
tr:last-child td{border-bottom:0}tbody tr{transition:background .15s}tbody tr:hover{background:rgba(139,108,255,.08)}
a{color:#b6a4ff;text-decoration:none;font-weight:500}a:hover{color:#fff;text-decoration:underline}
.co{font-weight:600}.tag{display:inline-block;margin-top:4px;padding:1px 8px;border-radius:99px;font-size:11px;background:#222a4f;color:var(--mut)}
.ok{color:var(--ok)}.no{color:var(--warn)}.empty{padding:48px;text-align:center;color:var(--mut)}
</style></head><body>
<h1>)";
    std::string title;
    for (size_t i = 0; i < must.size(); ++i) { if (i) title += " / "; title += must[i]; }
    h += esc(title.empty() ? "Jobs" : title + " Jobs");
    h += "</h1><div class=\"sub\">";
    h += std::to_string(jobs.size()) + " results &middot; " + esc(plz) + " + " + std::to_string(km) + " km</div><div class=\"card\">";
    if (jobs.empty()) {
        h += "<div class=\"empty\">No results yet.</div>";
    } else {
        h += "<table><thead><tr><th>Company</th><th>Position</th><th>Posted on</th><th>Company site</th></tr></thead><tbody>";
        for (auto& j : jobs) {
            h += "<tr><td class=\"co\">" + esc(j.company) + "</td>";
            h += "<td><a href=\"" + esc(j.url) + "\">" + esc(j.position) + "</a><br><span class=\"tag\">" + esc(j.source) + "</span></td>";
            h += "<td>" + esc(j.posted) + "</td><td>";
            if (!j.companySite.empty())
                h += "<a href=\"" + esc(j.companySite) + "\">" + esc(j.companySite.substr(j.companySite.find("://") == std::string::npos ? 0 : j.companySite.find("://") + 3)) + "</a><br>";
            h += j.verified ? "<span class=\"ok\">&#10003; found on career page</span>" : "<span class=\"no\">not verified</span>";
            h += "</td></tr>";
        }
        h += "</tbody></table>";
    }
    return h + "</div></body></html>";
}

} // namespace report
