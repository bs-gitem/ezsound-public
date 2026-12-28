#pragma once
#include <JuceHeader.h>
#include <windows.h>

namespace ez {

inline void createNativeWindow(DocumentWindow& window, const String& title)
{
    // A desktop window can be enumerated while hidden. Keep its native title
    // empty until both icons are installed on the final, configured peer.
    jassert(!window.isOnDesktop() && !window.isVisible() && window.getName().isEmpty());
    window.addToDesktop(window.getDesktopWindowStyleFlags());

    const auto handle = static_cast<HWND>(window.getWindowHandle());
    const auto module = GetModuleHandleW(nullptr);
    const auto largeIcon = LoadIconW(module, L"IDI_ICON1");
    const auto smallIcon = static_cast<HICON>(LoadImageW(
        module, L"IDI_ICON1", IMAGE_ICON, GetSystemMetrics(SM_CXSMICON),
        GetSystemMetrics(SM_CYSMICON), LR_SHARED));

    if (largeIcon)
        SendMessageW(handle, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(largeIcon));
    if (const auto icon = smallIcon ? smallIcon : largeIcon)
        SendMessageW(handle, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(icon));

    window.setTitle(title);
    window.setName(title);
}

} // namespace ez
