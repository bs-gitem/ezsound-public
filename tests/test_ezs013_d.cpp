#include "ezRouteTrace.h"
#include "ezStateJournal.h"
#include <cstdio>
#include <string>

bool test18_total_retained_bytes_are_bounded()
{
    unsigned size = 0;
    unsigned resets = 0;
    for (unsigned i = 0; i < 100; ++i)
    {
        if (!ez::trace::appendBounded(size, 15, 64, [&] {
                size = 0; ++resets; return true;
            }, [&] { size += 15; return true; }) || size > 64)
            return false;
    }
    return resets > 1 && !ez::trace::appendBounded(size, 65, 64,
        [] { return true; }, [] { return true; });
}

bool test19_no_private_text_in_records()
{
    const wchar_t* const path = L"C:\\private-marker\\project";
    wchar_t label[] = L"private-label-marker";
    wchar_t record[160]{};
    swprintf_s(record, L"registry=%ls endpoint=%ls",
        ez::trace::Argument<const wchar_t*>(path).get(),
        ez::trace::Argument<wchar_t*>(label).get());
    const std::wstring text(record);
    return text.find(L"private-marker") == std::wstring::npos &&
           text.find(L"private-label-marker") == std::wstring::npos &&
           text.find(L"registry=#") != std::wstring::npos &&
           text.find(L"endpoint=#") != std::wstring::npos;
}

bool test20_prior_format_restored_on_failure_and_exit()
{
    struct Format { unsigned channels, rate; };
    const Format previous{6, 44100};
    Format endpoint = previous;
    for (bool failure : {true, false})
    {
        bool restored = false;
        auto restore = [&] { endpoint = previous; restored = true; };
        {
            ez::state::Rollback<decltype(restore)> undo(restore);
            endpoint = {2, 48000};
            if (!failure)
                undo.keep();
        }
        if (restored != failure)
            return false;
        if (!failure)
            restore();
        if (endpoint.channels != previous.channels || endpoint.rate != previous.rate)
            return false;
    }
    return true;
}

bool test21_preserves_snapshot_through_failed_activation_and_restart()
{
    ez::state::PlaybackSnapshot<32> disk{};
    wcscpy_s(disk.endpoint, L"old-endpoint");
    disk.volume = 0.25f;
    disk.muted = 1;
    float volume = 0.8f;
    int muted = 0;
    bool outstanding = disk.valid();
    int attempts = 0;
    const auto restore = [&] {
        return ez::state::restorePending([&]() -> long {
            if (++attempts == 1)
                return -1L;
            volume = disk.volume;
            muted = disk.muted;
            return 0L;
        }, [&]() -> long { outstanding = false; return 0L; });
    };
    if (!outstanding || restore() != -1 || !outstanding || volume != 0.8f)
        return false;
    return restore() == 0 && !outstanding && disk.valid() && volume == 0.25f && muted == 1;
}

int main()
{
    struct Test { const char* id; bool (*run)(); };
    const Test tests[] = {
        {"18", test18_total_retained_bytes_are_bounded},
        {"19", test19_no_private_text_in_records},
        {"20", test20_prior_format_restored_on_failure_and_exit},
        {"21", test21_preserves_snapshot_through_failed_activation_and_restart},
    };
    bool pass = true;
    for (const auto& test : tests)
    {
        const bool result = test.run();
        std::printf("%s %s\n", test.id, result ? "PASS" : "FAIL");
        pass = pass && result;
    }
    return pass ? 0 : 1;
}
