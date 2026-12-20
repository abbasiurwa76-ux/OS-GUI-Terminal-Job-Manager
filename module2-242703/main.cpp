// Owner: Urwa, 242703
#include "../common/ipc.hpp"
#include "../extra-feature/rt_lane.hpp"
#include "../extra-feature/banker.hpp"
#include "../extra-feature/deadlock.hpp"
#include "../common/protocol.hpp"
#include "../common/signals.hpp"
#include <unistd.h>
#include <sys/wait.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <semaphore.h>
#include <signal.h>
#include <dirent.h>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <deque>
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

using Clock = std::chrono::steady_clock;
static volatile sig_atomic_t quitSignal = 0, refreshSignal = 0;
static sem_t childWake;
static void onSignal(int s) {
    int saved = errno;
    if (s == SIGCHLD) sem_post(&childWake);
    else if (s == SIGUSR1) refreshSignal = 1;
    else quitSignal = 1;
    errno = saved;
}
struct Lock {
    pthread_mutex_t& mutex;
    explicit Lock(pthread_mutex_t& m) : mutex(m) { pthread_mutex_lock(&mutex); }
    ~Lock() { pthread_mutex_unlock(&mutex); }
};
static std::string trim(const std::string& s) {
    auto a = s.find_first_not_of(" \t\r\n");
    return a == std::string::npos ? "" : s.substr(a, s.find_last_not_of(" \t\r\n") - a + 1);
}
static int number(const std::string& s, int low, int high) {
    try {
        size_t used = 0;
        int value = std::stoi(s, &used);
        if (used == s.size() && value >= low && value <= high) return value;
    } catch (...) {}
    return -1;
}
static std::string cwd() {
    char* p = getcwd(nullptr, 0);
    std::string result = p ? p : "/";
    free(p);
    return result;
}
static std::string root() {
    if (const char* p = getenv("GTJM_ROOT")) return p;
    if (const char* p = getenv("HOME")) return std::string(p) + "/GTJM";
    return cwd();
}
static bool makePipe(int p[2]) {
    if (pipe(p) < 0) return false;
    if (fcntl(p[0], F_SETFD, FD_CLOEXEC) < 0 ||
        fcntl(p[1], F_SETFD, FD_CLOEXEC) < 0) {
        close(p[0]); close(p[1]); return false;
    }
    return true;
}
static void childFail(const char* s, int code) {
    write(STDERR_FILENO, s, strlen(s));
    _exit(code);
}

struct Job {
    int id = 0;
    pid_t pid = 0, pgid = 0;
    std::string command, directory, logPath, state = "Queued";
    int output = -1, log = -1, timeout = 0;
    int priority = 5, age = 0, exitCode = -1, signal = 0;
    long long cpuMs = 0;
    bool slot = false, terminating = false, timedOut = false;
    Clock::time_point started{};

    // Owner: Urwa Imran, 242703
    std::string rtMode;
    int rtPriority = 0;
    Clock::time_point rtStarted{};
};
struct Manager {
    pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;
    sem_t slots;
    std::map<int, Job> jobs;
    std::deque<std::string> requests, events, messages;
    ipc::FifoReader fifo;
    std::atomic<bool> stopping{false};
    int nextId = 1, active = 0, last = 0, foreground = 0;
    std::string policy = "rr", logDir;
    Clock::time_point epoch = Clock::now();
};

static bool live(const Job& j) {
    return j.pid > 0 && j.state != "Done" && j.state != "Killed";
}
// Report RT events through the existing engine output pipe.
static void rtNotice(Manager& m, Job& j,
                     const std::string& message) {
    m.messages.push_back(
        "@RT|%" + std::to_string(j.id) + "|" + message
    );
}

