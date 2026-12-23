// Owner: Farooq, 242751

#include "executor.hpp"
#include "../common/signals.hpp"
#include "../common/ipc.hpp"

#include <unistd.h>
#include <fcntl.h>
#include <poll.h>
#include <sys/wait.h>
#include <pthread.h>
#include <semaphore.h>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <array>
#include <atomic>
#include <chrono>
#include <deque>
#include <iostream>
#include <string>
#include <vector>

volatile sig_atomic_t interruptRequested = 0;
volatile sig_atomic_t shutdownRequested = 0;
volatile sig_atomic_t timeoutRequested = 0;

static void signalHandler(int number) {
    if (number == SIGINT)
        interruptRequested = 1;
    else if (number == SIGALRM)
        timeoutRequested = 1;
    else if (number == SIGTERM)
        shutdownRequested = 1;
}

void installExecutorSignals() {
    signals::install(SIGINT, signalHandler);
    signals::install(SIGTERM, signalHandler);
    signals::install(SIGALRM, signalHandler);
    ipc::ignoreSigpipe();
}

static bool createPipe(int* fd) {
    if (pipe(fd) == -1) {
        perror("pipe");
        return false;
    }

    if (fcntl(fd[0], F_SETFD, FD_CLOEXEC) == -1 ||
        fcntl(fd[1], F_SETFD, FD_CLOEXEC) == -1) {

        close(fd[0]);
        close(fd[1]);
        fd[0] = fd[1] = -1;
        return false;
    }

    return true;
}

static void closeFd(int& fd) {
    if (fd >= 0) {
        close(fd);
        fd = -1;
    }
}

struct OutputChunk {
    bool error;
    std::string data;
};

struct OutputQueue {
    int out = -1;
    int err = -1;

    pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;
    sem_t slots;

    std::deque<OutputChunk> queue;

    std::atomic<bool> done{false};
    std::atomic<bool> stop{false};
};

static void enqueue(
    OutputQueue* queue,
    bool error,
    const char* bytes,
    size_t length
) {
    while (sem_wait(&queue->slots) == -1) {
        if (errno != EINTR)
            return;
    }

    pthread_mutex_lock(&queue->mutex);

    queue->queue.push_back({
        error,
        std::string(bytes, length)
    });

    pthread_mutex_unlock(&queue->mutex);
}

static void drainOutput(OutputQueue& queue) {
    while (true) {
        pthread_mutex_lock(&queue.mutex);

        if (queue.queue.empty()) {
            pthread_mutex_unlock(&queue.mutex);
            break;
        }

        OutputChunk item = std::move(queue.queue.front());
        queue.queue.pop_front();

        pthread_mutex_unlock(&queue.mutex);

        sem_post(&queue.slots);

        auto& stream = item.error
            ? std::cerr
            : std::cout;

        stream.write(item.data.data(), item.data.size());
        stream.flush();
    }
}

static void* outputReader(void* argument) {
    auto* queue = static_cast<OutputQueue*>(argument);

    struct pollfd fds[2] = {
        {queue->out, POLLIN, 0},
        {queue->err, POLLIN, 0}
    };

    char buffer[4096];

    while (!queue->stop.load() &&
           (fds[0].fd >= 0 || fds[1].fd >= 0)) {

        int ready = poll(fds, 2, 100);

        if (ready == -1) {
            if (errno == EINTR)
                continue;
            break;
        }

        for (int i = 0; i < 2; ++i) {
            if (fds[i].fd < 0)
                continue;

            if (fds[i].revents & (POLLIN | POLLHUP | POLLERR)) {
                ssize_t n = read(
                    fds[i].fd, buffer, sizeof(buffer)
                );

                if (n > 0) {
                    enqueue(
                        queue, i == 1,
                        buffer, static_cast<size_t>(n)
                    );
                } else if (n == 0 ||
                           (n < 0 && errno != EINTR)) {
                    close(fds[i].fd);
                    fds[i].fd = -1;
                }
            }
        }
    }

    for (auto& fd : fds) {
        if (fd.fd >= 0)
            close(fd.fd);
    }

    queue->done.store(true);

    return nullptr;
}

