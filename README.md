# Job Agent

A small desktop job-board scraper for wxWidgets/C++/Qt developers in Germany.

You type keywords and a postcode, it searches eight job boards in parallel, opens
every posting it finds, optionally checks that the job really exists on the
company's own career page, and shows the results in a dark HTML table inside the
app. Everything can be exported to a standalone HTML file.

- **Search** – several sites and queries at the same time (4–8 threads).
- **Postings** – 4 threads per query, with a bounded expansion of nested result lists.
- **Verification** – each company is looked up once, shared by all threads.
- **Results** – company, position, posting date, source board, company career page,
  and a ✓ for jobs confirmed on the company site.
- **No database, no account, no API keys** – plain HTTP requests with a browser
  user agent.

---

## Build

Requirements: CMake ≥ 3.16, a C++17 compiler, wxWidgets ≥ 3.1.5 (core, base, gl,
webview), libcurl, OpenGL, and a network connection for the first configure
(nlohmann/json is fetched by CMake).

macOS:

```bash
brew install wxwidgets curl cmake ninja
cmake -S . -B build -G Ninja
cmake --build build
open build/JobAgent.app          # or: ./build/JobAgent.app/Contents/MacOS/JobAgent
```

Linux:

```bash
sudo apt install build-essential cmake libwxgtk3.2-dev libwxgtk-webview3.2-dev libcurl4-openssl-dev
cmake -S . -B build
cmake --build build -j
./build/JobAgent
```

## Use

1. Tick the job sites you want (all eight are on by default) or add your own with
   a name and a search URL containing `{q}`, `{plz}`, `{km}` (and `{qslug}` for a
   lowercase, dash-separated query; `{mi}` for miles).
2. Enter the mandatory words (default `Qt, C++, GUI`), optional exclude words
   (default `QML`), postcode and radius.
3. Choose whether **all** mandatory words must appear and whether only jobs found
   on the company's career page count.
4. **Start search**. The OpenGL banner speeds up while work is running, the log
   shows each board and each found job, and the gauge tracks finished queries.
   Pressing **Stop** cancels the remaining work.
5. **Export HTML…** writes the current table to a file.

---

## Code map

All code is header-only except `main.cpp`; the modules are `Config.h`, `Text.h`,
`Http.h`, `Agent.h`, `HtmlReport.h`, `GlBanner.h` and `MainFrame.h`.

```
main.cpp  ->  MainFrame  ->  Agent  ->  Http (libcurl)
                  |            |
                  |            +-> Text      (HTML/URL/text helpers)
                  |            +-> Config    (sites + settings)
                  +-> GlBanner (OpenGL header)
                  +-> HtmlReport (HTML table)
```

### `JobAgentApp` — `main.cpp`

The application object (`wxApp`). On macOS it switches the app appearance to dark
so native control labels stay light, then creates and shows a `MainFrame`. This is
the only translation unit that is compiled; everything else is a header.

### `MainFrame` — `MainFrame.h`

The main window and the only place that owns GUI state.

- **Layout** – `GlBanner` on top; a fixed-width sidebar with the site list, the
  add-site row, keyword/postcode inputs, checkboxes, Start/Export buttons, the
  progress gauge and the short log; the `wxWebView` result table fills the rest.
- **`Build()`** – constructs every control, applies the dark colours (via the
  `Dark()` helper and `Field()` factory) and binds the event handlers.
- **`Gather()`** – reads the widgets into a `config::Settings` snapshot, including
  which sites are ticked.
- **`CurrentHtml()` / `RenderHtml()`** – builds the report with `report::build()`
  and loads it into the webview; called again on every new job.
- **`OnAddSite()`** – adds a site at runtime, deriving the host from the URL.
- **`OnStart()`** – starts a `std::thread` running `agent::Agent::run()` with three
  callbacks (log, progress, job). Because wxWidgets is not thread-safe, each
  callback only wraps the work in `CallAfter()`, which executes it on the GUI
  thread. A second press sets `cancel_` and the same handler becomes **Stop**.
- **`OnExport()`** – saves the current HTML through a file dialog.
- **`~MainFrame()`** – sets `cancel_` and joins the worker so no thread outlives
  the widgets it reports to.
- Clicking a link in the webview is intercepted and opened in the system browser.

Members: `sites_`, `jobs_`, the worker thread, the `cancel_` flag, `running_`, and
the dark-theme colours `BG`, `PANEL`, `FG`, `MUTED`, `FIELD`.

### `GlBanner` — `GlBanner.h`

The animated OpenGL header (`wxGLCanvas`).

- 70 particles drift and wrap around the canvas; every pair closer than ~130 px is
  joined with a line whose alpha fades with distance, drawn over an animated
  four-corner gradient (fixed-function OpenGL, no shaders).
