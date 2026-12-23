// Owner: Farooq, 242751
#pragma once

#include <pthread.h>
#include <semaphore.h>
#include <deque>
#include <string>

class History {
private:
    pthread_t thread_{};

    pthread_mutex_t mutex_ = PTHREAD_MUTEX_INITIALIZER;

    sem_t pending_;

    std::deque<std::string> queue_;

    std::string path_;

    bool stopping_ = false;
    bool ready_ = false;
    bool semaphoreReady_ = false;

    static void* worker(void* argument);

public:
    explicit History(const std::string& path);
    ~History();

    History(const History&) = delete;
    History& operator=(const History&) = delete;

    void add(const std::string& command, int exitCode, long long ms);
};
