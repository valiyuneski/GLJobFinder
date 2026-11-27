#pragma once
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <future>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <thread>
#include <vector>
#include <nlohmann/json.hpp>
#include "Config.h"
#include "Http.h"
#include "Text.h"

namespace agent {

using json = nlohmann::json;
using namespace txt;
using config::Settings;
using config::Site;

struct Job {
    std::string company, position, posted, url, source;
    std::string companySite;   // career page where the job was found (or company home page)
    bool verified = false;     // job text found on the company's own career pages
};

struct CompanyInfo {
    std::string site;                                                 // company origin
    std::vector<std::pair<std::string, std::string>> pages;           // career page url -> lowercase text
};

class Agent {
public:
    using Log      = std::function<void(const std::string&)>;
    using Progress = std::function<void(int, int)>;
    using OnJob    = std::function<void(const Job&)>;

    // site/query combinations run at once, and postings checked at once per
    // combination. Both feed through http::Slot, which caps the real load.
    static int siteWorkers() {
        unsigned h = std::thread::hardware_concurrency();
        return int(std::max(4u, std::min(h ? h : 4u, 8u)));
    }
    static constexpr int kPostingThreads = 4;

    void run(const Settings& st, std::atomic<bool>& cancel, Log log, Progress progress, OnJob onJob) {
        s_ = st; cancel_ = &cancel; log_ = log; onJob_ = onJob;
        sh_ = std::make_shared<Shared>();
        std::vector<std::string> queries;
        if (s_.matchAll) queries.push_back(join(s_.must, " "));
        else queries = s_.must;

        struct Task { const Site* site; std::string q; };
        std::vector<Task> tasks;
        for (auto& site : s_.sites) if (site.enabled) for (auto& q : queries) tasks.push_back({&site, q});
        const int total = int(tasks.size());
        std::atomic<int> done{0};

        log_("[" + std::to_string(total) + " site/query searches on " + std::to_string(siteWorkers()) + " threads]");

        parallel(siteWorkers(), tasks.size(), [&](size_t i) {
            if (cancel) return;
            searchTask(*tasks[i].site, tasks[i].q);
            progress(done.fetch_add(1) + 1, total);
        });
        log_(cancel ? "Stopped." : "Done.");
    }

private:
    struct Shared {
        std::mutex logMx;        // one log line at a time
        std::mutex jobsMx;       // seen jobs + onJob
        std::set<std::string> seen;
        std::mutex companyMx;    // company cache, one lookup per company
        std::map<std::string, std::shared_future<CompanyInfo>> companies;
    };

    Settings s_;
    std::atomic<bool>* cancel_ = nullptr;
    Log log_;
    OnJob onJob_;
    std::shared_ptr<Shared> sh_ = std::make_shared<Shared>();

    // Run f(0..count-1) on n threads.
    template <class F>
    static void parallel(int n, size_t count, F f) {
        if (count == 0) return;
        n = int(std::min<size_t>(size_t(std::max(1, n)), count));
        if (n <= 1) { for (size_t i = 0; i < count; ++i) f(i); return; }
        std::atomic<size_t> next{0};
        std::vector<std::thread> ts;
        ts.reserve(size_t(n));
        for (int t = 0; t < n; ++t)
            ts.emplace_back([&] { for (size_t i; (i = next.fetch_add(1)) < count;) f(i); });
        for (auto& t : ts) t.join();
    }

    static std::string fetch(const std::string& url, std::string* finalUrl = nullptr) {
        return http::fetch(url, finalUrl);
    }

    void say(const std::string& m) {
        if (!log_) return;
        std::lock_guard<std::mutex> g(sh_->logMx);
        log_(m);
    }

    static void pause(int ms = 400) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

    // Spread parallel requests slightly so one site sees a steady stream.
    static void jitter() {
        static std::atomic<unsigned> seed{1};
        const unsigned ms = 40 + (seed.fetch_add(1) * 61u) % 120u;
        pause(int(ms));
    }

