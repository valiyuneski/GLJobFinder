#pragma once
#include <string>
#include <vector>

namespace config {

struct Site {
    std::string name;        // shown in the UI
    std::string host;        // used to accept only links that stay on that site
    std::string urlTemplate; // {q} {qslug} {plz} {km} {mi} {start}
    int pageStep = 0;        // >0: also fetch {start}=pageStep, 2*pageStep, ... 
    bool enabled = true;
    bool listingOnly = false; // result page already carries title, company and date
};

struct Settings {
    std::vector<Site> sites;
    std::vector<std::string> must{"Qt", "C++", "GUI"};
    std::vector<std::string> exclude{"QML"};
    bool matchAll = true;      // all mandatory words must appear
    bool onlyVerified = true;  // job must be found on the company's career page
    std::string plz = "86470";
    int km = 100;
    int maxPerQuery = 25;      // max job pages opened per site/query
};

// NOTE: Job boards change their URL schemes. If a site returns nothing,
// open it in a browser, run a search by hand, and adapt the template here.
inline std::vector<Site> defaultSites() {
    return {
        // Guest API: 10 job cards per call, so {start} pages through them.
        {"LinkedIn",   "linkedin.com",  "https://www.linkedin.com/jobs-guest/jobs/api/seeMoreJobPostings/search?keywords={q}&location={plz}%20Germany&distance={mi}&start={start}", 10},
        {"StepStone",  "stepstone.de",  "https://www.stepstone.de/jobs/{qslug}/in-{plz}?radius={km}"},
        {"Jobware",    "jobware.de",    "https://www.jobware.de/jobsuche?jw_jobname={q}&jw_jobort={plz}&jw_ort_distance={km}"},
        // Result cards carry title, company and date, but the job links (j.go)
        // redirect to a CAPTCHA, so this board is read from the result list.
        {"Jobworld",   "jobworld.de",   "https://www.jobworld.de/jobsuche?job={q}&l={plz}&r={km}&start={start}", 10,
         /*enabled=*/true, /*listingOnly=*/true},
        {"Jobsora",    "jobsora.com",   "https://de.jobsora.com/jobs?q={q}&l={plz}&radius={km}"},
        {"Heise Jobs", "jobs.heise.de", "https://jobs.heise.de/jobs?q={q}&location={plz}&radius={km}"},
        {"Jobtensor",  "jobtensor.com", "https://jobtensor.com/de/search?keywords={q}&location={plz}"},
        {"DevJobs",    "devjobs.de",    "https://devjobs.de/jobs?query={q}&location={plz}"},
    };
}

} // namespace config
