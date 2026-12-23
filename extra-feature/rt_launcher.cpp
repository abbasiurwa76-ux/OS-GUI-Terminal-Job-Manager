// Owner: Muhammad Farooq, 242751

#include <unistd.h>
#include <sched.h>
#include <signal.h>
#include <sys/wait.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/prctl.h>
#include <fcntl.h>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <chrono>
#include <fstream>
#include <string>

using Clock = std::chrono::steady_clock;

static volatile sig_atomic_t interrupted = 0;

static void handleSignal(int sig) {
    interrupted = sig;
}

static int hexDigit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static bool decodeHex(
    const std::string& text,
    std::string& output
) {
    if (text.size() % 2 != 0) return false;

    for (size_t i = 0; i < text.size(); i += 2) {
        int a = hexDigit(text[i]);
        int b = hexDigit(text[i + 1]);

        if (a < 0 || b < 0) return false;

        char c = static_cast<char>(a * 16 + b);

        if (c == '\0') return false;

        output += c;
    }

    return !output.empty();
}

static void requestFallback() {
    int fd = open(
        "/tmp/gtjm/jobs.fifo",
        O_WRONLY | O_NONBLOCK |
        O_CLOEXEC | O_NOFOLLOW
    );

    if (fd < 0) return;

    struct stat st{};

    if (fstat(fd, &st) == 0 &&
        S_ISFIFO(st.st_mode) &&
        st.st_uid == getuid()) {

        struct sigaction ignore{}, previous{};
        ignore.sa_handler = SIG_IGN;
        sigemptyset(&ignore.sa_mask);

        sigaction(SIGPIPE, &ignore, &previous);

        const char message[] = "RT_FALLBACK\n";

        ssize_t ignored = write(
            fd, message, sizeof(message) - 1
        );

        (void)ignored;

        sigaction(SIGPIPE, &previous, nullptr);
    }

    close(fd);
}

static bool throttlingEnabled() {
    std::ifstream file(
        "/proc/sys/kernel/sched_rt_runtime_us"
    );

    long long runtime = -1;

    return (file >> runtime) && runtime > 0;
}

static void applyRt(
    const std::string& mode,
    int priority,
    bool safe
) {
    if (mode == "normal") return;

    if (!safe) {
        dprintf(STDERR_FILENO,
            "[RT] FALLBACK: kernel throttling unavailable\n");
        requestFallback();
        return;
    }

    // Bound uninterrupted real-time CPU execution.
    struct rlimit budget{};
    budget.rlim_cur = 250000;
    budget.rlim_max = 500000;

    if (setrlimit(RLIMIT_RTTIME, &budget) < 0) {
        dprintf(STDERR_FILENO,
            "[RT] FALLBACK: cannot set safety limit\n");
        requestFallback();
        return;
    }

    sigset_t block, previous;

    sigemptyset(&block);
    sigaddset(&block, SIGCHLD);
    sigaddset(&block, SIGALRM);

    if (sigprocmask(SIG_BLOCK, &block, &previous) < 0) {
        dprintf(STDERR_FILENO,
            "[RT] FALLBACK: signal masking failed\n");
        requestFallback();
        return;
    }

    struct sched_param param{};
    param.sched_priority = priority;

    int policy =
        mode == "fifo" ? SCHED_FIFO : SCHED_RR;

    int result = sched_setscheduler(
        0,
        policy | SCHED_RESET_ON_FORK,
        &param
    );

    int error = errno;

    sigprocmask(SIG_SETMASK, &previous, nullptr);

    if (result < 0) {
        dprintf(STDERR_FILENO,
            "[RT] FALLBACK: %s\n",
            strerror(error));

        requestFallback();
    } else {
        dprintf(STDERR_FILENO,
            "[RT] ACTIVE: %s priority %d PID %d\n",
            mode.c_str(), priority, getpid());
    }
}

