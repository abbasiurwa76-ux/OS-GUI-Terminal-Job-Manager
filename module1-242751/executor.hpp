// Owner: Farooq, 242751
#pragma once

#include "parser.hpp"
#include <csignal>
#include <functional>

extern volatile sig_atomic_t interruptRequested;
extern volatile sig_atomic_t shutdownRequested;
extern volatile sig_atomic_t timeoutRequested;

void installExecutorSignals();

int executePipeline(
    const Pipeline& pipeline,
    const std::function<void()>& processEvents
);
