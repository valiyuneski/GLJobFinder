#pragma once
#include <curl/curl.h>
#include <chrono>
#include <condition_variable>
#include <map>
#include <mutex>
#include <string>
#include <thread>

namespace http {

struct Global {
    Global()  { curl_global_init(CURL_GLOBAL_DEFAULT); }
    ~Global() { curl_global_cleanup(); }
};
inline void ensureInit() { static Global g; }

// One shared limit on downloads running at the same time: fast, but not so
// many parallel requests that a site starts answering with 429s.
inline constexpr int kMaxParallel = 16;
inline std::mutex& gateMutex() { static std::mutex m; return m; }
inline std::condition_variable& gateCv() { static std::condition_variable c; return c; }
inline int& gateCount() { static int n = 0; return n; }

struct Slot {
    Slot() {
        std::unique_lock<std::mutex> lk(gateMutex());
        gateCv().wait(lk, [] { return gateCount() < kMaxParallel; });
        ++gateCount();
    }
    ~Slot() {
        { std::lock_guard<std::mutex> lk(gateMutex()); --gateCount(); }
        gateCv().notify_one();
    }
    Slot(const Slot&) = delete;
    Slot& operator=(const Slot&) = delete;
};

inline size_t writeCb(char* p, size_t s, size_t n, void* u) {
    static_cast<std::string*>(u)->append(p, s * n);
    return s * n;
}

// Returns the body, or "" on error / HTTP >= 400. Thread-safe (one handle per call).
inline std::string get(const std::string& url, std::string* finalUrl = nullptr, long timeoutSec = 20) {
    ensureInit();
    CURL* c = curl_easy_init();
    if (!c) return {};
    std::string body;
    curl_slist* hdr = nullptr;
    hdr = curl_slist_append(hdr, "Accept-Language: de-DE,de;q=0.9,en;q=0.5");
    hdr = curl_slist_append(hdr, "Accept: text/html,application/xhtml+xml,*/*;q=0.8");
    curl_easy_setopt(c, CURLOPT_URL, url.c_str());
    curl_easy_setopt(c, CURLOPT_HTTPHEADER, hdr);
    curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(c, CURLOPT_MAXREDIRS, 5L);
    curl_easy_setopt(c, CURLOPT_TIMEOUT, timeoutSec);
    curl_easy_setopt(c, CURLOPT_ACCEPT_ENCODING, "");
    curl_easy_setopt(c, CURLOPT_USERAGENT,
        "Mozilla/5.0 (X11; Linux x86_64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/124.0 Safari/537.36");
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, writeCb);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, &body);
    CURLcode rc = curl_easy_perform(c);
    long code = 0;
    curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &code);
    if (finalUrl) {
        char* u = nullptr;
        curl_easy_getinfo(c, CURLINFO_EFFECTIVE_URL, &u);
        if (u) *finalUrl = u;
    }
    curl_slist_free_all(hdr);
    curl_easy_cleanup(c);
    if (rc != CURLE_OK || code >= 400) return {};
    return body;
}

// Requests to the same host are kept a little apart: parallel workers must not
// hammer one board into answering with 429s.
inline constexpr int kMaxPerHost  = 2;
inline constexpr int kHostGapMs   = 250;

struct HostGate { int inUse = 0; std::chrono::steady_clock::time_point last{}; };
inline std::mutex& hostMutex() { static std::mutex m; return m; }
inline std::condition_variable& hostCv() { static std::condition_variable c; return c; }
inline std::map<std::string, HostGate>& hostGates() { static std::map<std::string, HostGate> g; return g; }

inline std::string hostKey(const std::string& url) {
    const size_t p = url.find("://");
    const size_t b = (p == std::string::npos) ? 0 : p + 3;
    const size_t e = url.find_first_of("/?#", b);
    return url.substr(b, e == std::string::npos ? std::string::npos : e - b);
}

struct HostSlot {
    explicit HostSlot(const std::string& host) : host_(host) {
        auto& gates = hostGates();
        std::unique_lock<std::mutex> lk(hostMutex());
        HostGate& g = gates[host];
        hostCv().wait(lk, [&] { return g.inUse < kMaxPerHost; });
        ++g.inUse;
        const auto earliest = g.last + std::chrono::milliseconds(kHostGapMs);
        if (g.last != std::chrono::steady_clock::time_point{} && std::chrono::steady_clock::now() < earliest) {
            lk.unlock();
            std::this_thread::sleep_until(earliest);
            lk.lock();
        }
        gates[host].last = std::chrono::steady_clock::now();
    }
    ~HostSlot() {
        { std::lock_guard<std::mutex> lk(hostMutex()); --hostGates()[host_].inUse; }
        hostCv().notify_one();
    }
    HostSlot(const HostSlot&) = delete;
    HostSlot& operator=(const HostSlot&) = delete;
private:
    std::string host_;
};

// get() that waits for a free slot first (see Slot and HostSlot above).
inline std::string fetch(const std::string& url, std::string* finalUrl = nullptr, long timeoutSec = 20) {
    HostSlot host(hostKey(url));
    Slot slot;
    return get(url, finalUrl, timeoutSec);
}

} // namespace http