    // One result page after the other for a single site/query, then every
    // posting it yielded is checked in parallel.
    void searchTask(const Site& site, const std::string& q) {
        std::vector<Link> cands;
        std::set<std::string> urls;
        int listed = 0;
        for (int page = 0;; ++page) {
            if (*cancel_) return;
            if (page && site.pageStep <= 0) break;
            if (page >= 10 || cands.size() >= size_t(s_.maxPerQuery) || listed >= s_.maxPerQuery) break;
            std::string url = fill(site.urlTemplate, q);
            replaceAll(url, "{start}", std::to_string(page * site.pageStep));
            if (page == 0) say("[" + site.name + "] searching: " + q);
            else say("[" + site.name + "] result page " + std::to_string(page + 1) + ": " + q);
            std::string html = fetch(url);
            if (html.empty()) {
                if (page == 0) say("[" + site.name + "] no response (blocked or URL scheme changed): " + q);
                break;
            }
            if (site.listingOnly) {
                const int found = scanListingPage(site, url, html);
                listed += found;
                if (!found) break;  // page added nothing new
                continue;
            }
            const size_t before = cands.size();
            for (auto& c : candidatesFor(site, url, html, urls)) cands.push_back(c);
            if (cands.size() == before) break;  // page added nothing new
            if (site.pageStep <= 0) break;
        }
        if (site.listingOnly) return;
        if (cands.size() > size_t(s_.maxPerQuery)) cands.resize(size_t(s_.maxPerQuery));
        scanPostings(site, cands);
    }

    std::string fill(std::string t, const std::string& q) const {
        std::string slug = lower(q); replaceAll(slug, " ", "-");
        replaceAll(t, "{qslug}", urlEncode(slug));
        replaceAll(t, "{q}", urlEncode(q));
        replaceAll(t, "{plz}", s_.plz);
        replaceAll(t, "{km}", std::to_string(s_.km));
        replaceAll(t, "{mi}", std::to_string(int(s_.km * 0.621 + 0.5)));
        return t;
    }

    // Every job link on a page, cleaned of tracking noise and dead links.
    static std::vector<Link> jobLinks(const std::string& page, const std::string& base, const Site& site) {
        std::vector<Link> out;
        for (auto& l : extractLinks(page, base)) {
            Link s = l;
            if (site.host == "linkedin.com") s.url = s.url.substr(0, s.url.find('?'));
            if (s.url == base || !isJobLink(s, site)) continue;
            out.push_back(s);
        }
        return out;
    }

    static bool isJobLink(const Link& l, const Site& site) {
        std::string u = lower(l.url);
        if (hostOf(u).find(site.host) == npos || l.text.size() < 6) return false;
        for (auto* bad : {"login", "signup", "register", "/jobs/search", "impressum", "datenschutz", "/company/", "salary"})
            if (u.find(bad) != npos) return false;
        for (auto* good : {"/jobs/view", "/job/", "/jobs/", "stellenangebot", "stellenanzeige", "jobdetail", "/stelle", "/j/", "jobid", "/job-", "/jobs-"})
            if (u.find(good) != npos) return true;
        return false;
    }

    // Job links on one search-result page (deduplicated via `urls`).
    std::vector<Link> candidatesFor(const Site& site, const std::string& base, const std::string& html,
                                    std::set<std::string>& urls) const {
        std::vector<Link> out;
        for (auto& l : extractLinks(html, base)) {
            Link c = l;
            if (site.host == "linkedin.com") c.url = c.url.substr(0, c.url.find('?'));
            if (c.url == base || !isJobLink(c, site) || !urls.insert(c.url).second) continue;
            out.push_back(c);
            if (int(out.size()) >= s_.maxPerQuery) break;
        }
        return out;
    }

    // Text inside the element whose class attribute contains `cls` as a whole
    // name (so "jw-hits-date" does not match "jw-hits-date-source-container").
    static std::string classText(const std::string& html, const std::string& cls) {
        for (size_t p = html.find(cls); p != npos; p = html.find(cls, p + 1)) {
            const size_t after = p + cls.size();
            if (after < html.size() &&
                (std::isalnum(static_cast<unsigned char>(html[after])) || html[after] == '-' || html[after] == '_'))
                continue;
            const size_t s = html.find('>', p);
            if (s == npos) return "";
            const size_t e = html.find('<', s);
            return e == npos ? "" : html.substr(s + 1, e - s - 1);
        }
        return "";
    }

