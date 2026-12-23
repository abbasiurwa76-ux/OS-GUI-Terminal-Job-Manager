// Owner: Muhammad Farooq, 242751
#pragma once

#include <pthread.h>
#include <semaphore.h>
#include <dirent.h>
#include <unistd.h>
#include <cerrno>
#include <algorithm>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>
#include <utility>

namespace system_monitor {

struct Zombie {
    int pid = 0;
    std::string name;
};

struct Snapshot {
    unsigned long long generation = 0;

    double cpu = 0;
    double memory = 0;

    bool cpuValid = false;
    bool memoryValid = false;
    bool processesValid = false;

    unsigned long long ramTotal = 0;
    unsigned long long ramUsed = 0;

    int processes = 0;
    int running = 0;
    int sleeping = 0;
    int stopped = 0;
    int zombies = 0;
    int other = 0;

    std::vector<Zombie> zombieList;
};

class Monitor {
private:
    pthread_t thread_{};

    pthread_mutex_t mutex_ =
        PTHREAD_MUTEX_INITIALIZER;

    sem_t stopSignal_;

    bool semaphoreReady_ = false;
    bool started_ = false;

    Snapshot current_;

    unsigned long long previousTotal_ = 0;
    unsigned long long previousIdle_ = 0;
    unsigned long long generation_ = 0;

    bool previousValid_ = false;

    void readCpu(Snapshot& s) {
        std::ifstream file("/proc/stat");

        std::string name;

        unsigned long long user=0, nice=0;
        unsigned long long system=0, idle=0;
        unsigned long long iowait=0, irq=0;
        unsigned long long softirq=0, steal=0;

        if (!(file >> name >> user >> nice
                  >> system >> idle >> iowait
                  >> irq >> softirq >> steal))
            return;

        unsigned long long total =
            user + nice + system + idle +
            iowait + irq + softirq + steal;

        unsigned long long idleTotal =
            idle + iowait;

        if (previousValid_ &&
            total > previousTotal_ &&
            idleTotal >= previousIdle_) {

            auto totalDelta =
                total - previousTotal_;

            auto idleDelta =
                idleTotal - previousIdle_;

            s.cpu = std::clamp(
                100.0 *
                (1.0 - static_cast<double>(idleDelta)
                       / totalDelta),
                0.0,
                100.0
            );

            s.cpuValid = true;
        }

        previousTotal_ = total;
        previousIdle_ = idleTotal;
        previousValid_ = true;
    }

    void readMemory(Snapshot& s) {
        std::ifstream file("/proc/meminfo");

        std::string line;
        unsigned long long total = 0;
        unsigned long long available = 0;
        bool foundAvailable = false;

        while (std::getline(file, line)) {
            std::istringstream in(line);

            std::string key;
            unsigned long long value = 0;

            if (!(in >> key >> value))
                continue;

            if (key == "MemTotal:")
                total = value;

            if (key == "MemAvailable:") {
                available = value;
                foundAvailable = true;
            }
        }

        if (total == 0 || !foundAvailable)
            return;

        available = std::min(total, available);

        s.ramTotal = total;
        s.ramUsed = total - available;

        s.memory =
            100.0 * s.ramUsed / s.ramTotal;

        s.memoryValid = true;
    }

    void readProcesses(Snapshot& s) {
        DIR* directory = opendir("/proc");

        if (!directory)
            return;

        while (dirent* entry = readdir(directory)) {
            std::string pid = entry->d_name;

            if (pid.empty() ||
                !std::all_of(
                    pid.begin(), pid.end(),
                    [](unsigned char c) {
                        return c >= '0' && c <= '9';
                    }))
                continue;

            std::ifstream file(
                "/proc/" + pid + "/stat"
            );

            std::string line;

            if (!std::getline(file, line))
                continue;

            auto first = line.find('(');
            auto last = line.rfind(')');

            if (first == std::string::npos ||
                last == std::string::npos ||
                last <= first ||
                last + 2 >= line.size())
                continue;

            char state = line[last + 2];

            std::string name = line.substr(
                first + 1,
                last - first - 1
            );

            ++s.processes;

            switch (state) {
                case 'R':
                    ++s.running;
                    break;

                case 'S':
                case 'D':
                case 'I':
                    ++s.sleeping;
                    break;

                case 'T':
                case 't':
                    ++s.stopped;
                    break;

                case 'Z':
                    ++s.zombies;

                    if (s.zombieList.size() < 50) {
                        try {
                            s.zombieList.push_back({
                                std::stoi(pid),
                                name
                            });
                        } catch (...) {}
                    }

                    break;

                default:
                    ++s.other;
                    break;
            }
        }

        closedir(directory);

        s.processesValid = true;
    }

    static void* worker(void* argument) {
        auto* monitor =
            static_cast<Monitor*>(argument);

        while (true) {
            Snapshot next;

            monitor->readCpu(next);
            monitor->readMemory(next);
            monitor->readProcesses(next);

            next.generation =
                ++monitor->generation_;

            pthread_mutex_lock(
                &monitor->mutex_
            );

            monitor->current_ =
                std::move(next);

            pthread_mutex_unlock(
                &monitor->mutex_
            );

            timespec deadline{};

            clock_gettime(
                CLOCK_REALTIME,
                &deadline
            );

            ++deadline.tv_sec;

            int result;

            do {
                result = sem_timedwait(
                    &monitor->stopSignal_,
                    &deadline
                );
            } while (
                result < 0 &&
                errno == EINTR
            );

            if (result == 0)
                break;

            if (errno != ETIMEDOUT)
                break;
        }

        return nullptr;
    }

public:
    Monitor() {
        if (sem_init(&stopSignal_, 0, 0) != 0)
            return;

        semaphoreReady_ = true;

        started_ = pthread_create(
            &thread_,
            nullptr,
            worker,
            this
        ) == 0;
    }

    Monitor(const Monitor&) = delete;
    Monitor& operator=(const Monitor&) = delete;

    bool started() const {
        return started_;
    }

    Snapshot snapshot() {
        pthread_mutex_lock(&mutex_);

        Snapshot result = current_;

        pthread_mutex_unlock(&mutex_);

        return result;
    }

    ~Monitor() {
        if (started_) {
            sem_post(&stopSignal_);
            pthread_join(thread_, nullptr);
        }

        if (semaphoreReady_)
            sem_destroy(&stopSignal_);

        pthread_mutex_destroy(&mutex_);
    }
};

}
