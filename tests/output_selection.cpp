#include "ezEndpointPolicy.h"
#include <cstdio>

int main()
{
    using namespace ez::endpoint;
    const Candidate endpoints[] = {
        {L"asus", L"Speaker", true, false},
        {L"tv", L"Living Room TV", true, false},
        {L"other-tv", L"Living Room TV", true, false}
    };
    int failures = 0;
    auto check = [&](const wchar_t* saved, int expected, Reason reason, const char* name) {
        auto result = choose(endpoints, 3, saved, L"asus", L"other-tv");
        if (result.index != expected || result.reason != reason) {
            std::fprintf(stderr, "FAIL %s: selected %d, expected %d\n", name, result.index, expected);
            ++failures;
        }
    };
    check(L"tv", 1, Reason::userSelected, "TV second, duplicate friendly name");
    check(L"obsolete", -1, Reason::none, "missing endpoint, usable alternatives");
    check(nullptr, -1, Reason::none, "missing saved ID");
    check(L"", -1, Reason::none, "empty saved ID");
    return failures ? 1 : 0;
}