    // Boards whose posting pages are CAPTCHA-protected (Jobworld) still list
    // title, company and date on the result page, so the cards are turned into
    // jobs directly instead of opening each posting.
    int scanListingPage(const Site& site, const std::string& base, const std::string& html) {
        int cards = 0;
        const std::string lo = lower(html);
        size_t pos = 0;
        while ((pos = lo.find("jw-list-hits-item", pos)) != npos) {
            const size_t start = html.rfind('<', pos);
            if (start == npos) break;
            // A card ends where the next one starts; it contains nested <li>s
            // (the tag chips), so </li> is not a usable boundary.
            size_t end = npos;
            if (const size_t next = lo.find("jw-list-hits-item", pos + 1); next != npos) end = html.rfind('<', next);
            if (end == npos) end = lo.find("</ul>", pos);
            if (end == npos) end = html.size();
            const std::string item = html.substr(start, end - start);
            pos = end;

            Job job;
            job.source   = site.name;
            job.position = trim(decodeEntities(classText(item, "jw-hits-item-headline")));
            job.company  = trim(decodeEntities(classText(item, "jw-hits-company")));
            job.posted   = trim(decodeEntities(classText(item, "jw-hits-date")));
            for (auto& l : extractLinks(item, base))
                if (l.url.find("j.go") != npos) { job.url = l.url; break; }
            if (job.position.empty() || job.url.empty()) continue;
            ++cards;

            if (!passesWords(lower(job.position + " " + job.company + " " + stripTags(item)))) continue;
            if (job.company.empty()) job.company = "n/a";
            if (job.posted.empty()) job.posted = "n/a";

            if (job.company != "n/a") verifyOnCompanySite(job);
            if (s_.onlyVerified && !job.verified) {
                say("  skipped (not found on company site): " + job.company + " - " + job.position);
                continue;
            }
            if (!add(job)) continue;
            say(std::string("  + ") + (job.verified ? "[verified] " : "[unverified] ") + job.company + " - " + job.position);
        }
        return cards;
    }

    // Adds a job once (it may be listed by several queries at the same time).
    bool add(const Job& j) {
        const std::string key = lower(j.company + "|" + j.position);
        std::lock_guard<std::mutex> g(sh_->jobsMx);
        if (!sh_->seen.insert(key).second) return false;
        if (onJob_) onJob_(j);
        return true;
    }

    // Opens every link with kPostingThreads threads. A link that turns out to
    // be a result list is never skipped: its own jobs join the same queue.
    // Expansion is bounded (depth + page budget) because some boards link
    // result pages to other result pages without end.
    void scanPostings(const Site& site, std::vector<Link> links) {
        if (links.empty()) return;
        say("[" + site.name + "] " + std::to_string(links.size()) + " candidate postings");

        struct Item { Link link; int depth; };
        std::mutex mx;
        std::condition_variable cv;
        std::vector<Item> work;
        work.reserve(links.size());
        for (auto& l : links) work.push_back({std::move(l), 0});
        std::set<std::string> seen;  // already queued, so a list does not repeat them
        for (auto& w : work) seen.insert(w.link.url);
        size_t next = 0, busy = 0, added = 0, opened = 0;
        const size_t budget = std::max<size_t>(size_t(s_.maxPerQuery) * 2, 30);
        constexpr int kMaxDepth = 2;  // a list inside a list is enough

        const unsigned n = std::min<unsigned>(unsigned(kPostingThreads), unsigned(std::max<size_t>(1, work.size())));
        std::vector<std::thread> pool;
        pool.reserve(n);
        for (unsigned t = 0; t < n; ++t) {
            pool.emplace_back([&] {
                for (;;) {
                    Item item;
                    {
                        std::unique_lock<std::mutex> lk(mx);
                        cv.wait(lk, [&] {
                            return *cancel_ || opened >= budget || next < work.size() || busy == 0;
                        });
                        if (*cancel_ || opened >= budget || next >= work.size()) {
                            lk.unlock(); cv.notify_all(); return;
                        }
                        item = work[next++]; ++busy; ++opened;
                    }
                    jitter();
                    std::string finalUrl = item.link.url;
                    std::string page = fetch(item.link.url, &finalUrl);
                    if (!page.empty()) {
                        std::string title = pageTitle(page);
                        if (looksLikeListing(title) && item.depth < kMaxDepth) {
                            // A list inside the list: queue the jobs it points at.
                            auto sub = jobLinks(page, finalUrl, site);
                            size_t more = 0;
                            {
                                std::lock_guard<std::mutex> g(mx);
                                for (auto& s : sub)
                                    if (seen.insert(s.url).second) { work.push_back({std::move(s), item.depth + 1}); ++more; }
                            }
                            if (more) say("[" + site.name + "] list inside list: " + title + " -> "
                                          + std::to_string(more) + " jobs");
                        } else if (looksLikeListing(title)) {
                            // too deep: ignore, its depth was already searched
                        } else {
                            Job j;
                            if (evaluatePage(site, page, finalUrl, j)) {
                                const bool fresh = add(j);
                                if (fresh) { std::lock_guard<std::mutex> g(mx); ++added; }
                            }
                        }
                    }
                    {
                        std::lock_guard<std::mutex> g(mx);
                        --busy;
                    }
                    cv.notify_all();
                }
            });
        }
        for (auto& t : pool) t.join();
        if (opened >= budget) say("[" + site.name + "] page limit reached (" + std::to_string(budget) + ")");
        if (added) say("[" + site.name + "] " + std::to_string(added) + " new jobs for this query");
    }

