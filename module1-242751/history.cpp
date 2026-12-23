// Owner: Farooq, 242751

#include "history.hpp"
#include "../common/ipc.hpp"

#include <unistd.h>
#include <fcntl.h>
#include <signal.h>
#include <cerrno>
#include <ctime>
#include <iostream>

History::History(const std::string& path)
    : path_(path) {

    if (sem_init(&pending_, 0, 0) == -1)
        return;

    semaphoreReady_ = true;

    sigset_t blocked, previous;

    sigemptyset(&blocked);
    sigaddset(&blocked, SIGINT);
    sigaddset(&blocked, SIGTERM);
    sigaddset(&blocked, SIGALRM);

    if (pthread_sigmask(
            SIG_BLOCK, &blocked, &previous) != 0)
        return;

    if (pthread_create(
            &thread_, nullptr, worker, this) == 0)
        ready_ = true;

    pthread_sigmask(SIG_SETMASK, &previous, nullptr);
}

History::~History() {
    if (ready_) {
        pthread_mutex_lock(&mutex_);
        stopping_ = true;
        pthread_mutex_unlock(&mutex_);

        sem_post(&pending_);

        pthread_join(thread_, nullptr);
    }

    if (semaphoreReady_)
        sem_destroy(&pending_);

    pthread_mutex_destroy(&mutex_);
}

void History::add(
    const std::string& command,
    int exitCode,
    long long ms
) {
    if (!ready_)
        return;

    std::string line =
        std::to_string(std::time(nullptr)) + "|" +
        std::to_string(exitCode) + "|" +
        std::to_string(ms) + "|" +
        ipc::encode(command) + "\n";

    pthread_mutex_lock(&mutex_);

    queue_.push_back(line);

    pthread_mutex_unlock(&mutex_);

    sem_post(&pending_);
}

void* History::worker(void* argument) {
    auto* history = static_cast<History*>(argument);

    int fd = open(
        history->path_.c_str(),
        O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC,
        0600
    );

    if (fd == -1)
        std::cerr << "[History] Cannot open history file\n";

    while (true) {
        while (sem_wait(&history->pending_) == -1) {
            if (errno != EINTR) {
                if (fd >= 0)
                    close(fd);
                return nullptr;
            }
        }

        pthread_mutex_lock(&history->mutex_);

        if (history->queue_.empty()) {
            bool finished = history->stopping_;

            pthread_mutex_unlock(&history->mutex_);

            if (finished)
                break;

            continue;
        }

        std::string line = history->queue_.front();

        history->queue_.pop_front();

        pthread_mutex_unlock(&history->mutex_);

        if (fd >= 0) {
            size_t offset = 0;

            while (offset < line.size()) {
                ssize_t count = write(
                    fd, line.data() + offset,
                    line.size() - offset
                );

                if (count > 0)
                    offset += static_cast<size_t>(count);
                else if (count < 0 && errno == EINTR)
                    continue;
                else
                    break;
            }
        }
    }

    if (fd >= 0)
        close(fd);

    return nullptr;
}