static bool startReader(OutputQueue& queue) {
    pthread_attr_t attributes;

    if (pthread_attr_init(&attributes) != 0)
        return false;

    if (pthread_attr_setdetachstate(
            &attributes, PTHREAD_CREATE_DETACHED) != 0) {
        pthread_attr_destroy(&attributes);
        return false;
    }

    sigset_t blocked, previous;

    sigemptyset(&blocked);
    sigaddset(&blocked, SIGINT);
    sigaddset(&blocked, SIGTERM);
    sigaddset(&blocked, SIGALRM);

    if (pthread_sigmask(
            SIG_BLOCK, &blocked, &previous) != 0) {
        pthread_attr_destroy(&attributes);
        return false;
    }

    pthread_t thread;

    int rc = pthread_create(
        &thread, &attributes,
        outputReader, &queue
    );

    pthread_sigmask(SIG_SETMASK, &previous, nullptr);
    pthread_attr_destroy(&attributes);

    if (rc != 0) {
        std::cerr << "pthread_create: "
                  << strerror(rc) << '\n';
        return false;
    }

    return true;
}

static void childError(const char* message, int code) {
    write(STDERR_FILENO, message, strlen(message));
    _exit(code);
}

static void connectFd(int source, int target) {
    if (dup2(source, target) == -1)
        childError("dup2 failed\n", 126);
}

static void redirectFile(
    const std::string& name,
    int target,
    int flags
) {
    if (name.empty())
        return;

    int fd = open(name.c_str(), flags, 0666);

    if (fd == -1)
        childError("Cannot open redirection file\n", 126);

    connectFd(fd, target);

    if (fd != target)
        close(fd);
}

static int exitCode(int status) {
    if (WIFEXITED(status))
        return WEXITSTATUS(status);

    if (WIFSIGNALED(status))
        return 128 + WTERMSIG(status);

    return 125;
}