// Called while the job-table mutex is held.
static bool clearRt(Manager& m, Job& j,
                    const std::string& reason) {
    if (j.rtMode.empty()) return true;

    if (j.rtMode != "fallback" && live(j)) {
        auto result = rt_lane::demote(j.pid);

        if (!result.success && result.error != ESRCH) {
            rtNotice(m, j,
                "Demotion failed; terminating job for safety");
            j.terminating = true;
            kill(-j.pgid, SIGKILL);
            j.rtMode.clear();
            j.rtPriority = 0;
            return false;
        }
    }

    j.rtMode.clear();
    j.rtPriority = 0;
    rtNotice(m, j, reason);
    return true;
}

static void release(Manager& m, Job& j) {
    if (j.slot) { j.slot = false; sem_post(&m.slots); }
    if (m.active == j.id) m.active = 0;
}
static void event(Manager& m, Job& j, const std::string& name) {
    m.events.push_back(protocol::event(j.id, name, j.exitCode));
}
static void finish(Manager& m, Job& j, bool killed, int code, int sig) {
    j.exitCode = code; j.signal = sig;
    j.rtMode.clear();
    j.rtPriority = 0;
    j.state = killed ? "Killed" : "Done";
    release(m, j);
    if (m.foreground == j.id) m.foreground = 0;
    event(m, j, killed ? "KILLED" : "DONE");
}
static int submit(Manager& m, const std::string& command,
                  const std::string& directory, int timeout) {
    if (trim(command).empty() || directory.empty() || m.stopping) return -1;
    Lock lock(m.mutex);
    Job j;
    j.id = m.nextId++;
    j.command = command; j.directory = directory; j.timeout = timeout;
    j.logPath = m.logDir + "/job-" + std::to_string(getpid()) +
                "-" + std::to_string(j.id) + ".log";
    j.log = open(j.logPath.c_str(), O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0600);
    if (j.log < 0) return -1;
    int id = j.id;
    m.jobs.emplace(id, std::move(j));
    m.messages.push_back("@ADDED|%" + std::to_string(id));
    return id;
}
// Called with the job-table mutex held; only the main launcher forks.
static void launch(Manager& m, Job& j) {
    int out[2], gate[2];
    if (!makePipe(out)) { finish(m,j,false,125,0); return; }
    if (!makePipe(gate)) {
        close(out[0]); close(out[1]); finish(m,j,false,125,0); return;
    }
    int flags = fcntl(out[0], F_GETFL);
    if (flags == -1 || fcntl(out[0], F_SETFL, flags | O_NONBLOCK) == -1) {
        close(out[0]); close(out[1]); close(gate[0]); close(gate[1]);
        finish(m,j,false,125,0); return;
    }
    char shell[] = "/bin/sh", option[] = "-c";
    char* argv[] = {shell, option, const_cast<char*>(j.command.c_str()), nullptr};
    const char* directory = j.directory.c_str();
    pid_t pid = fork();
    if (pid == 0) {
        close(out[0]); close(gate[1]);
        if (setpgid(0,0) < 0) _exit(126);
        signals::resetChildSignals();
        char c; ssize_t n;
        do { n = read(gate[0], &c, 1); } while (n < 0 && errno == EINTR);
        close(gate[0]);
        if (n < 0) _exit(126);
        if (dup2(out[1], STDOUT_FILENO) < 0 ||
            dup2(out[1], STDERR_FILENO) < 0) _exit(126);
        close(out[1]);
        int fd = open("/dev/null", O_RDONLY);
        if (fd < 0 || dup2(fd, STDIN_FILENO) < 0) childFail("stdin failed\n",126);
        if (fd != STDIN_FILENO) close(fd);
        if (chdir(directory) < 0) childFail("chdir failed\n",126);
        execvp(argv[0], argv);
        childFail("execvp failed\n", errno == ENOENT ? 127 : 126);
    }
    close(out[1]); close(gate[0]);
    if (pid < 0) {
        close(out[0]); close(gate[1]); finish(m,j,false,125,0); return;
    }
    j.pid = j.pgid = pid; j.output = out[0]; j.started = Clock::now();
    j.state = "Running";
    // Gate prevents execution before group registration.
    if (setpgid(pid,pid) < 0 || kill(-pid,SIGSTOP) < 0) {
        j.terminating = true; kill(pid,SIGKILL);
    }
    close(gate[1]);
}
static void admit(Manager& m) {
    Lock lock(m.mutex);
    if (m.stopping) return;
    for (auto& [id,j] : m.jobs) {
        if (j.state != "Queued" || j.terminating) continue;
        // Banker's safety check on the four real job slots.
        banker::Matrix allocation;
        banker::Matrix maximum;

        int allocated = 0;

        for (const auto& [otherId, other] : m.jobs) {
            if (other.slot) {
                allocation.push_back({1});
                maximum.push_back({1});
                ++allocated;
            }
        }

        if (allocated >= 4)
            break;

        // Hypothetically grant one slot to the candidate.
        allocation.push_back({1});
        maximum.push_back({1});

        auto safety = banker::check(
            {4 - allocated - 1},
            allocation,
            maximum
        );

        if (!safety.safe) {
            m.messages.push_back(
                "@SAFETY|Banker: UNSAFE - job postponed"
            );
            break;
        }

        if (sem_trywait(&m.slots) != 0) break;

        m.messages.push_back(
            "@SAFETY|Banker: SAFE - admitted job %" +
            std::to_string(id)
        );
        j.slot = true;
        if (j.pid == 0) launch(m,j);
        else j.state = "Running";
    }
}
static void* listener(void* arg) {
    auto& m = *static_cast<Manager*>(arg);
    while (!m.stopping) {
        auto incoming = m.fifo.readMessages();
        if (!incoming.empty()) {
            Lock lock(m.mutex);
            for (auto& line : incoming) m.requests.push_back(std::move(line));
        }
        usleep(50000);
    }
    return nullptr;
}
static void* reaper(void* arg) {
    auto& m = *static_cast<Manager*>(arg);
    while (true) {
        timespec deadline{};
        clock_gettime(CLOCK_REALTIME, &deadline);
        ++deadline.tv_sec;
        while (sem_timedwait(&childWake,&deadline) < 0 && errno == EINTR) {}
        Lock lock(m.mutex);
        int status;
        pid_t pid;
        while ((pid = waitpid(-1,&status,WNOHANG|WUNTRACED|WCONTINUED)) > 0) {
            for (auto& [id,j] : m.jobs) {
                if (j.pid != pid || !live(j)) continue;
                if (WIFEXITED(status) || WIFSIGNALED(status)) {
                    // A shell can leave descendants in its process group.
                    kill(-j.pgid,SIGKILL);
                    int sig = WIFSIGNALED(status) ? WTERMSIG(status) : 0;
                    int code = sig ? 128 + sig : WEXITSTATUS(status);
                    finish(m,j,sig != 0,j.timedOut ? 124 : code,sig);
                }
                // STOP/CONT events also arise from every scheduler quantum.
                // Manual state is intentionally controlled by stop/continue.
                break;
            }
        }
        bool any = false;
        for (const auto& [id,j] : m.jobs) any |= live(j);
        if (m.stopping && !any) break;
    }
    return nullptr;
}
static void* timeSlice(void* arg) {
    auto& m = *static_cast<Manager*>(arg);
    while (!m.stopping) {
        {
            Lock lock(m.mutex);
            auto now = Clock::now();
            std::vector<int> ready;
            for (auto& [id,j] : m.jobs) {
                // RT watchdog: restore ordinary scheduling.
                if (live(j) && !j.rtMode.empty() &&
                    now - j.rtStarted >=
                    std::chrono::seconds(
                        rt_lane::WATCHDOG_SECONDS)) {

                    clearRt(m, j,
                        "WATCHDOG: automatic demotion");
                }

                if (live(j) && j.timeout > 0 && !j.terminating &&
                    now - j.started >= std::chrono::seconds(j.timeout)) {
                    j.terminating = j.timedOut = true;
                    kill(-j.pgid,SIGKILL);
                }
                if (j.state == "Running" && !j.terminating) ready.push_back(id);
            }
            int chosen = 0;
            if (!ready.empty()) {
                auto start = std::upper_bound(ready.begin(),ready.end(),m.last);
                int rr = start == ready.end() ? ready.front() : *start;
                chosen = rr;
                if (std::find(ready.begin(),ready.end(),m.foreground) != ready.end())
                    chosen = m.foreground;
                else if (m.policy == "priority") {
                    int best = m.jobs.at(rr).priority + m.jobs.at(rr).age;
                    for (int id : ready) {
                        auto& j = m.jobs.at(id);
                        if (j.priority + j.age > best) {
                            chosen = id; best = j.priority + j.age;
                        }
                    }
                }
                // Give a marked RT job precedence in the user-space scheduler.
                for (int id : ready) {
                    if (!m.jobs.at(id).rtMode.empty()) {
                        chosen = id;
                        break;
                    }
                }

                for (int id : ready) {
                    auto& j = m.jobs.at(id);
                    j.age = id == chosen ? 0 : std::min(1000,j.age+1);
                }
            }
            if (m.active != chosen) {
                if (m.active && m.jobs.count(m.active)) {
                    auto& j = m.jobs.at(m.active);
                    if (live(j) && !j.terminating) kill(-j.pgid,SIGSTOP);
                }
                m.active = chosen;
                if (chosen) kill(-m.jobs.at(chosen).pgid,SIGCONT);
            }
            if (chosen) {
                m.last = chosen;
                long long ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                    now-m.epoch).count();
                m.messages.push_back("@SLICE|" + std::to_string(ms) + "|%" +
                                     std::to_string(chosen) + "|" + m.policy);
            }
        }
        usleep(200000);
    }
    return nullptr;
}
static void sampleCpu(Manager& m) {
    std::map<pid_t,long long> ticks;
    DIR* dir = opendir("/proc");
    if (!dir) return;
    while (dirent* entry = readdir(dir)) {
        int pid = number(entry->d_name,1,2147483647);
        if (pid < 0) continue;
        std::ifstream file("/proc/"+std::to_string(pid)+"/stat");
        std::string line;
        if (!std::getline(file,line)) continue;
        auto closeParen = line.rfind(')');
        if (closeParen == std::string::npos || closeParen+2 >= line.size()) continue;
        std::istringstream in(line.substr(closeParen+2));
        char state; int parent,group; std::string skip;
        if (!(in>>state>>parent>>group)) continue;
        for (int field=6; field<=13; ++field) in>>skip;
        long long u,s,cu,cs;
        if (in>>u>>s>>cu>>cs) ticks[group] += u+s+cu+cs;
    }
    closedir(dir);
    long hz = sysconf(_SC_CLK_TCK);
    if (hz <= 0) return;
    Lock lock(m.mutex);
    for (auto& [id,j] : m.jobs)
        if (live(j)) j.cpuMs = std::max(j.cpuMs,1000*ticks[j.pgid]/hz);
}
static void table(Manager& m) {
    sampleCpu(m);
    std::vector<std::string> rows;
    {
        Lock lock(m.mutex);
        for (const auto& [id,j] : m.jobs) {
            std::string phase = j.state == "Running" ?
                (m.active == id ? "Slice" : "Ready") : "-";

            if (j.state == "Running" && !j.rtMode.empty()) {
                if (j.rtMode == "fallback") {
                    phase = "Nice fallback";
                } else {
                    phase = "RT " + j.rtMode + " P" +
                            std::to_string(j.rtPriority);
                }
            }
            rows.push_back("@JOB|%" + std::to_string(id) + "|" +
                std::to_string(j.pid) + "|" + std::to_string(j.pgid) + "|" +
                j.state + "|" + phase + "|" + std::to_string(j.cpuMs) + "|" +
                std::to_string(j.exitCode) + "|" + std::to_string(j.signal) + "|" +
                std::to_string(j.priority) + "|" + ipc::encode(j.command) + "|" +
                ipc::encode(j.logPath));
        }
    }
    std::cout<<"@JOBS_BEGIN\n";
    for (const auto& row : rows) std::cout<<row<<'\n';
    std::cout<<"@JOBS_END"<<std::endl;
}
static void drain(Manager& m) {
    std::deque<std::string> messages, events;
    {
        Lock lock(m.mutex);
        char data[4096];
        for (auto& [id,j] : m.jobs) {
            if (j.output >= 0) {
                // Bound the work per job so noisy children cannot monopolize the table.
                for (int i=0;i<8;++i) {
                    ssize_t n = read(j.output,data,sizeof data);
                    if (n > 0) {
                        size_t off=0;
                        while (j.log>=0 && off<static_cast<size_t>(n)) {
                            ssize_t k=write(j.log,data+off,static_cast<size_t>(n)-off);
                            if (k>0) off+=static_cast<size_t>(k);
                            else if (k<0 && errno==EINTR) continue;
                            else break;
                        }
                        std::string chunk = "%"+std::to_string(id)+"|"+
                            ipc::encode(std::string(data,static_cast<size_t>(n)));
                        m.messages.push_back("@LOG|"+chunk);
                        if (m.foreground == id) m.messages.push_back("@FG|"+chunk);
                    } else if (n==0 || (n<0 && errno!=EAGAIN && errno!=EWOULDBLOCK && errno!=EINTR)) {
                        close(j.output); j.output=-1; break;
                    } else break;
                }
            }
            if ((j.state=="Done" || j.state=="Killed") && j.output<0 && j.log>=0) {
                close(j.log); j.log=-1;
            }
        }
        messages.swap(m.messages); events.swap(m.events);
    }
    for (const auto& message: messages) std::cout<<message<<'\n';
    for (const auto& e: events) {
        std::cout<<"@EVENT|"<<e<<'\n';
        ipc::sendMessage(ipc::STATUS,e);
    }
    std::cout.flush();
}
static void consumeRequests(Manager& m) {
    std::deque<std::string> requests;
    { Lock lock(m.mutex); requests.swap(m.requests); }
    for (const auto& line: requests) {
        if (line == "RT_FALLBACK") {
            Lock lock(m.mutex);
            int lowered = 0;

            for (auto& [id,j] : m.jobs) {
                if (live(j) &&
                    j.rtMode.empty() &&
                    rt_lane::lowerPriority(j.pid))
                    ++lowered;
            }

            m.messages.push_back(
                "@RT|%0|RT launcher fallback: " +
                std::to_string(lowered) +
                " competing job leaders lowered"
            );

            continue;
        }
        auto f=ipc::split(line);
        int timeout=f.size()==4 ? number(f[3],0,86400) : -1;
        if (f.size()!=4 || f[0]!="JOB" || timeout<0 ||
            submit(m,ipc::decode(f[1]),ipc::decode(f[2]),timeout)<0)
            std::cerr<<"[ERROR] Invalid JOB request\n";
    }
}
static void action(Manager& m, const std::string& input) {
    std::istringstream stream(input);
    std::string cmd, arg; stream>>cmd;
    if (cmd.empty()) return;
    if (cmd=="exit") { quitSignal=1; return; }
    if (cmd=="help") {
        std::cout
            << "promote %ID fifo|rr 1-10 | demote %ID\\n";
        std::cout<<"submit COMMAND | jobs | stop %ID | continue %ID | kill %ID\n"
                   "fg %ID | bg %ID | priority %ID 0-20 | policy rr|priority | log %ID | exit\n";
        return;
    }
    if (cmd=="jobs") { table(m); return; }

    if (cmd=="deadlock-demo") {
        for (const auto& line : deadlock::runDemo())
            std::cout << "@SAFETY|" << line << std::endl;

        return;
    }

    if (cmd=="banker-demo") {
        auto safe = banker::check(
            {1}, {{1},{1}}, {{2},{2}}
        );

        auto unsafe = banker::check(
            {0}, {{1},{1}}, {{2},{2}}
        );

        std::cout
            << "@SAFETY|Safe test: "
            << (safe.safe ? "SAFE" : "UNSAFE")
            << std::endl;

        std::cout
            << "@SAFETY|Unsafe test: "
            << (unsafe.safe ? "SAFE" : "UNSAFE")
            << std::endl;

        if (!unsafe.safe)
            std::cout
                << "@SAFETY|Resource request rejected"
                << std::endl;

        return;
    }

    if (cmd=="safety-status") {
        Lock lock(m.mutex);

        int allocated = 0;

        for (const auto& [id,j] : m.jobs)
            if (j.slot)
                ++allocated;

        std::cout
            << "@SAFETY|Allocated job slots: "
            << allocated << "/4" << std::endl;

        for (const auto& [id,j] : m.jobs) {
            if (j.slot)
                std::cout << "@SAFETY|Slot holder: %"
                    << id << std::endl;
            else if (j.state=="Queued")
                std::cout << "@SAFETY|Waiting for slot: %"
                    << id << std::endl;
        }

        return;
    }
    if (cmd=="submit") {
        std::string command; std::getline(stream,command);
        if (submit(m,trim(command),cwd(),0)<0) std::cerr<<"[ERROR] submit failed\n";
        return;
    }
    stream>>arg;
    if (cmd=="policy") {
        Lock lock(m.mutex);
        if (arg=="rr" || arg=="priority") { m.policy=arg; std::cout<<"[POLICY] "<<arg<<'\n'; }
        else std::cerr<<"[ERROR] Use policy rr or policy priority\n";
        return;
    }
    int id=number(!arg.empty() && arg[0]=='%' ? arg.substr(1) : arg,1,2147483647);
    std::string path;
    {
        Lock lock(m.mutex);
        auto it=m.jobs.find(id);
        if (it==m.jobs.end()) { std::cerr<<"[ERROR] Unknown job\n"; return; }
        Job& j=it->second;
        if (cmd=="log") path=j.logPath;
        else if (cmd=="priority") {
            std::string value; stream>>value; int p=number(value,0,20);
            if (p<0) std::cerr<<"[ERROR] Priority must be 0-20\n"; else j.priority=p;
        } else if (j.state=="Done" || j.state=="Killed" || j.terminating) {
            std::cerr<<"[ERROR] Job already finished or terminating\n"; return;
        } else if (cmd=="promote") {
            std::string mode, value;
            stream >> mode >> value;
            int p = number(
                value,
                rt_lane::MIN_PRIORITY,
                rt_lane::MAX_PRIORITY
            );

            if ((mode != "fifo" && mode != "rr") || p < 0) {
                rtNotice(m,j,"Usage: promote %ID fifo|rr 1-10");
                return;
            }

            if (!live(j) || j.state != "Running") {
                rtNotice(m,j,"Select a running job first");
                return;
            }

            for (const auto& [otherId, other] : m.jobs) {
                if (otherId != id &&
                    !other.rtMode.empty() &&
                    live(other)) {
                    rtNotice(m,j,"Only one RT job allowed");
                    return;
                }
            }

            if (!j.rtMode.empty()) {
                rtNotice(m,j,"Already in RT lane; demote first");
                return;
            }

            // Keep Linux RT throttling enabled for demo safety.
            std::ifstream throttle(
                "/proc/sys/kernel/sched_rt_runtime_us"
            );

            long long runtime = -1;

            if (!(throttle >> runtime) || runtime <= 0) {
                rtNotice(m,j,
                    "RT unavailable: kernel throttling disabled");
                return;
            }

            auto result = rt_lane::promote(j.pid, mode, p);

            if (result.success) {
                j.rtMode = mode;
                j.rtPriority = p;
                j.rtStarted = Clock::now();

                rtNotice(m,j,
                    "PROMOTED " + mode +
                    " priority " + std::to_string(p));
            }
            else if (result.error == EPERM) {
                int lowered = 0;

                for (auto& [otherId, other] : m.jobs) {
                    if (otherId != id && live(other) &&
                        rt_lane::lowerPriority(other.pid)) {
                        ++lowered;
                    }
                }

                j.rtMode = "fallback";
                j.rtPriority = 0;
                j.rtStarted = Clock::now();

                rtNotice(m,j,
                    "EPERM: nice fallback; " +
                    std::to_string(lowered) +
                    " competing leaders at nice 10 or higher");
            }
            else {
                rtNotice(m,j,
                    "Promotion failed: " + result.message);
            }
        } else if (cmd=="demote") {
            if (j.rtMode.empty())
                rtNotice(m,j,"Already using normal scheduling");
            else
                clearRt(m,j,"DEMOTED to normal scheduling");
        } else if (cmd=="stop") {
            if (!clearRt(m,j,"RT cleared before stop"))
                return;
            if (live(j)) kill(-j.pgid,SIGSTOP);
            j.state="Stopped"; release(m,j);
            if (m.foreground==id) m.foreground=0;
            event(m,j,"STOP");
        } else if (cmd=="continue" || cmd=="fg" || cmd=="bg") {
            if (j.state=="Stopped") j.state="Queued";
            if (cmd=="fg") m.foreground=id;
            else if (cmd=="bg" && m.foreground==id) m.foreground=0;
        } else if (cmd=="kill") {
            if (live(j)) { j.terminating=true; kill(-j.pgid,SIGKILL); }
            else finish(m,j,true,137,9);
        } else std::cerr<<"[ERROR] Unknown action\n";
    }
    if (!path.empty()) {
        std::ifstream file(path);
        std::cout<<"[LOG "<<id<<"]\n"<<file.rdbuf()<<"\n";
    }
}
static bool spawnThread(pthread_t& thread, void*(*fn)(void*), Manager& m, size_t stack=0) {
    pthread_attr_t attr;
    if (pthread_attr_init(&attr)!=0) return false;
    bool ok=(!stack || pthread_attr_setstacksize(&attr,stack)==0) &&
            pthread_create(&thread,&attr,fn,&m)==0;
    pthread_attr_destroy(&attr); return ok;
}

