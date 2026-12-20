// Owner: Urwa Imran, 242703
#pragma once

#include <vector>
#include <cstddef>

namespace banker {

using Vector = std::vector<int>;
using Matrix = std::vector<Vector>;

struct Result {
    bool safe = false;
    Vector sequence;
};

inline Result check(
    Vector available,
    const Matrix& allocation,
    const Matrix& maximum
) {
    Result result;

    const size_t n = allocation.size();
    const size_t m = available.size();

    if (maximum.size() != n)
        return result;

    for (int value : available)
        if (value < 0)
            return result;

    Matrix need(n, Vector(m, 0));

    for (size_t i = 0; i < n; ++i) {
        if (allocation[i].size() != m ||
            maximum[i].size() != m)
            return result;

        for (size_t j = 0; j < m; ++j) {
            if (allocation[i][j] < 0 ||
                maximum[i][j] < allocation[i][j])
                return result;

            need[i][j] =
                maximum[i][j] - allocation[i][j];
        }
    }

    Vector work = available;
    std::vector<bool> finished(n, false);

    while (result.sequence.size() < n) {
        bool progress = false;

        for (size_t i = 0; i < n; ++i) {
            if (finished[i])
                continue;

            bool possible = true;

            for (size_t j = 0; j < m; ++j) {
                if (need[i][j] > work[j]) {
                    possible = false;
                    break;
                }
            }

            if (!possible)
                continue;

            for (size_t j = 0; j < m; ++j)
                work[j] += allocation[i][j];

            finished[i] = true;

            result.sequence.push_back(
                static_cast<int>(i)
            );

            progress = true;
        }

        if (!progress)
            break;
    }

    result.safe = result.sequence.size() == n;

    return result;
}

}