int main(int argc, char** argv) {
    if (argc < 5) {
        fprintf(stderr,
            "Usage: gtjm-rt normal|fifo|rr PRIORITY "
            "--argv COMMAND [ARGS...]\n"
            "       gtjm-rt fifo|rr PRIORITY "
            "--shell COMMAND\n"
            "       gtjm-rt fifo|rr PRIORITY "
            "--hex HEXCOMMAND\n");

        return 2;
    }

    std::string mode = argv[1];

    if (mode != "fifo" &&
        mode != "rr" &&
        mode != "normal") {
        return 2;
    }

    int priority;

    try {
        size_t used = 0;
        priority = std::stoi(argv[2], &used);

        if (used != strlen(argv[2])) return 2;
    } catch (...) {
        return 2;
    }

    if (mode != "normal" &&
        (priority < 1 || priority > 10)) {
        fprintf(stderr, "RT priority must be 1-10\n");
        return 2;
    }

    std::string format = argv[3];
    std::string command;

    if (format == "--shell" && argc == 5) {
        command = argv[4];
    } else if (format == "--hex" && argc == 5) {
        if (!decodeHex(argv[4], command))
            return 2;
    } else if (format != "--argv") {
        return 2;
    }

    bool safe =
        mode == "normal" || throttlingEnabled();

    struct sigaction action{};
    action.sa_handler = handleSignal;
    sigemptyset(&action.sa_mask);

    sigaction(SIGINT, &action, nullptr);
    sigaction(SIGTERM, &action, nullptr);
    sigaction(SIGHUP, &action, nullptr);

    pid_t parent = getpid();
    pid_t child = fork();

    if (child < 0) {
        perror("fork");
        return 125;
    }

    if (child == 0) {
        // Prevent an orphan RT child if launcher dies.
        if (prctl(PR_SET_PDEATHSIG, SIGKILL) < 0)
            _exit(125);

        if (getppid() != parent)
            _exit(125);

        struct sigaction normal{};
        normal.sa_handler = SIG_DFL;
        sigemptyset(&normal.sa_mask);

        sigaction(SIGINT, &normal, nullptr);
        sigaction(SIGTERM, &normal, nullptr);
        sigaction(SIGHUP, &normal, nullptr);

        applyRt(mode, priority, safe);

        if (format == "--argv") {
            execvp(argv[4], argv + 4);
        } else {
            execl(
                "/bin/sh",
                "sh",
                "-c",
                command.c_str(),
                static_cast<char*>(nullptr)
            );
        }

        int error = errno;
        perror("exec");

        _exit(error == ENOENT ? 127 : 126);
    }

    auto start = Clock::now();
    bool demoted = false;

    int status = 0;

    while (true) {
        pid_t result = waitpid(
            child, &status, WNOHANG
        );

        if (result == child) break;

        if (result < 0 && errno != EINTR) {
            perror("waitpid");
            return 125;
        }

        if (interrupted) {
            kill(child, SIGKILL);

            while (waitpid(child, &status, 0) < 0 &&
                   errno == EINTR) {}

            return 128 + interrupted;
        }

        if (mode != "normal" &&
            !demoted &&
            Clock::now() - start >=
            std::chrono::seconds(3)) {

            struct sched_param p{};

            int policy = sched_getscheduler(child);

            if (policy >= 0 &&
                (policy & ~SCHED_RESET_ON_FORK)
                    != SCHED_OTHER) {

                if (sched_setscheduler(
                    child, SCHED_OTHER, &p
                ) == 0) {
                    dprintf(STDERR_FILENO,
                        "[RT] WATCHDOG: demoted\n");
                } else {
                    kill(child, SIGKILL);

                    dprintf(STDERR_FILENO,
                        "[RT] WATCHDOG: terminated\n");
                }
            }

            demoted = true;
        }

        usleep(1000);
    }

    if (WIFEXITED(status))
        return WEXITSTATUS(status);

    if (WIFSIGNALED(status))
        return 128 + WTERMSIG(status);

    return 125;
}