// Standalone peer stub: send one real FIFO message and print received events.
static int stub(const std::string& command) {
    if (!ipc::initialize()) return 1;
    ipc::FifoReader status;
    if (!status.open(ipc::STATUS) ||
        !ipc::sendMessage(ipc::JOBS,protocol::job(command,cwd(),0))) return 1;
    std::cout<<"[STUB] Job submitted"<<std::endl;
    auto deadline = Clock::now()+std::chrono::seconds(15);
    while (Clock::now()<deadline) {
        for (const auto& line:status.readMessages()) {
            std::cout<<line<<std::endl;
            auto f=ipc::split(line);
            if (f.size()==4 && (f[2]=="DONE" || f[2]=="KILLED")) return 0;
        }
        usleep(50000);
    }
    std::cerr<<"[STUB] No completion event within 15 seconds\n";
    return 1;
}
int main(int argc,char** argv) {
    if (argc==3 && std::string(argv[1])=="--stub") return stub(argv[2]);
    bool standalone=argc==1 || (argc==2 && std::string(argv[1])=="--standalone");
    if (!standalone && (argc!=2 || std::string(argv[1])!="--engine")) {
        std::cerr<<"Usage: gtjm-jobd [--standalone|--engine|--stub COMMAND]\n"; return 2;
    }
    if (!ipc::initialize()) return 1;
    Manager m;
    m.logDir=root()+"/logs";
    if (mkdir(m.logDir.c_str(),0700)<0 && errno!=EEXIST) {
        perror("logs"); if (standalone) ipc::cleanup(); return 1;
    }
    if (!m.fifo.open(ipc::JOBS) || sem_init(&m.slots,0,4)<0) {
        if (standalone) ipc::cleanup();
        return 1;
    }
    if (sem_init(&childWake,0,0)<0) {
        sem_destroy(&m.slots); if (standalone) ipc::cleanup(); return 1;
    }
    signals::install(SIGCHLD,onSignal);
    signals::install(SIGUSR1,onSignal);
    signals::install(SIGINT,onSignal);
    signals::install(SIGTERM,onSignal);
    sigset_t mask,old;
    sigemptyset(&mask);
    for(int s:{SIGCHLD,SIGUSR1,SIGINT,SIGTERM}) sigaddset(&mask,s);
    pthread_sigmask(SIG_BLOCK,&mask,&old);
    pthread_t a{},b{},c{};
    bool aa=spawnThread(a,listener,m);
    bool bb=aa && spawnThread(b,reaper,m);
    bool cc=bb && spawnThread(c,timeSlice,m,256*1024);
    pthread_sigmask(SIG_SETMASK,&old,nullptr);
    if (!cc) { std::cerr<<"[ERROR] Thread creation failed\n"; quitSignal=1; }
    bool interactive=standalone && isatty(STDIN_FILENO);
    std::cout<<"JOBD READY"<<std::endl;
    if(interactive) std::cout<<"Type help for actions.\n";
    std::string pending; char buffer[4096];
    auto nextRefresh=Clock::now();
    while(!quitSignal) {
        consumeRequests(m); admit(m); drain(m);
        if(refreshSignal || (!standalone && Clock::now()>=nextRefresh)) {
            refreshSignal=0; table(m); nextRefresh=Clock::now()+std::chrono::seconds(1);
        }
        pollfd p{STDIN_FILENO,POLLIN,0};
        int r=poll(&p,1,50);
        if(r<0 && errno!=EINTR) break;
        if(r>0 && (p.revents&(POLLIN|POLLHUP|POLLERR))) {
            ssize_t n=read(STDIN_FILENO,buffer,sizeof buffer);
            if(n==0) { if(!pending.empty()) action(m,pending); break; }
            if(n<0) { if(errno==EINTR || errno==EAGAIN) continue; break; }
            pending.append(buffer,static_cast<size_t>(n));
            size_t pos;
            while(!quitSignal && (pos=pending.find('\n'))!=std::string::npos) {
                action(m,pending.substr(0,pos)); pending.erase(0,pos+1);
                admit(m); drain(m);
            }
        }
    }
    m.stopping=true;
    {
        Lock lock(m.mutex);
        for(auto& [id,j]:m.jobs) {
            if(live(j)) { j.terminating=true; kill(-j.pgid,SIGTERM); kill(-j.pgid,SIGCONT); }
            else if(j.state=="Queued" || j.state=="Stopped") finish(m,j,true,137,9);
        }
    }
    if(aa) pthread_join(a,nullptr);
    if(cc) pthread_join(c,nullptr);
    usleep(300000);
    {
        Lock lock(m.mutex);
        for(auto& [id,j]:m.jobs) if(live(j)) kill(-j.pgid,SIGKILL);
    }
    sem_post(&childWake);
    if(bb) pthread_join(b,nullptr);
    drain(m);
    for(auto& [id,j]:m.jobs) {
        if(j.output>=0) close(j.output);
        if(j.log>=0) close(j.log);
    }
    m.fifo.close();
    // Prevent a late SIGCHLD from posting into the destroyed semaphore.
    pthread_sigmask(SIG_BLOCK,&mask,nullptr);
    sem_destroy(&childWake); sem_destroy(&m.slots);
    pthread_mutex_destroy(&m.mutex);
    if(standalone) ipc::cleanup();
    std::cout<<"[SHUTDOWN] Job Manager closed"<<std::endl;
    return cc ? 0 : 1;
}
