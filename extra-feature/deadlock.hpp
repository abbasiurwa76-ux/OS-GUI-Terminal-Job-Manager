// Owner: Urwa Imran, 242703
#pragma once

#include <pthread.h>
#include <semaphore.h>
#include <unistd.h>
#include <cerrno>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace deadlock {

class WaitGraph {
private:
    pthread_mutex_t lock_ = PTHREAD_MUTEX_INITIALIZER;

    std::map<std::string, std::string> owners_;
    std::map<std::string, std::string> waiting_;

public:
    WaitGraph() = default;

    WaitGraph(const WaitGraph&) = delete;
    WaitGraph& operator=(const WaitGraph&) = delete;

    ~WaitGraph() {
        pthread_mutex_destroy(&lock_);
    }

    void own(
        const std::string& thread,
        const std::string& resource
    ) {
        pthread_mutex_lock(&lock_);

        owners_[resource] = thread;
        waiting_.erase(thread);

        pthread_mutex_unlock(&lock_);
    }

    void wait(
        const std::string& thread,
        const std::string& resource
    ) {
        pthread_mutex_lock(&lock_);

        waiting_[thread] = resource;

        pthread_mutex_unlock(&lock_);
    }

    void cancel(const std::string& thread) {
        pthread_mutex_lock(&lock_);

        waiting_.erase(thread);

        pthread_mutex_unlock(&lock_);
    }

    void release(
        const std::string& thread,
        const std::string& resource
    ) {
        pthread_mutex_lock(&lock_);

        auto it = owners_.find(resource);

        if (it != owners_.end() &&
            it->second == thread)
            owners_.erase(it);

        pthread_mutex_unlock(&lock_);
    }

    std::map<std::string, std::string> edges() {
        pthread_mutex_lock(&lock_);

        std::map<std::string, std::string> result;

        for (const auto& [thread, resource] : waiting_) {
            auto owner = owners_.find(resource);

            if (owner != owners_.end())
                result[thread] = owner->second;
        }

        pthread_mutex_unlock(&lock_);

        return result;
    }

    std::string describe() {
        auto graph = edges();

        if (graph.empty())
            return "No wait-for edges";

        std::ostringstream out;

        for (const auto& [from, to] : graph)
            out << from << " -> " << to << "; ";

        return out.str();
    }

    std::string detectCycle() {
        auto graph = edges();

        for (const auto& [start, target] : graph) {
            (void)target;

            std::vector<std::string> path;
            std::map<std::string, size_t> visited;

            std::string current = start;

            while (graph.count(current)) {
                if (visited.count(current)) {
                    std::ostringstream cycle;

                    for (size_t i = visited[current];
                         i < path.size(); ++i) {

                        cycle << path[i] << " -> ";
                    }

                    cycle << current;

                    return cycle.str();
                }

                visited[current] = path.size();
                path.push_back(current);

                current = graph.at(current);
            }
        }

        return "";
    }
};

struct Demo {
    pthread_mutex_t resourceMutex =
        PTHREAD_MUTEX_INITIALIZER;

    sem_t resourceSemaphore;
    sem_t ready;
    sem_t go;
    sem_t cancelB;

    WaitGraph graph;
};

inline void waitSem(sem_t* semaphore) {
    while (sem_wait(semaphore) < 0 &&
           errno == EINTR) {}
}

inline void* threadA(void* argument) {
    auto& d = *static_cast<Demo*>(argument);

    pthread_mutex_lock(&d.resourceMutex);

    d.graph.own("Thread A", "Mutex M");

    sem_post(&d.ready);
    waitSem(&d.go);

    d.graph.wait("Thread A", "Semaphore S");

    while (sem_trywait(&d.resourceSemaphore) != 0)
        usleep(1000);

    d.graph.own("Thread A", "Semaphore S");

    d.graph.release("Thread A", "Semaphore S");
    sem_post(&d.resourceSemaphore);

    d.graph.release("Thread A", "Mutex M");
    pthread_mutex_unlock(&d.resourceMutex);

    return nullptr;
}

inline void* threadB(void* argument) {
    auto& d = *static_cast<Demo*>(argument);

    waitSem(&d.resourceSemaphore);

    d.graph.own("Thread B", "Semaphore S");

    sem_post(&d.ready);
    waitSem(&d.go);

    d.graph.wait("Thread B", "Mutex M");

    bool acquired = false;

    while (true) {
        if (sem_trywait(&d.cancelB) == 0)
            break;

        if (pthread_mutex_trylock(
                &d.resourceMutex) == 0) {

            acquired = true;

            d.graph.own("Thread B", "Mutex M");

            break;
        }

        usleep(1000);
    }

    d.graph.cancel("Thread B");

    if (acquired) {
        d.graph.release("Thread B", "Mutex M");
        pthread_mutex_unlock(&d.resourceMutex);
    }

    d.graph.release("Thread B", "Semaphore S");

    sem_post(&d.resourceSemaphore);

    return nullptr;
}

inline std::vector<std::string> runDemo() {
    Demo d;

    std::vector<std::string> messages;

    sem_init(&d.resourceSemaphore, 0, 1);
    sem_init(&d.ready, 0, 0);
    sem_init(&d.go, 0, 0);
    sem_init(&d.cancelB, 0, 0);

    pthread_t a{}, b{};

    bool aStarted =
        pthread_create(&a, nullptr, threadA, &d) == 0;

    bool bStarted =
        aStarted &&
        pthread_create(&b, nullptr, threadB, &d) == 0;

    if (aStarted && bStarted) {
        waitSem(&d.ready);
        waitSem(&d.ready);

        sem_post(&d.go);
        sem_post(&d.go);

        messages.push_back(
            "A owns Mutex M; B owns Semaphore S"
        );

        std::string cycle;

        for (int i = 0; i < 2000; ++i) {
            cycle = d.graph.detectCycle();

            if (!cycle.empty())
                break;

            usleep(1000);
        }

        messages.push_back(
            "Wait-for graph: " + d.graph.describe()
        );

        if (!cycle.empty()) {
            messages.push_back(
                "DEADLOCK DETECTED: " + cycle
            );
        } else {
            messages.push_back(
                "FAIL: Expected cycle not detected"
            );
        }

        messages.push_back(
            "Recovery: Thread B releases Semaphore S"
        );

        sem_post(&d.cancelB);

        pthread_join(a, nullptr);
        pthread_join(b, nullptr);

        if (!cycle.empty() &&
            d.graph.detectCycle().empty()) {
            messages.push_back(
                "PASS: Deadlock resolved; both threads joined"
            );
        }
    } else {
        messages.push_back(
            "ERROR: Could not create both threads"
        );

        if (aStarted) {
            sem_post(&d.go);
            pthread_join(a, nullptr);
        }
    }

    sem_destroy(&d.resourceSemaphore);
    sem_destroy(&d.ready);
    sem_destroy(&d.go);
    sem_destroy(&d.cancelB);

    pthread_mutex_destroy(&d.resourceMutex);

    return messages;
}

}
