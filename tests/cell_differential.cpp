#include "cell_puzzle.h"
#include "reference_cell_puzzle.h"
#include <cassert>
#include <chrono>
#include <iostream>
#include <random>

int main()
{
    std::mt19937 boards(0x43454c4c);
    size_t searches = 0;
    double currentSeconds = 0, referenceSeconds = 0;
    for (unsigned n = 0; n < 200; ++n) {
        std::array<uint8_t, 49> board{};
        for (auto &cell : board) {
            const auto value = boards() % 10;
            cell = value < (n % 5) ? 0 : value < 5 ? '2' : value < 8 ? 'B' : value == 8 ? 3 : 255;
        }
        for (bool windows : {false, true}) {
            CellPuzzle current;
            ReferenceCellPuzzle reference;
            std::mt19937 a(n), b(n);
            size_t aCalls = 0, bCalls = 0;
            for (unsigned step = 0; step < 3; ++step) {
                const auto mode = static_cast<uint8_t>((n + step) % 9);
                const auto currentStart = std::chrono::steady_clock::now();
                auto got = current.search(board, mode, [&] { ++aCalls; return static_cast<uint8_t>(a()); },
                    windows ? CellPuzzle::Flavor::Windows : CellPuzzle::Flavor::Dos);
                currentSeconds += std::chrono::duration<double>(std::chrono::steady_clock::now() - currentStart).count();
                const auto referenceStart = std::chrono::steady_clock::now();
                auto want = reference.search(board, mode, [&] { ++bCalls; return static_cast<uint8_t>(b()); },
                    windows ? ReferenceCellPuzzle::Flavor::Windows : ReferenceCellPuzzle::Flavor::Dos);
                referenceSeconds += std::chrono::duration<double>(std::chrono::steady_clock::now() - referenceStart).count();
                assert(bool(got) == bool(want));
                assert(got && want && bool(*got) == bool(*want));
                if (*got) assert((**got).source == (**want).source && (**got).destination == (**want).destination && (**got).kind == (**want).kind);
                assert(aCalls == bCalls);
                ++searches;
            }
        }
    }
    std::cout << searches << " microscope searches: selected moves and RNG consumption match baseline\n";
    std::cout << "current-seconds=" << currentSeconds << " baseline-seconds=" << referenceSeconds << '\n';
}
