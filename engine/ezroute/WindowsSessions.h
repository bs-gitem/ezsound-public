// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "WindowsRoute.h"
#include "Wasapi.h"

namespace ez::ownaudio {
using wasapi::ComPtr;

std::uint64_t processCreated(HANDLE process);

class WindowsSessions final : public SessionStore {
public:
    WindowsSessions();
    ~WindowsSessions() override;
    Inventory inventory(IMMDeviceEnumerator*);
    bool readJournal(std::vector<Entry>&) override;
    bool writeJournal(const std::vector<Entry>&) override;
    Reading readLevel(const Session&) override;
    bool sessionInactive(const Session&);
    ReadStatus findSuccessor(const Session&, Session&) override;
    LevelWrite setLevel(const Session&, Level expected, Level next, LevelCheck) override;

private:
    struct Tracker;
    struct Access {
        ReadStatus state;
        ComPtr<ISimpleAudioVolume> volume;
        bool inactive = false;
        wasapi::Handle process{};
    };
    Access find(const Session&);
    bool acquire();

    std::wstring journal_;
    wasapi::Handle lock_;
    ComPtr<IMMDeviceEnumerator> devices_;
    std::unique_ptr<Tracker> tracker_;
    struct KnownSession {
        Session id;
        ComPtr<IAudioSessionControl2> control;
        ComPtr<ISimpleAudioVolume> volume;
    };
    std::vector<KnownSession> knownSessions_;
};
}