- A 16 ms `wxTimer` advances the simulation; `busy_` (set by `SetBusy()` from
  `MainFrame`) speeds it up threefold and adds a scanning light beam.
- The `wxGLContext` is created lazily on the first paint; the viewport is scaled by
  `GetContentScaleFactor()` so it stays sharp on Retina displays.

### `agent::Agent` — `Agent.h`

The scraper. One instance per search; it holds no GUI state, only a snapshot of
the settings, a cancellation pointer and the callbacks.

`run(settings, cancel, log, progress, onJob)` builds the task list — every enabled
site × every query (one combined query when "all words" is on) — and executes it
with `parallel(siteWorkers(), …)`, then reports `Done.` or `Stopped.`.

Private pieces, roughly in pipeline order:

| Member | Purpose |
| --- | --- |
| `Shared` | State shared by all threads: `logMx` (one log line at a time), `jobsMx` + `seen` (dedupe by company+title), `companyMx` + `companies` (one shared lookup per company). |
| `parallel(n, count, f)` | Minimal thread pool: `n` threads pull indices from an atomic counter and call `f(i)`; falls back to a serial loop for one thread or one item. |
| `say()` | Thread-safe logging. |
| `jitter()` | 40–160 ms randomised pause before a request so parallel workers do not burst. |
| `searchTask()` | Runs the result pages of one site/query: fills the URL template, follows `{start}` paging while the site supports it, stops after 10 pages, when the page adds nothing new, or at `maxPerQuery` candidates; then hands them to `scanPostings()`. |
| `fill()` | Substitutes `{q}`, `{qslug}`, `{plz}`, `{km}`, `{mi}`, `{start}`. |
| `candidatesFor()` / `jobLinks()` / `isJobLink()` | Extract and filter links: must stay on the site's host, must look like a job URL, and must not be login/legal/salary pages. LinkedIn job URLs are stripped of tracking query strings. |
| `scanListingPage()` / `classText()` | For `listingOnly` boards (Jobworld): the result cards already carry title, company and date, and the posting links are CAPTCHA-protected, so each card becomes a job directly instead of opening the posting. |
| `add()` | Inserts a job once, even if several queries find it simultaneously, and forwards it to `onJob`. |
| `scanPostings()` | Opens every candidate with a 4-thread pool (`work` vector + condition variable, `busy`/`next` counters). A page whose `<title>` looks like a result list is not skipped: its links are queued for further checking, up to depth 2 and a page budget of `max(2 × maxPerQuery, 30)`. Real postings go to `evaluatePage()`. |
| `evaluatePage()` | Parses schema.org `JobPosting` JSON-LD (title, company, company URL, date) with a title/tag fallback, rejects result-list pages, applies the word rules, and triggers company verification. |
| `findJobPosting()`, `jstr()`, `niceDate()` | JSON-LD helpers (recurses through arrays and `@graph`; formats `YYYY-MM-DD` as `DD.MM.YYYY`). |
| `looksLikeListing()` | Detects "17 Jobs in Kassel" / "24 Stellenangebote" style titles — search pages that must never enter the results. |
| `passesWords()` | Exclude words, then mandatory words (all or any), matched as whole words. |
| `isBoardHost()` | Recognises job boards, social networks and search engines so they are never mistaken for a company website. |
| `companyFor()` | Company verification cache: the first thread to ask resolves a company and publishes a `std::shared_future`; concurrent threads wait on it instead of repeating the requests. |
| `resolveCompany()` | Finds the company site (preferring the JSON-LD origin, otherwise one DuckDuckGo query), then fetches the home page to locate career/jobs links, fetches up to two career pages and up to three ATS/job-list follow-ups — both batches in parallel — and keeps the plain text of each page. |
| `verifyOnCompanySite()` | Marks a job verified when `titleMatches()` finds all (or ≥ 80 % of) the significant title tokens on one of the company's career pages; otherwise records the company home page. |
| `tokens()`, `titleMatches()`, `careerish()`, `atsHost()` | Title tokenisation (`(m/w/d)` removed, generic words like "software" and "developer" dropped), fuzzy page matching, and heuristics for career-page links and applicant-tracking-system hosts (Personio, Greenhouse, Softgarden, …). |

### `agent::Job` — `Agent.h`

Value type passed to the UI: `company`, `position`, `posted`, `url`, `source`
(board name), `companySite` (career page or home page) and `verified`.

### `agent::CompanyInfo` — `Agent.h`

Result of one company lookup: `site` (origin) and `pages` (career-page URL →
lowercased page text), used for verification and shown as the career-page link.

### `agent::Shared` — `Agent.h`

