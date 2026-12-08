#include "src/ui/git_diff_engine.hpp"
#include <cassert>
#include <chrono>
#include <iostream>

using namespace xterm;

int main()
{
    // 1. Identical files
    {
        std::vector<std::string> a = {"line 1", "line 2", "line 3"};
        auto r = computeLiveDiff(a, a);
        assert(r.addedCount == 0 && r.modifiedCount == 0 && r.deletedCount == 0);
        assert(r.oldMarkers.empty() && r.newMarkers.empty());
    }

    // 2. Pure insertions
    {
        std::vector<std::string> a = {"line 1", "line 4"};
        std::vector<std::string> b = {"line 1", "line 2", "line 3", "line 4"};
        auto r = computeLiveDiff(a, b);
        assert(r.addedCount == 2 && r.modifiedCount == 0 && r.deletedCount == 0);
        assert(r.newMarkers[2] == DiffLineStatus::ADDED);
        assert(r.newMarkers[3] == DiffLineStatus::ADDED);
    }

    // 3. Pure deletions
    {
        std::vector<std::string> a = {"line 1", "line 2", "line 3", "line 4"};
        std::vector<std::string> b = {"line 1", "line 4"};
        auto r = computeLiveDiff(a, b);
        assert(r.deletedCount == 2 && r.addedCount == 0 && r.modifiedCount == 0);
        assert(r.oldMarkers[2] == DiffLineStatus::DELETED);
        assert(r.oldMarkers[3] == DiffLineStatus::DELETED);
    }

    // 4. In-place edits -> MODIFIED
    {
        std::vector<std::string> a = {"let x = 1", "let y = 2", "let z = 3"};
        std::vector<std::string> b = {"let x = 1", "let y = 200", "let z = 3"};
        auto r = computeLiveDiff(a, b);
        assert(r.modifiedCount == 1 && r.addedCount == 0 && r.deletedCount == 0);
        assert(r.oldMarkers[2] == DiffLineStatus::MODIFIED);
        assert(r.newMarkers[2] == DiffLineStatus::MODIFIED);
    }

    // 5. Multi-hunk mixed edits
    {
        std::vector<std::string> a = {"a", "b", "c", "d", "e", "f"};
        std::vector<std::string> b = {"a", "B_MOD", "c", "d", "e", "f", "g_add"};
        auto r = computeLiveDiff(a, b);
        assert(r.modifiedCount == 1 && r.addedCount == 1 && r.deletedCount == 0);
        assert(r.oldMarkers[2] == DiffLineStatus::MODIFIED);
        assert(r.newMarkers[2] == DiffLineStatus::MODIFIED);
        assert(r.newMarkers[7] == DiffLineStatus::ADDED);
    }

    // 6. Untracked file (empty HEAD)
    {
        std::vector<std::string> a;
        std::vector<std::string> b = {"fn main():", "  print(1)"};
        auto r = computeLiveDiff(a, b);
        assert(r.addedCount == 2 && r.newMarkers[1] == DiffLineStatus::ADDED && r.newMarkers[2] == DiffLineStatus::ADDED);
    }

    // 7. Performance test: 5000-line file with scattered edits
    {
        std::vector<std::string> a(5000);
        for (int i = 0; i < 5000; ++i)
            a[i] = "line_" + std::to_string(i);
        std::vector<std::string> b = a;
        b[120] = "edited_120";
        b[2500] = "edited_2500";
        b.insert(b.begin() + 4000, "inserted_line");

        auto t0 = std::chrono::steady_clock::now();
        auto r = computeLiveDiff(a, b);
        auto t1 = std::chrono::steady_clock::now();
        auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(t1 - t0).count();
        std::cout << "[test_git_diff] 5000-line diff took " << ms << " ms\n";
        assert(ms < 50);
        assert(r.modifiedCount == 2 && r.addedCount == 1);
    }

    std::cout << "[test_git_diff] All 7 tests passed!\n";
    return 0;
}
