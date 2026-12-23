// Owner: Farooq, 242751

#include "parser.hpp"
#include "executor.hpp"
#include "history.hpp"
#include "batch_scheduler.hpp"

#include "../common/ipc.hpp"
#include "../common/protocol.hpp"

#include <unistd.h>
#include <poll.h>
#include <cstdlib>
#include <cerrno>
#include <cstdio>
#include <chrono>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

static ipc::FifoReader statusReader;
static ipc::FifoReader notifyReader;

static bool quit = false;

static std::string workingDirectory() {
    char* cwd = getcwd(nullptr, 0);

    if (!cwd)
        throw std::runtime_error("Cannot find current directory");

    std::string result(cwd);

    free(cwd);

    return result;
}

static std::string projectRoot() {
    const char* root = getenv("GTJM_ROOT");

    if (root)
        return root;

    const char* home = getenv("HOME");

    return home
        ? std::string(home) + "/GTJM"
        : workingDirectory();
}

static void processEvents() {
    for (const auto& message : statusReader.readMessages()) {
        std::cerr << "[JOB] " << message << std::endl;
    }

    for (const auto& message : notifyReader.readMessages()) {
        std::cerr << "[SCHEDULE] " << message << std::endl;
    }
}

static void showHelp() {
    std::cout
        << "\nGTJM Command Executor\n"
        << "---------------------\n"
        << "ls -l                      Run command\n"
        << "ls | grep cpp              Pipeline\n"
        << "echo hello > file.txt      Redirect output\n"
        << "cat < file.txt             Redirect input\n"
        << "echo hello >> file.txt     Append output\n"
        << "pwd ; date                 Sequential commands\n"
        << "true && echo success       Conditional execution\n"
        << "sleep 60 &                 Submit background job\n"
        << "timeout 3 sleep 100        Limit execution time\n"
        << "at +1m echo hello          Submit one-shot schedule\n"
        << "crontab */2 * * * * date   Submit cron schedule\n"
        << "batch filename.sh          Execute command file\n"
        << "batch sjf filename.sh      SJF scheduled batch\n"
        << "batch mlfq filename.sh     MLFQ scheduled batch\n"
        << "cd directory               Change working directory\n"
        << "pwd                        Current directory\n"
        << "help                       Show this help\n"
        << "exit                       Exit terminal\n\n";
}

static int runLine(
    const std::string& raw,
    History& history,
    unsigned depth = 0
);

static int runBatch(
    const std::string& filename,
    History& history,
    unsigned depth
) {
    if (depth >= 8) {
        std::cerr << "[ERROR] Batch nesting limit reached\n";
        return 2;
    }

    std::ifstream file(filename);

    if (!file) {
        std::cerr << "[ERROR] Cannot open batch file: "
                  << filename << '\n';

        return 1;
    }

    std::string line;
    int result = 0;

    while (!shutdownRequested && !quit &&
           std::getline(file, line)) {

        result = runLine(line, history, depth + 1);

        if (result == 130)
            break;

        processEvents();
    }

    return result;
}

static int submitSchedule(
    const std::string& line,
    const std::vector<Token>& tokens
) {
    std::string when;
    size_t commandIndex = 0;

    if (tokens[0].text == "at") {
        if (tokens.size() < 3)
            throw std::runtime_error(
                "Usage: at +1m command"
            );

        when = tokens[1].text;
        commandIndex = 2;

    } else {
        if (tokens.size() < 7)
            throw std::runtime_error(
                "Usage: crontab MIN HOUR DOM MONTH DOW command"
            );

        for (size_t i = 1; i <= 5; ++i) {
            if (i > 1)
                when += " ";

            when += tokens[i].text;
        }

        commandIndex = 6;
    }

    std::string command = trim(
        line.substr(
            tokens[commandIndex].begin,
            tokens.back().end - tokens[commandIndex].begin
        )
    );

    if (!ipc::sendMessage(
            ipc::SCHED,
            protocol::schedule(when, command))) {

        std::cerr << "[ERROR] Scheduler unavailable\n";

        return 1;
    }

    std::cout << "[SCHEDULE] Request sent: "
              << when << " -> " << command << '\n';

    return 0;
}

static int runLineImpl(
    const std::string& line,
    History& history,
    unsigned depth
) {
    auto tokens = tokenize(line);

    if (tokens.empty())
        return 0;

    if (!tokens.front().op &&
        (tokens.front().text == "at" ||
         tokens.front().text == "crontab")) {

        return submitSchedule(line, tokens);
    }

    ParsedLine parsed = parse(line);

    if (parsed.background) {
        if (parsed.pipelines.empty())
            return 2;

        std::string command =
            trim(line.substr(0, tokens.back().begin));

        int timeout = static_cast<int>(
            parsed.pipelines.front().timeout
        );

        if (timeout > 0) {
            if (parsed.pipelines.size() != 1)
                throw std::runtime_error(
                    "Background timeout requires one pipeline"
                );

            command = trim(line.substr(
                tokens[2].begin,
                tokens.back().begin - tokens[2].begin
            ));
        }

        bool sent = ipc::sendMessage(
            ipc::JOBS,
            protocol::job(
                command,
                workingDirectory(),
                timeout
            )
        );

        if (!sent) {
            std::cerr << "[ERROR] Job Manager unavailable\n";
            return 1;
        }

        std::cout << "[BACKGROUND] Request sent: "
                  << command << '\n';

        return 0;
    }

    int result = 0;

    for (const auto& pipeline : parsed.pipelines) {
        if (shutdownRequested || quit)
            break;

        if (pipeline.conditional && result != 0)
            continue;

        if (pipeline.stages.size() == 1) {
            const Command& cmd = pipeline.stages.front();
            const auto& args = cmd.args;

            bool simple = cmd.input.empty() &&
                          cmd.output.empty() &&
                          pipeline.timeout == 0;

            if (simple && args[0] == "exit") {
                quit = true;
                return 0;
            }

            if (simple && args[0] == "help") {
                showHelp();
                result = 0;
                continue;
            }

            if (simple && args[0] == "cd") {
                const char* target = args.size() > 1
                    ? args[1].c_str()
                    : getenv("HOME");

                if (args.size() > 2) {
                    std::cerr << "Usage: cd directory\n";
                    result = 2;
                } else if (!target || chdir(target) == -1) {
                    perror("cd");
                    result = 1;
                } else {
                    result = 0;
                }

                continue;
            }

            if (simple && args[0] == "batch") {
                if (args.size() == 3 && (args[1] == "sjf" || args[1] == "mlfq")) {
                    result = runScheduledBatch(args[2], args[1], history, projectRoot(), processEvents);
                } else if (args.size() != 2) {
                    std::cerr << "Usage: batch [sjf|mlfq] filename.sh\n";
                    result = 2;
                } else {
                    result = runBatch(args[1], history, depth);
                }

                if (result == 130)
                    break;

                continue;
            }
        }

        result = executePipeline(pipeline, processEvents);

        if (result == 130)
            break;
    }

    return result;
}

