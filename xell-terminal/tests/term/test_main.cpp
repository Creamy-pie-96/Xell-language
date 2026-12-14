#include "test_framework.hpp"

int main()
{
    int ran = 0;
    for (auto &c : tt::registry())
    {
        int before = tt::failures();
        c.fn();
        ++ran;
        std::cout << (tt::failures() == before ? "  ok   " : "  FAIL ") << c.name << "\n";
    }
    std::cout << ran << " tests, " << tt::failures() << " failed checks\n";
    return tt::failures() == 0 ? 0 : 1;
}