    static const json* findJobPosting(const json& j) {
        if (j.is_array()) { for (auto& e : j) if (auto* r = findJobPosting(e)) return r; }
        else if (j.is_object()) {
            auto t = j.find("@type");
            if (t != j.end()) {
                if (t->is_string() && *t == "JobPosting") return &j;
                if (t->is_array()) for (auto& x : *t) if (x == "JobPosting") return &j;
            }
            auto g = j.find("@graph");
            if (g != j.end()) return findJobPosting(*g);
        }
        return nullptr;
    }
    static std::string jstr(const json& o, const char* k) {
        if (!o.is_object()) return "";
        auto it = o.find(k);
        return (it != o.end() && it->is_string()) ? it->get<std::string>() : "";
    }
    static std::string niceDate(const std::string& d) {
        if (d.size() >= 10 && d[4] == '-' && d[7] == '-')
            return d.substr(8, 2) + "." + d.substr(5, 2) + "." + d.substr(0, 4);
        return d.empty() ? "n/a" : d;
    }

    // "17 Jobs in Kassel", "24 Stellenangebote", "17 jobs found" are search
    // result pages, not a single posting, so they never belong in the list.
    static bool looksLikeListing(const std::string& title) {
        std::string t = lower(title);
        for (size_t i = 0; i < t.size();) {
            if (!std::isdigit(static_cast<unsigned char>(t[i]))) { ++i; continue; }
            size_t j = i;
            while (j < t.size() && std::isdigit(static_cast<unsigned char>(t[j]))) ++j;
            if (j - i > 4) { i = j; continue; }
            size_t k = j;
            while (k < t.size() && (t[k] == ' ' || t[k] == '\t' || t[k] == '.')) ++k;
            for (auto* w : {"job", "jobs", "stelle", "stellen", "stellenangebot", "stellenangebote",
                            "treffer", "result", "results", "ergebnis", "ergebnisse"}) {
                size_t n = std::string(w).size();
                if (t.compare(k, n, w) != 0) continue;
                size_t e = k + n;
                if (e >= t.size() || !(std::isalnum(static_cast<unsigned char>(t[e])) || t[e] == '_')) return true;
            }
            i = j;
        }
        return false;
    }

    bool passesWords(const std::string& textLower) const {
        for (auto& e : s_.exclude) if (containsWord(textLower, e)) return false;
        if (s_.must.empty()) return true;
        int hit = 0;
        for (auto& m : s_.must) if (containsWord(textLower, m)) ++hit;
        return s_.matchAll ? hit == int(s_.must.size()) : hit > 0;
    }