int executePipeline(
    const Pipeline& pipeline,
    const std::function<void()>& processEvents
) {
    using Clock = std::chrono::steady_clock;

    auto started = Clock::now();

    const size_t n = pipeline.stages.size();

    if (n == 0)
        return 0;

    if (shutdownRequested)
        return 130;

    interruptRequested = 0;
    timeoutRequested = 0;

    std::vector<std::array<int, 2>> links(
        n - 1, std::array<int, 2>{-1, -1}
    );

    int out[2] = {-1, -1};
    int err[2] = {-1, -1};
    int gate[2] = {-1, -1};

    int nullFd = -1;

    auto closeAll = [&]() {
        for (auto& link : links) {
            closeFd(link[0]);
            closeFd(link[1]);
        }

        closeFd(out[0]);
        closeFd(out[1]);
        closeFd(err[0]);
        closeFd(err[1]);
        closeFd(gate[0]);
        closeFd(gate[1]);
        closeFd(nullFd);
    };

    for (auto& link : links) {
        if (!createPipe(link.data())) {
            closeAll();
            return 125;
        }
    }

    if (!createPipe(out) ||
        !createPipe(err) ||
        !createPipe(gate)) {
        closeAll();
        return 125;
    }

    nullFd = open("/dev/null", O_RDONLY | O_CLOEXEC);

    if (nullFd == -1) {
        closeAll();
        return 125;
    }

    OutputQueue queue;

    if (sem_init(&queue.slots, 0, 64) == -1) {
        closeAll();
        pthread_mutex_destroy(&queue.mutex);
        return 125;
    }

    std::vector<std::vector<char*>> argv(n);

    for (size_t i = 0; i < n; ++i) {
        for (const auto& arg : pipeline.stages[i].args)
            argv[i].push_back(
                const_cast<char*>(arg.c_str())
            );

        argv[i].push_back(nullptr);
    }

    std::vector<pid_t> children;
    std::vector<int> statuses(n, 125);
    std::vector<bool> reaped(n, false);

    pid_t pgid = 0;
    bool launchFailed = false;

    for (size_t i = 0; i < n; ++i) {
        pid_t pid = fork();

        if (pid == -1) {
            perror("fork");
            launchFailed = true;
            break;
        }

        if (pid == 0) {
            if (setpgid(0, pgid) == -1)
                _exit(126);

            signals::resetChildSignals();

            close(gate[1]);

            char unused;

            ssize_t result;

            do {
                result = read(gate[0], &unused, 1);
            } while (result == -1 && errno == EINTR);

            close(gate[0]);

            if (result < 0)
                _exit(126);

            connectFd(
                i == 0 ? nullFd : links[i - 1][0],
                STDIN_FILENO
            );

            connectFd(
                i + 1 == n ? out[1] : links[i][1],
                STDOUT_FILENO
            );

            connectFd(err[1], STDERR_FILENO);

            for (auto& link : links) {
                close(link[0]);
                close(link[1]);
            }

            close(out[0]);
            close(out[1]);
            close(err[0]);
            close(err[1]);
            close(nullFd);

            const Command& command = pipeline.stages[i];

            redirectFile(command.input, STDIN_FILENO, O_RDONLY);

            redirectFile(
                command.output,
                STDOUT_FILENO,
                O_WRONLY | O_CREAT |
                (command.append ? O_APPEND : O_TRUNC)
            );

            execvp(argv[i][0], argv[i].data());

            int error = errno;

            childError(
                error == ENOENT
                    ? "Command not found\n"
                    : "Cannot execute command\n",
                error == ENOENT ? 127 : 126
            );
        }

        if (pgid == 0)
            pgid = pid;

        children.push_back(pid);

        if (setpgid(pid, pgid) == -1 &&
            errno != EACCES) {
            perror("setpgid");
            launchFailed = true;
            break;
        }

        std::cerr << "@STAGE|"
                  << i + 1 << '|'
                  << pid << '|'
                  << pgid << "|RUNNING|"
                  << ipc::encode(pipeline.stages[i].args[0])
                  << std::endl;
    }

    for (auto& link : links) {
        closeFd(link[0]);
        closeFd(link[1]);
    }

    closeFd(out[1]);
    closeFd(err[1]);
    closeFd(nullFd);
    closeFd(gate[0]);

    queue.out = out[0];
    queue.err = err[0];

    if (!launchFailed && startReader(queue)) {
        out[0] = -1;
        err[0] = -1;
    } else {
        launchFailed = true;
        closeFd(out[0]);
        closeFd(err[0]);
        queue.done.store(true);
    }

    if (launchFailed) {
        if (pgid > 0)
            kill(-pgid, SIGKILL);

        for (pid_t pid : children)
            kill(pid, SIGKILL);
    }

    // Release all pipeline stages after the group is formed.
    closeFd(gate[1]);

    if (pipeline.timeout > 0 && !launchFailed)
        alarm(pipeline.timeout);

    bool cancelled = false;
    bool timedOut = false;
    bool escalated = false;

    size_t remaining = children.size();

    auto cancelTime = Clock::now();
    auto finishedTime = Clock::now();

    if (remaining == 0)
        finishedTime = Clock::now();

    while (remaining > 0 || !queue.done.load()) {
        drainOutput(queue);
        processEvents();

        if (!cancelled &&
            (interruptRequested ||
             shutdownRequested ||
             timeoutRequested)) {

            cancelled = true;
            timedOut = timeoutRequested != 0;
            cancelTime = Clock::now();

            if (pgid > 0) {
                kill(
                    -pgid,
                    interruptRequested &&
                    !shutdownRequested &&
                    !timedOut
                        ? SIGINT
                        : SIGTERM
                );
            }
        }

        if (cancelled && !escalated &&
            Clock::now() - cancelTime >
                std::chrono::milliseconds(300)) {

            if (pgid > 0)
                kill(-pgid, SIGKILL);

            escalated = true;
        }

        for (size_t i = 0; i < children.size(); ++i) {
            if (reaped[i])
                continue;

            int status = 0;

            pid_t result = waitpid(
                children[i], &status, WNOHANG
            );

            if (result == children[i] ||
                (result == -1 && errno == ECHILD)) {

                reaped[i] = true;
                --remaining;

                statuses[i] =
                    result > 0 ? exitCode(status) : 125;

                std::cerr << "@REAPED|"
                          << children[i] << '|'
                          << statuses[i] << std::endl;

                if (remaining == 0)
                    finishedTime = Clock::now();
            }
        }

        if (remaining == 0 &&
            !queue.done.load() &&
            Clock::now() - finishedTime >
                std::chrono::seconds(2)) {

            // Handle descendants that retain inherited output FDs.
            if (pgid > 0)
                kill(-pgid, SIGKILL);

            queue.stop.store(true);
        }

        usleep(10000);
    }

    // Ensure cancellation also cleans up remaining group members.
    if (cancelled && pgid > 0)
        kill(-pgid, SIGKILL);

    alarm(0);

    drainOutput(queue);

    sem_destroy(&queue.slots);
    pthread_mutex_destroy(&queue.mutex);

    int result = launchFailed ? 125 : statuses.back();

    if (timedOut) {
        result = 124;
        std::cerr << "[TIMEOUT] Pipeline terminated\n";
    } else if (cancelled) {
        result = 130;
        std::cerr << "[INTERRUPTED] Foreground group terminated\n";
    }

    interruptRequested = 0;
    timeoutRequested = 0;

    auto elapsed = std::chrono::duration_cast<
        std::chrono::milliseconds
    >(Clock::now() - started).count();

    std::cerr << "@EXIT|"
              << result << '|'
              << elapsed << std::endl;

    return result;
}