Private nested struct holding everything the worker threads share: the logging
mutex, the job mutex with the dedupe set, and the company cache. Keeping it in a
`shared_ptr` means `Agent` copies stay cheap and the mutexes are never copied.

### `config::Site` / `config::Settings` — `Config.h`

Plain configuration values, no behaviour.

- `Site` – `name` (UI label), `host` (link filter), `urlTemplate` (search URL with
  placeholders), `pageStep` (0 = one result page, otherwise the `{start}` step,
  e.g. 10 for LinkedIn), `enabled` and `listingOnly` (read jobs from the result
  page, for boards whose postings cannot be opened automatically, e.g. Jobworld).
- `Settings` – the site list plus `must`, `exclude`, `matchAll`, `onlyVerified`,
  `plz`, `km` and `maxPerQuery` (default 25 postings per site/query).
- `defaultSites()` – the eight built-in boards: LinkedIn (guest API), StepStone,
  Jobware, Jobworld (result list only), Jobsora, Heise Jobs, Jobtensor, DevJobs.

Job boards change their URL schemes regularly. If a site returns nothing, run the
search in a browser and adapt its template here.

### `http::Global`, `Slot`, `HostGate`, `HostSlot` — `Http.h`

The networking layer. `get()` is one libcurl request (browser user agent, gzip,
5 redirects, 20 s timeout, empty body on error or HTTP ≥ 400). `fetch()` adds the
politeness gates below.

- **`Global`** – RAII wrapper around `curl_global_init` / `curl_global_cleanup`,
  created once on first use.
- **`Slot`** – RAII semaphore limiting the whole program to 16 concurrent
  downloads (`kMaxParallel`). It keeps the search fast without triggering 429s.
- **`HostGate`** – per-host bookkeeping struct: how many requests are in flight and
  when the last one started.
- **`HostSlot`** – RAII gate allowing at most 2 concurrent requests per host
  (`kMaxPerHost`) with at least 250 ms between starts (`kHostGapMs`).
- `hostKey()` – extracts the host from a URL for the per-host map.

Every request therefore acquires a host slot first (per-site politeness) and then
a global slot (bounded total load), so no layer needs explicit sleeps.

### `txt::Link` — `Text.h`

A URL plus its anchor text; produced by `extractLinks()` and consumed by the
candidate filtering in `Agent`. `Text.h` itself is a set of free functions:
case/whitespace handling, URL encode/decode, entity decoding, `stripTags()`,
whole-word matching (`containsWord`), URL resolution and origin/host extraction,
link and JSON-LD extraction, and `pageTitle()`.

### `report::build()` — `HtmlReport.h`

Renders the results as a self-contained dark HTML page: title from the mandatory
words, a summary line with postcode and radius, and one table row per job with a
clickable position, its board as a tag, the posting date, the company career-page
link and the verification status. `esc()` escapes HTML. No classes here — one
function and one helper.

---

## How a search runs

```
run()
 ├─ tasks = enabled sites × queries
 └─ parallel(4–8 threads)
      └─ searchTask(site, query)          result page → result page
           ├─ candidatesFor()             job links, filtered and deduped
           └─ scanPostings()              4 threads over a shared queue
                ├─ fetch()               HostSlot (2/host, 250 ms) → Slot (16 total)
                ├─ result list?          queue its job links (depth ≤ 2, ≤ 30 pages)
                └─ posting?              evaluatePage()
                                           ├─ JSON-LD → Job
                                           ├─ passesWords()
                                           └─ verifyOnCompanySite()
                                                └─ companyFor()  one shared lookup/company
```

## Tuning

| Constant | Where | Default |
| --- | --- | --- |
| Site/query threads | `Agent::siteWorkers()` | 4–8, from CPU count |
| Posting threads | `Agent::kPostingThreads` | 4 |
| Postings per query | `Settings::maxPerQuery` | 25 |
| Result pages per query | `Agent::searchTask()` | 10 |
| Nested-list page budget | `Agent::scanPostings()` | `max(2 × 25, 30)` |
| Downloads at once | `http::kMaxParallel` | 16 |
| Requests per host | `http::kMaxPerHost` / `kHostGapMs` | 2 / 250 ms |

## Troubleshooting

- **A site returns nothing** – its URL template has probably changed (or it answers
  429 when hit repeatedly). Open the search in a browser, copy the URL, and update
  `Config.h`.
- **Nothing passes "only jobs found on career page"** – verification is strict: the
  job title must appear on the company's career pages. Untick the checkbox to see
  everything, or loosen `titleMatches()`.
- **LinkedIn temporarily reports "no response"** – the guest API rate-limits. Wait a
  minute; the per-host gate already keeps requests slow.
