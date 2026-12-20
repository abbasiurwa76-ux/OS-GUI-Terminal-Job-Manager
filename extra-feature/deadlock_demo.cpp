// Owner: Urwa Imran, 242703

#include "deadlock.hpp"
#include "banker.hpp"
#include <iostream>

int main() {
    std::cout
        << "GTJM DEADLOCK DETECTOR\n"
        << "======================\n";

    bool recovered = false;

    for (const auto& line : deadlock::runDemo()) {
        std::cout << line << '\n';

        if (line.rfind("PASS:", 0) == 0)
            recovered = true;
    }

    std::cout << "\nBANKER'S ALGORITHM\n";

    auto safe = banker::check(
        {1},
        {{1}, {1}},
        {{2}, {2}}
    );

    std::cout << "Safe case: "
              << (safe.safe ? "SAFE" : "UNSAFE")
              << '\n';

    if (safe.safe) {
        std::cout << "Safe sequence: ";

        for (int id : safe.sequence)
            std::cout << "P" << id << " ";

        std::cout << '\n';
    }

    auto unsafe = banker::check(
        {0},
        {{1}, {1}},
        {{2}, {2}}
    );

    std::cout << "Unsafe case: "
              << (unsafe.safe ? "SAFE" : "UNSAFE")
              << '\n';

    if (!unsafe.safe)
        std::cout << "Resource request rejected\n";

    if (recovered && safe.safe && !unsafe.safe) {
        std::cout
            << "ALL SAFETY TESTS PASSED\n";

        return 0;
    }

    return 1;
}