    static bool isBoardHost(const std::string& host) {
        for (auto* b : {"linkedin", "stepstone", "jobware", "jobworld", "jobsora", "heise", "jobtensor", "devjobs",
                        "xing", "kununu", "indeed", "glassdoor", "wikipedia", "facebook", "instagram", "youtube",
                        "northdata", "firmenwissen", "wer-zu-wem", "gelbeseiten", "absolventa", "monster",
                        "meinestadt", "kimeta", "stellenanzeigen", "jooble", "duckduckgo", "bing.com", "google."})
            if (host.find(b) != npos) return true;
        return false;
    }

    // Checks a posting that has already been downloaded: words, company, title, date.
    bool evaluatePage(const Site& site, const std::string& html, const std::string& finalUrl, Job& job) {
        std::string body, ldSite;
        job.url = finalUrl; job.source = site.name;
        std::vector<json> docs;
        for (auto& raw : extractLdJson(html)) {
            json d = json::parse(raw, nullptr, false);
            if (!d.is_discarded()) docs.push_back(std::move(d));
        }
        const json* jp = nullptr;
        for (auto& d : docs) if ((jp = findJobPosting(d))) break;

        if (jp) {
            job.position = trim(decodeEntities(jstr(*jp, "title")));
            job.posted   = niceDate(jstr(*jp, "datePosted"));
            auto org = jp->find("hiringOrganization");
            if (org != jp->end()) {
                if (org->is_string()) job.company = org->get<std::string>();
                else { job.company = jstr(*org, "name"); ldSite = jstr(*org, "sameAs"); if (ldSite.empty()) ldSite = jstr(*org, "url"); }
            }
            body = job.position + " " + stripTags(decodeEntities(jstr(*jp, "description")));
        }
        if (job.position.empty()) { job.position = pageTitle(html); body = stripTags(html); }
        if (looksLikeListing(job.position)) {  // safety net, scanPostings handles these
            say("  not a single posting, list handled separately: " + job.position);
            return false;
        }
        if (job.company.empty()) job.company = "n/a";
        if (job.posted.empty()) job.posted = "n/a";

        if (!passesWords(lower(body))) return false;

        if (job.company != "n/a") {
            if (!isBoardHost(hostOf(ldSite))) job.companySite = originOf(ldSite);
            verifyOnCompanySite(job);
        }
        if (s_.onlyVerified && !job.verified) {
            say("  skipped (not found on company site): " + job.company + " - " + job.position);
            return false;
        }
        say(std::string("  + ") + (job.verified ? "[verified] " : "[unverified] ") + job.company + " - " + job.position);
        return true;
    }

    // ---------- company career-page verification ----------
    static std::vector<std::string> tokens(std::string t) {
        t = lower(t);
        for (auto* g : {"(m/w/d)", "(w/m/d)", "(m/f/d)", "(f/m/d)", "(m/w/x)", "(gn)", "(all genders)", "m/w/d", "w/m/d", "m/f/d"})
            replaceAll(t, g, " ");
        static const std::set<std::string> generic = {"und", "der", "die", "das", "für", "for", "and", "the", "mit", "bei",
            "senior", "junior", "entwickler", "entwicklerin", "developer", "engineer", "ingenieur", "software", "in"};
        std::vector<std::string> out; std::string cur;
        auto flush = [&] { if (cur.size() >= 3 && !generic.count(cur)) out.push_back(cur); cur.clear(); };
        for (unsigned char c : t) {
            if (std::isalnum(c) || c == '+' || c == '#' || c >= 128) cur += static_cast<char>(c);
            else flush();
        }
        flush();
        return out;
    }
    static bool titleMatches(const std::string& pageLower, const std::string& title) {
        auto tk = tokens(title);
        if (tk.empty()) return false;
        size_t hit = 0;
        for (auto& w : tk) if (pageLower.find(w) != npos) ++hit;
        return hit == tk.size() || (tk.size() >= 3 && hit * 10 >= tk.size() * 8);
    }
    static bool careerish(const std::string& s) {
        std::string l = lower(s);
        for (auto* k : {"karriere", "career", "jobs", "stellen", "offene", "bewerb", "join-us", "work-with-us"})
            if (l.find(k) != npos) return true;
        return false;
    }
    static bool atsHost(const std::string& u) {
        for (auto* k : {"personio", "join.com", "softgarden", "greenhouse", "workable", "recruitee", "teamtailor",
                        "rexx-systems", "d-vinci", "b-ite", "smartrecruiters", "successfactors", "hrworks", "onlyfy"})
            if (u.find(k) != npos) return true;
        return false;
    }