static int runLine(
    const std::string& raw,
    History& history,
    unsigned depth
) {
    std::string line = trim(raw);

    if (line.empty() || line[0] == '#')
        return 0;

    auto started = std::chrono::steady_clock::now();

    int result = 0;

    try {
        result = runLineImpl(line, history, depth);
    } catch (const std::exception& error) {
        std::cerr << "[ERROR] " << error.what() << '\n';
        result = 2;
    }

    long long elapsed =
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - started
        ).count();

    history.add(line, result, elapsed);

    std::cout.flush();
    std::cerr.flush();

    return result;
}

static void prompt() {
    try {
        std::cout << "\033[1;34mgtjm:"
                  << workingDirectory()
                  << "$ \033[0m" << std::flush;

    } catch (...) {
        std::cout << "gtjm$ " << std::flush;
    }
}

static int stubMode() {
    ipc::FifoReader jobs;
    ipc::FifoReader schedules;

    if (!jobs.open(ipc::JOBS) ||
        !schedules.open(ipc::SCHED)) {
        std::cerr << "Cannot open stub FIFOs\n";
        return 1;
    }

    std::cout << "STUB READY" << std::endl;

    while (!shutdownRequested && !interruptRequested) {
        for (const auto& message : jobs.readMessages())
            std::cout << "[STUB JOB] "
                      << message << std::endl;

        for (const auto& message : schedules.readMessages())
            std::cout << "[STUB SCHEDULE] "
                      << message << std::endl;

        usleep(50000);
    }

    return 0;
}

int main(int argc, char** argv) {
    installExecutorSignals();

    bool standalone = true;
    bool stub = false;

    if (argc > 1) {
        std::string mode = argv[1];

        if (mode == "--engine")
            standalone = false;
        else if (mode == "--stub")
            stub = true;
        else if (mode != "--standalone") {
            std::cerr
                << "Usage: gtjm-exec "
                << "[--standalone|--engine|--stub]\n";

            return 2;
        }
    }

    if (!ipc::initialize()) {
        std::cerr << "Cannot initialize IPC\n";
        return 1;
    }

    if (stub)
        return stubMode();

    if (!statusReader.open(ipc::STATUS) ||
        !notifyReader.open(ipc::NOTIFY)) {

        std::cerr << "Cannot open event FIFOs\n";

        statusReader.close();
        notifyReader.close();

        if (standalone)
            ipc::cleanup();

        return 1;
    }

    {
        History history(
            projectRoot() + "/logs/history.log"
        );

        bool interactive =
            standalone && isatty(STDIN_FILENO);

        if (interactive) {
            std::cout
                << "\nGTJM Command Executor v1.0\n"
                << "Owner: Muhammad Farooq, 242751\n"
                << "Type help to view commands.\n\n";

            prompt();
        }

        std::string pending;
        char buffer[4096];

        while (!quit && !shutdownRequested) {
            processEvents();

            if (interruptRequested) {
                interruptRequested = 0;

                if (interactive) {
                    std::cout << '\n';
                    prompt();
                }
            }

            struct pollfd input {
                STDIN_FILENO,
                POLLIN,
                0
            };

            int ready = poll(&input, 1, 100);

            if (ready == -1) {
                if (errno == EINTR)
                    continue;

                perror("poll");
                break;
            }

            if (ready == 0)
                continue;

            if (input.revents & POLLNVAL)
                break;

            if (input.revents & (POLLIN | POLLHUP | POLLERR)) {
                ssize_t count = read(
                    STDIN_FILENO,
                    buffer, sizeof(buffer)
                );

                if (count == -1) {
                    if (errno == EINTR || errno == EAGAIN)
                        continue;

                    perror("read");
                    break;
                }

                if (count == 0) {
                    if (!pending.empty())
                        runLine(pending, history);

                    break;
                }

                pending.append(
                    buffer,
                    static_cast<size_t>(count)
                );

                size_t position;

                while (!quit && !shutdownRequested &&
                       (position = pending.find('\n'))
                            != std::string::npos) {

                    std::string line =
                        pending.substr(0, position);

                    pending.erase(0, position + 1);

                    runLine(line, history);

                    if (interactive && !quit &&
                        !shutdownRequested)
                        prompt();
                }
            }
        }
    }

    statusReader.close();
    notifyReader.close();

    // The shared coordinator will own cleanup in engine mode.
    if (standalone)
        ipc::cleanup();

    std::cerr << "[SHUTDOWN] Executor closed\n";

    return 0;
}
