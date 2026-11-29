#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace simtray {

struct Color {
    unsigned char r, g, b;
};

namespace colors {
inline constexpr Color offline{0x8a, 0x8f, 0x98};
inline constexpr Color busy{0xe0, 0xa1, 0x1b};
inline constexpr Color ok{0x2e, 0xa0, 0x4f};
inline constexpr Color error{0xd1, 0x3c, 0x3c};
} // namespace colors

struct MenuItem {
    std::string label;                 // empty label = separator
    std::function<void()> onClick;     // runs on the tray (main) thread
    std::function<bool()> enabled;     // optional; evaluated every time the menu opens

    static MenuItem separator() { return {}; }
};

// Tray / taskbar notification icon: a coloured badge with a letter, a tooltip and a context menu.
// Construct and run() on the main thread (creates the QApplication if none exists).
// setStatus(), post() and quit() may be called from any thread.
// Double-clicking the icon (Windows) runs the first menu item.
class Tray {
public:
    Tray(std::string title, char letter, std::vector<MenuItem> menu);
    ~Tray();
    Tray(const Tray&) = delete;
    Tray& operator=(const Tray&) = delete;

    void setStatus(Color color, const std::string& tooltip);
    void post(std::function<void()> fn);   // run fn on the tray thread
    int run();                             // platform event loop; returns after quit()
    void quit();

    struct Impl;  // platform specific

private:
    std::unique_ptr<Impl> impl_;
};

// Opens a URL in the default browser.
void openUrl(const std::string& url);

} // namespace simtray