    // One lookup per company, shared by all threads; the others wait for the
    // first one instead of repeating the same requests.
    const CompanyInfo& companyFor(const Job& job) {
        const std::string key = lower(job.company);
        std::shared_future<CompanyInfo> fut;
        std::promise<CompanyInfo> prom;
        bool owner = false;
        {
            std::lock_guard<std::mutex> g(sh_->companyMx);
            auto it = sh_->companies.find(key);
            if (it != sh_->companies.end()) fut = it->second;
            else {
                fut = prom.get_future().share();
                sh_->companies.emplace(key, fut);
                owner = true;
            }
        }
        if (owner) {
            CompanyInfo ci;
            try { ci = resolveCompany(job); } catch (...) {}
            prom.set_value(std::move(ci));
        }
        return fut.get();
    }

    CompanyInfo resolveCompany(const Job& job) {
        CompanyInfo ci;
        ci.site = job.companySite;
        say("  looking up career pages of " + job.company);

        std::string startUrl;
        if (ci.site.empty()) {  // unknown company site: ask DuckDuckGo once
            pause(250);
            std::string url = "https://html.duckduckgo.com/html/?q=" + urlEncode(job.company + " karriere stellenangebote");
            for (auto& l : extractLinks(fetch(url), url)) {
                size_t p = l.url.find("uddg="); if (p == npos) continue;
                std::string target = urlDecode(l.url.substr(p + 5, l.url.find('&', p) - p - 5));
                if (target.rfind("http", 0) != 0 || isBoardHost(hostOf(target))) continue;
                if (ci.site.empty()) ci.site = originOf(target);
                if (hostOf(target) == hostOf(ci.site)) startUrl = target;
                break;
            }
        }
        if (ci.site.empty()) return ci;

        std::vector<std::string> toFetch;
        if (!startUrl.empty() && careerish(startUrl)) toFetch.push_back(startUrl);
        std::string home = fetch(ci.site);
        for (auto& l : extractLinks(home, ci.site)) {
            if (toFetch.size() >= 2) break;
            if ((careerish(l.text) || careerish(l.url)) && (hostOf(l.url) == hostOf(ci.site) || atsHost(l.url)))
                if (std::find(toFetch.begin(), toFetch.end(), l.url) == toFetch.end()) toFetch.push_back(l.url);
        }

        // career pages, then up to 3 follow-ups (ATS / job list pages) — both in parallel
        std::vector<std::string> followUps;
        std::mutex mx;
        parallel(3, toFetch.size(), [&](size_t i) {
            std::string h = fetch(toFetch[i]);
            if (h.empty()) return;
            std::vector<std::string> mine;
            for (auto& l : extractLinks(h, toFetch[i]))
                if (atsHost(l.url) || lower(l.url).find("stellen") != npos || lower(l.url).find("/jobs") != npos)
                    if (l.url != toFetch[i] && std::find(mine.begin(), mine.end(), l.url) == mine.end())
                        mine.push_back(l.url);
            std::lock_guard<std::mutex> g(mx);
            ci.pages.push_back({toFetch[i], lower(stripTags(h))});
            for (auto& u : mine)
                if (followUps.size() < 3 && std::find(followUps.begin(), followUps.end(), u) == followUps.end())
                    followUps.push_back(u);
        });

        std::vector<std::pair<std::string, std::string>> extra(followUps.size());
        parallel(3, followUps.size(), [&](size_t i) {
            std::string h = fetch(followUps[i]);
            if (!h.empty()) extra[i] = {followUps[i], lower(stripTags(h))};
        });
        for (auto& p : extra) if (!p.first.empty()) ci.pages.push_back(std::move(p));
        return ci;
    }

    void verifyOnCompanySite(Job& job) {
        const CompanyInfo& ci = companyFor(job);
        for (auto& p : ci.pages)
            if (titleMatches(p.second, job.position)) { job.verified = true; job.companySite = p.first; return; }
        if (job.companySite.empty()) job.companySite = ci.site;
    }
};

} // namespace agent
