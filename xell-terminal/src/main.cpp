// =============================================================================
// main.cpp — Xell Terminal Emulator entry point
// =============================================================================
// Wires together the PTY, VT parser, renderer, and input handler into a
// working terminal emulator. The PTY output is read in a background thread
// and fed into the VT parser which updates the shared ScreenBuffer.
// The main thread handles SDL events and rendering.
// =============================================================================

#include "pty/pty.hpp"
#include "terminal/screen_buffer.hpp"
#include "terminal/vt_parser.hpp"
#include "terminal/input_handler.hpp"
#include "renderer/renderer.hpp"
#include "renderer/ui_renderer.hpp"
#include "renderer/window_chrome.hpp"
#include "renderer/window_backdrop.hpp"
#include "renderer/backdrop_blur.hpp"
#include "renderer/jelly_field.hpp"
#include "theme/theme.hpp"
#include "theme/theme_loader.hpp"
#include "settings/theme_manager.hpp"
#include "settings/keymap_manager.hpp"
#include "settings/settings_panel.hpp"
#include "ui/ide_shell.hpp"
#include "ui/file_icons.hpp"
#include "ui/layout_manager.hpp"
#include "ui/extension_overlay.hpp"

#ifdef XELL_ENABLE_PET
#include "pet_controller.hpp"
#endif

#include <SDL3/SDL.h>

#include <iostream>
#include <string>
#include <thread>
#include <mutex>
#include <atomic>
#include <algorithm>
#include <cmath>
#include <chrono>
#include <chrono>
#include <cstdlib>
#include <cstring>

#ifndef _WIN32
#include <csignal>
#include <unistd.h>
#include <sys/stat.h>
#include <climits>
#include <libgen.h>
#else
#include <io.h>
#include <direct.h>
#endif

#include <filesystem>
#include <fstream>

namespace fs = std::filesystem;

// =============================================================================
// Configuration
// =============================================================================

static constexpr int DEFAULT_WINDOW_WIDTH = 1100;
static constexpr int DEFAULT_WINDOW_HEIGHT = 650;
static constexpr int DEFAULT_FONT_SIZE = 13;

// Path to the bundled font, relative to the executable (for build-dir runs)
static const char *FONT_PATH = "assets/fonts/JetBrainsMonoNerdFont-Regular.ttf";
static const char *FONT_FILENAME = "JetBrainsMonoNerdFont-Regular.ttf";

// Cursor blink interval
static constexpr int CURSOR_BLINK_MS = 530;

// PTY output accounting for OutputBurst (reader thread writes, main thread consumes).
static std::atomic<unsigned> g_ptyBytes{0};
static std::atomic<unsigned> g_ptyLines{0};
static double g_lastTextEditedSec = -1.0e9; // main thread only
static double steadyNowSec()
{
    using namespace std::chrono;
    return duration<double>(steady_clock::now().time_since_epoch()).count();
}

// =============================================================================
// Utility: check if a file exists and is executable
// =============================================================================

static bool is_executable(const std::string &path)
{
    try
    {
        if (!fs::exists(path))
            return false;
        if (!fs::is_regular_file(path))
            return false;
    }
    catch (...)
    {
        return false;
    }
#ifdef _WIN32
    return _access(path.c_str(), 0) == 0;
#else
    return access(path.c_str(), X_OK) == 0;
#endif
}

// =============================================================================
// Utility: get the directory where our own executable lives
// =============================================================================

static std::string get_exe_dir()
{
    // SDL_GetBasePath returns the directory of the running executable
    // (more reliable than /proc/self/exe since we already depend on SDL)
    const char *base = SDL_GetBasePath();
    if (base)
    {
        std::string dir(base);
        // SDL_GetBasePath includes trailing separator
        return dir;
    }

    // Fallback: try /proc/self/exe on Linux
#ifdef __linux__
    char buf[PATH_MAX];
    ssize_t len = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (len > 0)
    {
        buf[len] = '\0';
        return fs::path(buf).parent_path().string() + "/";
    }
#endif

    return "./";
}

// =============================================================================
// Utility: search for "xell" in $PATH (like `which xell`)
// =============================================================================

static std::string find_in_path(const std::string &name)
{
    const char *path_env = std::getenv("PATH");
    if (!path_env)
        return {};

    std::string path_str(path_env);

#ifdef _WIN32
    char delim = ';';
    std::string exe_name = name + ".exe";
#else
    char delim = ':';
    std::string exe_name = name;
#endif

    size_t start = 0;
    while (start < path_str.size())
    {
        size_t end = path_str.find(delim, start);
        if (end == std::string::npos)
            end = path_str.size();

        std::string dir = path_str.substr(start, end - start);
        if (!dir.empty())
        {
            std::string candidate = dir + "/" + exe_name;
            if (is_executable(candidate))
                return candidate;
        }
        start = end + 1;
    }
    return {};
}

// =============================================================================
// Find the Xell executable — dynamic, multi-strategy discovery
// =============================================================================
// Search order:
//   1. XELL_PATH environment variable (explicit override)
//   2. Sibling of this executable  (xell-terminal/build/xell → same dir)
//   3. Xell project build dirs     (../../build/xell, ../../build_release/xell)
//   4. $HOME/.local/bin/xell       (default --local install location)
//   5. Search $PATH for "xell"     (works if installed system-wide)
//   6. Well-known system paths     (/usr/local/bin/xell, /usr/bin/xell)
//   7. FAIL — do NOT fall back to bash; print a helpful error instead
// =============================================================================

struct ShellResult
{
    std::string path;
    std::string found_via; // for the log message
};

static ShellResult find_xell_path()
{
    // --- 1. Explicit override via environment variable ---
    const char *env = std::getenv("XELL_PATH");
    if (env && std::strlen(env) > 0 && is_executable(env))
        return {env, "XELL_PATH env var"};

    // --- 2. Sibling of this executable ---
    // If xell-terminal lives in xell-terminal/build/, check for xell there too
    std::string exe_dir = get_exe_dir();

#ifdef _WIN32
    std::string xell_name = "xell.exe";
#else
    std::string xell_name = "xell";
#endif

    {
        std::string sibling = exe_dir + xell_name;
        if (is_executable(sibling))
            return {sibling, "same directory as xell-terminal"};
    }

    // --- 3. Xell project build directories (relative to terminal binary) ---
    // Terminal binary:  <project>/xell-terminal/build/xell-terminal
    // Xell binary:      <project>/build/xell  or  <project>/build_release/xell
    // exe_dir = <project>/xell-terminal/build/
    //   parent_path() = .../xell-terminal/build
    //   parent_path() = .../xell-terminal
    //   parent_path() = <project>
    try
    {
        fs::path exe_fs = fs::path(exe_dir);
        // Remove trailing separator by canonicalizing
        if (exe_fs.filename().empty())
            exe_fs = exe_fs.parent_path();
        fs::path project_root = exe_fs.parent_path().parent_path();

        std::string build_candidates[] = {
            (project_root / "build" / xell_name).string(),
            (project_root / "build_release" / xell_name).string(),
            (project_root / xell_name).string(),
        };

        for (const auto &candidate : build_candidates)
        {
            if (is_executable(candidate))
                return {fs::canonical(candidate).string(),
                        "project build dir"};
        }
    }
    catch (...)
    {
        // filesystem errors are non-fatal; just continue searching
    }

    // --- 4. User-local install ($HOME/.local/bin/xell) ---
    const char *home = std::getenv("HOME");
#ifdef _WIN32
    if (!home)
        home = std::getenv("USERPROFILE");
#endif
    if (home)
    {
        std::string local_bin = std::string(home) + "/.local/bin/" + xell_name;
        if (is_executable(local_bin))
            return {local_bin, "$HOME/.local/bin"};
    }

    // --- 5. Search $PATH (like `which xell`) ---
    {
        std::string from_path = find_in_path("xell");
        if (!from_path.empty())
            return {from_path, "$PATH"};
    }

    // --- 6. Well-known system install paths ---
    const char *system_paths[] = {
        "/usr/local/bin/xell",
        "/usr/bin/xell",
        "/opt/xell/bin/xell",
    };
    for (const char *p : system_paths)
    {
        if (is_executable(p))
            return {p, "system install"};
    }

    // --- 7. NOT FOUND ---
    return {"", ""};
}

// =============================================================================
// Resolve font path — searches multiple locations
// =============================================================================

static bool file_exists(const std::string &path)
{
    return std::filesystem::exists(path) && std::filesystem::is_regular_file(path);
}

static std::string resolve_font_asset(const std::string &filename)
{
    std::vector<std::string> candidates;

    const char *base = SDL_GetBasePath();
    std::string baseDir = base ? std::string(base) : "";

    if (!baseDir.empty())
    {
        candidates.push_back(baseDir + "assets/fonts/" + filename);
        candidates.push_back(baseDir + "../share/xell-terminal/fonts/" + filename);
    }
    candidates.push_back("/usr/local/share/xell-terminal/fonts/" + filename);
    candidates.push_back("/usr/share/xell-terminal/fonts/" + filename);

    const char *home = getenv("HOME");
#ifdef _WIN32
    if (!home)
        home = getenv("USERPROFILE");
    const char *localAppData = getenv("LOCALAPPDATA");
    if (localAppData)
        candidates.push_back(std::string(localAppData) + "\\xell-terminal\\fonts\\" + filename);
#endif
    if (home)
        candidates.push_back(std::string(home) + "/.local/share/xell-terminal/fonts/" + filename);

    candidates.push_back("assets/fonts/" + filename);

    for (const auto &path : candidates)
    {
        if (file_exists(path))
            return path;
    }
    return "";
}

static std::string resolve_font_path()
{
    std::vector<std::string> candidates;

    const char *base = SDL_GetBasePath();
    std::string baseDir = base ? std::string(base) : "";

    // 1. Relative to executable: <exe_dir>/assets/fonts/<font>  (build-dir layout)
    if (!baseDir.empty())
        candidates.push_back(baseDir + FONT_PATH);

    // 2. Installed data dir: <exe_dir>/../share/xell-terminal/fonts/<font>
    if (!baseDir.empty())
        candidates.push_back(baseDir + "../share/xell-terminal/fonts/" + FONT_FILENAME);

    // 3. Common install prefixes
    candidates.push_back("/usr/local/share/xell-terminal/fonts/" + std::string(FONT_FILENAME));
    candidates.push_back("/usr/share/xell-terminal/fonts/" + std::string(FONT_FILENAME));

    // 4. Home directory
    const char *home = getenv("HOME");
#ifdef _WIN32
    if (!home)
        home = getenv("USERPROFILE");
    // Windows: also check AppData local
    const char *localAppData = getenv("LOCALAPPDATA");
    if (localAppData)
        candidates.push_back(std::string(localAppData) + "\\xell-terminal\\fonts\\" + FONT_FILENAME);
#endif
    if (home)
        candidates.push_back(std::string(home) + "/.local/share/xell-terminal/fonts/" + FONT_FILENAME);

    // 5. Relative to CWD (for development)
    candidates.push_back(FONT_PATH);

    for (const auto &path : candidates)
    {
        if (file_exists(path))
            return path;
    }

    // Nothing found — return the original relative path and let the caller report the error
    return FONT_PATH;
}

// =============================================================================
// Application modes — switchable with :ide / :terminal commands
// =============================================================================

enum class AppMode
{
    TERMINAL, // Classic terminal emulator (PTY + VT parser)
    IDE       // IDE layout (editor + sidebar + REPL + git panels)
};

// =============================================================================
// Main
// =============================================================================

int main(int argc, char *argv[])
{
#ifndef _WIN32
    std::signal(SIGPIPE, SIG_IGN);
#endif

    // --- Parse CLI flags (--ide / --terminal) and optional shell/path ---
    bool start_in_ide = false;
    std::string ide_target_path;
    std::string shell_path;
    std::vector<std::string> shell_args;
    std::string found_via;
    std::vector<std::string> posArgs;

    for (int i = 1; i < argc; ++i)
    {
        std::string arg = argv[i];
        if (arg == "--ide")
        {
            start_in_ide = true;
        }
        else if (arg == "--terminal")
        {
            start_in_ide = false;
        }
        else
        {
            posArgs.push_back(arg);
        }
    }

    if (start_in_ide)
    {
        if (!posArgs.empty())
            ide_target_path = posArgs[0];
    }
    else
    {
        for (size_t i = 0; i < posArgs.size(); ++i)
        {
            if (i == 0)
            {
                shell_path = posArgs[i];
                found_via = "command line argument";
            }
            else
            {
                shell_args.push_back(posArgs[i]);
            }
        }
    }

    auto resolveShellPath = [&]() -> bool
    {
        if (!shell_path.empty())
            return true;
        auto result = find_xell_path();
        shell_path = result.path;
        found_via = result.found_via;
        if (!shell_path.empty())
            return true;

        std::cerr << "\n";
        std::cerr << "  ╔══════════════════════════════════════════════════════╗\n";
        std::cerr << "  ║     Xell Terminal — Could not find 'xell'           ║\n";
        std::cerr << "  ╚══════════════════════════════════════════════════════╝\n";
        std::cerr << "\n";
        std::cerr << "  The Xell Terminal needs the Xell language binary to run.\n";
        std::cerr << "  Searched in:\n";
        std::cerr << "    • $XELL_PATH environment variable\n";
        std::cerr << "    • Same directory as xell-terminal\n";
        std::cerr << "    • Project build dirs (../../build/xell)\n";
        std::cerr << "    • $HOME/.local/bin/xell\n";
        std::cerr << "    • $PATH\n";
        std::cerr << "    • /usr/local/bin/xell, /usr/bin/xell\n";
        std::cerr << "\n";
        std::cerr << "  To fix this, do one of:\n";
        std::cerr << "    1. Build & install Xell:  cd <project_root> && ./install.sh\n";
        std::cerr << "    2. Set the path:          export XELL_PATH=/path/to/xell\n";
        std::cerr << "    3. Run another shell:     ./xell-terminal /bin/bash\n";
        std::cerr << "\n";
        return false;
    };

    if (!start_in_ide && !resolveShellPath())
    {
        return 1;
    }

    if (start_in_ide)
    {
        std::cout << "[Xell IDE] Launching directly in IDE mode" << std::endl;
    }
    else
    {
        std::cout << "[Xell Terminal] Launching: " << shell_path
                  << "  (found via " << found_via << ")" << std::endl;
    }

    // --- Initialize renderer (SDL2) ---
    xterm::Renderer renderer;
    std::string font_path = resolve_font_path();

    if (!renderer.init(DEFAULT_WINDOW_WIDTH, DEFAULT_WINDOW_HEIGHT,
                       font_path, DEFAULT_FONT_SIZE))
    {
        std::cerr << "[Xell Terminal] Failed to initialize renderer.\n";
        std::cerr << "  Font path: " << font_path << "\n";
        std::cerr << "  Make sure SDL2, SDL2_ttf are installed and the font file exists.\n";
        return 1;
    }

    // --- Load theme & initialize UIRenderer + borderless WindowChrome ---
    xterm::ThemeData ideTheme = xterm::loadDefaultTheme();
    xterm::syncThemeRegistryFromThemeData(ideTheme);
    xterm::ThemeManager::instance().loadAll();
    xterm::KeymapManager::instance().load();
    const int topBarH = xterm::ThemeRegistry::instance().active().metrics.topBarHeight;
    renderer.set_top_inset(topBarH);

    xterm::UIRenderer uiRenderer;
    std::string interRegPath = resolve_font_asset("Inter-Regular.ttf");
    std::string interSemiPath = resolve_font_asset("Inter-SemiBold.ttf");
    uiRenderer.init(renderer.get_window(), renderer.get_sdl_renderer(),
                    font_path, interRegPath, interSemiPath, renderer.get_dpi_scale());
    xterm::FileIconRenderer::instance().init(renderer.get_sdl_renderer());

    xterm::WindowChrome windowChrome;
    windowChrome.setTitleBarHeight(topBarH);
    windowChrome.attach(renderer.get_window());

    const auto &initVis = xterm::ThemeManager::instance().visualSettings();
    xterm::applyWindowBackdrop(renderer.get_window(), xterm::ThemeRegistry::instance().active().isDark, initVis.blurEnabled);
    xterm::BackdropBlur backdropBlur;
    backdropBlur.init(renderer.get_sdl_renderer(), renderer.get_window(), initVis.blurRadius);
    backdropBlur.setEnabled(initVis.wallpaperBlurMode);
    renderer.set_backdrop_blur(&backdropBlur);
    uiRenderer.setBackdropBlur(&backdropBlur);

    xterm::JellyField jellyField;
    jellyField.setEnabled(initVis.jellyUiEnabled);
    jellyField.setTextEnabled(initVis.jellyTextEnabled);
    jellyField.setWobbliness(static_cast<float>(initVis.jellyWobblinessPct) / 50.0f);
    float jellyMouseSens = static_cast<float>(initVis.jellyMouseSensitivityPct) / 100.0f;
    renderer.set_jelly_field(&jellyField);
    uiRenderer.setJellyField(&jellyField);

    std::unique_ptr<xterm::IExtensionOverlay> extensionOverlay;
#ifdef XELL_ENABLE_PET
    {
        auto pet = std::make_unique<xell::pets::PetController>();
        const auto &vis = xterm::ThemeManager::instance().visualSettings();
        bool pEn = vis.petEnabled, pCat = vis.petCat, pFox = vis.petFox, pOwl = vis.petOwl;
        if (const char *bp = std::getenv("XELL_BENCH_PETS"))
        {
            int n = std::atoi(bp);
            pEn = (n > 0);
            pCat = (n >= 1);
            pFox = (n >= 2);
            pOwl = (n >= 3);
        }
        pet->syncSpeciesSelection(pEn, pCat, pFox, pOwl);
        pet->onConfigChanged("petAwarenessRadiusPx", static_cast<float>(vis.petAwarenessRadiusPx));
        pet->onConfigChanged("petQuiet", vis.petQuiet);
        pet->onConfigChanged("petHeadLookInnerPx", static_cast<float>(vis.petHeadLookInnerPx));
        if (pet->init(renderer.get_window(), renderer.get_sdl_renderer()))
            extensionOverlay = std::move(pet);
    }
#endif
    if (extensionOverlay)
    {
        extensionOverlay->setVisualOffsetSampler([&jellyField](float px, float py) {
            return jellyField.sampleY(px, py);
        });
    }
    const char *benchEnv = std::getenv("XELL_BENCH_FRAMES");
    const int benchMaxFrames = benchEnv ? std::max(1, std::atoi(benchEnv)) : 0;
    const char *benchDirEnv = std::getenv("XELL_BENCH_DIR");
    auto readRssMb = []() -> double {
        std::ifstream f("/proc/self/status");
        std::string line;
        while (std::getline(f, line))
        {
            if (line.rfind("VmRSS:", 0) == 0)
            {
                long kb = std::atol(line.c_str() + 6);
                return static_cast<double>(kb) / 1024.0;
            }
        }
        return 0.0;
    };
    int benchFrameCount = 0;
    std::vector<double> benchFrameMs;
    if (benchMaxFrames > 0)
        benchFrameMs.reserve(static_cast<std::size_t>(benchMaxFrames));

    Uint64 lastOverlayTick = SDL_GetTicks();
    Uint64 lastSurfaceRefreshTick = 0;
    int lastOverlayW = 0;
    int lastOverlayH = 0;
    bool lastOverlayIdeMode = false;

    // --- Calculate initial terminal dimensions ---
    int term_rows, term_cols;
    renderer.get_terminal_size(DEFAULT_WINDOW_WIDTH, DEFAULT_WINDOW_HEIGHT,
                               term_rows, term_cols);

    // --- Create the screen buffers (separate IDE buffer so PTY never corrupts IDE) ---
    xterm::ScreenBuffer buffer(term_rows, term_cols);
    xterm::ScreenBuffer ide_buffer(term_rows, term_cols);

    // --- Create the VT parser ---
    xterm::VTParser vt_parser(buffer);

    // Window title callback
    std::string window_title = start_in_ide ? "Xell IDE" : "Xell Terminal";
    std::mutex title_mutex;
    vt_parser.on_title_change = [&](const std::string &title)
    {
        std::lock_guard<std::mutex> lock(title_mutex);
        window_title = title;
    };

    // --- Shared state between threads ---
    xterm::PTY pty;
    std::mutex buffer_mutex;
    std::atomic<bool> running{true};
    std::atomic<bool> has_new_data{false};
    windowChrome.setCloseCallback([&]() { running.store(false); });
    SDL_StartTextInput(renderer.get_window());
    bool terminal_started = false;
    std::thread reader_thread;
    // Custom user event to wake up event-driven main loop when PTY produces output
    static constexpr Uint32 SDL_USEREVENT_PTY_DATA = SDL_EVENT_USER + 1;

    auto ensureTerminalStarted = [&]() -> bool
    {
        if (terminal_started)
            return true;

        if (!resolveShellPath())
            return false;

        if (!pty.spawn(shell_path, term_rows, term_cols, shell_args))
        {
            std::cerr << "[Xell Terminal] Failed to spawn PTY with shell: "
                      << shell_path << "\n";
            return false;
        }

        terminal_started = true;
        reader_thread = std::thread([&]()
                                    {
            while (running.load()) {
                std::string data = pty.read(100);
                if (!data.empty()) {
                    g_ptyBytes.fetch_add(static_cast<unsigned>(data.size()), std::memory_order_relaxed);
                    g_ptyLines.fetch_add(static_cast<unsigned>(std::count(data.begin(), data.end(), '\n')), std::memory_order_relaxed);
                    {
                        std::lock_guard<std::mutex> lock(buffer_mutex);
                        vt_parser.feed(data);
                        has_new_data.store(true);
                    }
                    SDL_Event event;
                    event.type = SDL_USEREVENT_PTY_DATA;
                    SDL_PushEvent(&event);
                } else {
                    // Check if child process exited
                    if (!pty.is_alive()) {
                        running.store(false);
                        // Push a quit event so the main loop wakes up
                        SDL_Event quit_event;
                        quit_event.type = SDL_EVENT_QUIT;
                        SDL_PushEvent(&quit_event);
                        break;
                    }
                }
            } });

        return true;
    };

    if (!start_in_ide && !ensureTerminalStarted())
    {
        renderer.shutdown();
        return 1;
    }

    // --- Application mode (switchable with :ide / :terminal) ---
    AppMode appMode = AppMode::TERMINAL;

    // Load theme for IDE mode (lazy — used when switching to IDE)
    std::unique_ptr<xterm::LayoutManager> layout;

    // Cell dimensions (needed before lambda definitions)
    int cell_w, cell_h;
    renderer.get_cell_size(cell_w, cell_h);

    // State tracking for event-driven redraws
    bool needs_redraw = true;
    std::string last_window_title;

    // Scrollback & text selection state (used by syncShellLayout)
    int scroll_offset = 0; // 0 = live view, >0 = scrolled back
    xterm::TextSelection selection;

    // 5-zone pixel IDE shell + modular Settings panel
    xterm::IDEShell ideShell;
    xterm::SettingsPanel settingsPanel;
    settingsPanel.setPetAvailable(extensionOverlay != nullptr); // Settings > Pet, only with the pet running
    settingsPanel.onOpenFile = [&](const std::string &path)
    {
        if (layout)
            layout->openFile(path);
    };
    auto syncShellLayout = [&]()
    {
        int win_w = 0, win_h = 0;
        SDL_GetWindowSize(renderer.get_window(), &win_w, &win_h);
        const auto &activeTheme = xterm::ThemeRegistry::instance().active();
        ideShell.computeLayout(win_w, win_h, appMode == AppMode::IDE, activeTheme);
        windowChrome.setInteractiveRects(ideShell.getTopBarInteractiveRects());
        renderer.set_viewport(ideShell.layout().workspace);
        renderer.set_backdrop_color(activeTheme.surfaces.windowBackdrop);

        int new_rows = term_rows, new_cols = term_cols;
        renderer.get_terminal_size(win_w, win_h, new_rows, new_cols);
        if (new_rows != term_rows || new_cols != term_cols)
        {
            std::lock_guard<std::mutex> lock(buffer_mutex);
            term_rows = new_rows;
            term_cols = new_cols;
            buffer.resize(term_rows, term_cols);
            scroll_offset = std::min(scroll_offset, static_cast<int>(buffer.scrollback_size()));
            ide_buffer.resize(term_rows, term_cols);
            if (terminal_started)
                pty.resize(term_rows, term_cols);
            renderer.get_cell_size(cell_w, cell_h);
            selection.clear();
            if (layout)
            {
                layout->setCellSize(cell_w, cell_h);
                layout->resize(term_cols, term_rows);
            }
        }
        else if (layout)
        {
            layout->resize(term_cols, term_rows);
        }
        if (layout)
            layout->setWorkspaceOrigin(ideShell.layout().workspace.x, ideShell.layout().workspace.y);
    };

    // Input line buffer for detecting :ide / :terminal commands
    std::string commandBuffer;

    // Helper: switch to IDE mode
    auto switchToIDE = [&]()
    {
        needs_redraw = true;
        ide_buffer.mark_all_dirty();
        if (appMode == AppMode::IDE && layout)
        {
            // Already in IDE mode — tell user via PTY echo if terminal is running
            if (terminal_started)
                pty.write("\r\n[Already in IDE mode. Type :terminal to switch.]\r\n");
            return;
        }
        appMode = AppMode::IDE;
        if (!layout)
        {
            layout = std::make_unique<xterm::LayoutManager>(ideTheme);
            layout->setWindow(renderer.get_window());
            layout->setOnAddFileToChat([&](const std::string &path)
                                       {
                                           ideShell.setAIVisible(true);
                                           syncShellLayout();
                                           ideShell.aiPanel().addFileContext(path);
                                       });
            layout->setExtensionEventCallback([&](const xterm::IdeExtensionEvent &ev)
                                              {
                                                  if (extensionOverlay && extensionOverlay->isActive())
                                                      extensionOverlay->onEvent(ev);
                                              });
            layout->setCellSize(cell_w, cell_h);
            layout->resize(term_cols, term_rows);
            // Resolve CWD from explicit --ide target, PTY child shell, or parent CWD
            std::string projectDir;
            std::string openTargetFile;

            if (!ide_target_path.empty())
            {
                std::error_code ec;
                fs::path targetFs = fs::weakly_canonical(ide_target_path, ec);
                if (!ec && fs::is_regular_file(targetFs, ec))
                {
                    openTargetFile = targetFs.string();
                    projectDir = targetFs.parent_path().string();
                }
                else if (!ec && fs::is_directory(targetFs, ec))
                {
                    projectDir = targetFs.string();
                }
            }

            if (projectDir.empty() && terminal_started)
            {
                int pid = pty.childPid();
                if (pid > 0)
                {
                    // Read /proc/<pid>/cwd symlink to get child shell's working directory
                    char buf[4096] = {};
                    std::string procPath = "/proc/" + std::to_string(pid) + "/cwd";
                    ssize_t len = readlink(procPath.c_str(), buf, sizeof(buf) - 1);
                    if (len > 0)
                    {
                        buf[len] = '\0';
                        projectDir = buf;
                    }
                }
            }
            if (projectDir.empty())
            {
                // Fallback to parent process CWD
                char *cwd = getcwd(nullptr, 0);
                if (cwd)
                {
                    projectDir = cwd;
                    free(cwd);
                }
            }
            if (!projectDir.empty())
            {
                layout->setProjectRoot(projectDir);
                std::error_code ec;
                fs::current_path(projectDir, ec);
            }
            if (!openTargetFile.empty())
            {
                layout->openFile(openTargetFile);
            }
        }
        else
        {
            layout->setCellSize(cell_w, cell_h);
            layout->resize(term_cols, term_rows);
            // Refresh project root from child shell CWD (may have changed)
            if (terminal_started)
            {
                int pid = pty.childPid();
                if (pid > 0)
                {
                    char buf[4096] = {};
                    std::string procPath = "/proc/" + std::to_string(pid) + "/cwd";
                    ssize_t len = readlink(procPath.c_str(), buf, sizeof(buf) - 1);
                    if (len > 0)
                    {
                        buf[len] = '\0';
                        std::string cwd = std::string(buf);
                        layout->setProjectRoot(cwd);
                        std::error_code ec;
                        fs::current_path(cwd, ec);
                    }
                }
            }
        }
        {
            std::lock_guard<std::mutex> lock(title_mutex);
            window_title = "Xell IDE";
        }
        if (layout)
            layout->applyUITheme(xterm::ThemeRegistry::instance().active());
        syncShellLayout();
    };

    // Helper: switch to terminal mode
    auto switchToTerminal = [&]()
    {
        if (appMode == AppMode::TERMINAL)
        {
            if (terminal_started)
                pty.write("\r\n[Already in terminal mode. Type :ide to switch.]\r\n");
            return;
        }
        if (!ensureTerminalStarted())
        {
            if (layout)
                layout->editor().setStatusMessage("Cannot start terminal: xell binary not found");
            needs_redraw = true;
            return;
        }
        appMode = AppMode::TERMINAL;
        syncShellLayout();
        {
            std::lock_guard<std::mutex> lock(title_mutex);
            window_title = "Xell Terminal";
        }
        // Clear the screen buffer to remove IDE artifacts, then ask the
        // shell to redraw by sending a clear-screen escape to the PTY.
        {
            std::lock_guard<std::mutex> lock(buffer_mutex);
            buffer.clear();
            buffer.mark_all_dirty();
        }
        // Tell the child process to redraw (clear screen + carriage return)
        pty.write("\x0c"); // Ctrl+L — clears the terminal and redraws prompt
        // Force full redraw of terminal content
        has_new_data.store(true);
        needs_redraw = true;
    };

    if (start_in_ide)
    {
        switchToIDE();
    }
    else
    {
        syncShellLayout();
    }

    // --- Cursor blink state ---
    bool cursor_visible = true;
    auto last_blink = std::chrono::steady_clock::now();
    auto last_keypress = std::chrono::steady_clock::now();

    // --- Right-click context menu state ---
    struct ContextMenu
    {
        bool visible = false;
        int x = 0, y = 0; // pixel position
        int width = 220, height = 0;
        struct Item
        {
            std::string label;
            xterm::InputAction action;
        };
        std::vector<Item> items;
        int hover_index = -1;

        void show(int mx, int my, bool has_sel, int win_w, int win_h)
        {
            items.clear();
            if (has_sel)
                items.push_back({"  Copy              Ctrl+C", xterm::InputAction::COPY});
            items.push_back({"  Paste             Ctrl+V", xterm::InputAction::PASTE});
            items.push_back({"  Select All  Ctrl+Shift+A", xterm::InputAction::SELECT_ALL});
            height = static_cast<int>(items.size()) * 28 + 8;
            x = std::max(0, std::min(mx, win_w - width));
            y = std::max(0, std::min(my, win_h - height));
            hover_index = -1;
            visible = true;
        }
        void hide() { visible = false; }
        int hit_test(int mx, int my) const
        {
            if (!visible)
                return -1;
            if (mx < x || mx > x + width || my < y || my > y + height)
                return -1;
            int idx = (my - y - 4) / 28;
            if (idx < 0 || idx >= (int)items.size())
                return -1;
            return idx;
        }
    } context_menu;

    // --- Font zoom state ---
    int current_font_size = xterm::ThemeManager::instance().visualSettings().editorFontSize;
    auto applyZoom = [&](int new_size)
    {
        new_size = std::clamp(new_size, 8, 36);
        if (new_size == current_font_size)
            return;
        if (renderer.set_font_size(new_size))
        {
            current_font_size = new_size;
            uiRenderer.setZoomScale(static_cast<float>(new_size) / static_cast<float>(DEFAULT_FONT_SIZE));
            renderer.get_cell_size(cell_w, cell_h);

            {
                std::lock_guard<std::mutex> lock(buffer_mutex);
                buffer.mark_all_dirty();
                ide_buffer.mark_all_dirty();
            }
            selection.clear();
            if (layout)
                layout->setCellSize(cell_w, cell_h);
            syncShellLayout();
            needs_redraw = true;
        }
    };
    if (current_font_size != DEFAULT_FONT_SIZE)
    {
        int target = current_font_size;
        current_font_size = DEFAULT_FONT_SIZE;
        applyZoom(target);
    }
    else
    {
        uiRenderer.setZoomScale(xterm::ThemeManager::instance().visualSettings().uiFontScale);
    }

    xterm::ThemeManager::instance().onLiveThemeApply = [&](const xterm::UITheme &t, const xterm::VisualSettings &vis)
    {
        if (layout)
            layout->applyUITheme(t);
        if (vis.editorFontSize != current_font_size)
            applyZoom(vis.editorFontSize);
        uiRenderer.setZoomScale(vis.uiFontScale * (static_cast<float>(current_font_size) / static_cast<float>(DEFAULT_FONT_SIZE)));
        backdropBlur.setEnabled(vis.wallpaperBlurMode);
        backdropBlur.setBlurRadius(vis.blurRadius);
        xterm::applyWindowBackdrop(renderer.get_window(), t.isDark, vis.blurEnabled);
        jellyField.setEnabled(vis.jellyUiEnabled);
        jellyField.setTextEnabled(vis.jellyTextEnabled);
        jellyField.setWobbliness(static_cast<float>(vis.jellyWobblinessPct) / 50.0f);
        jellyMouseSens = static_cast<float>(vis.jellyMouseSensitivityPct) / 100.0f;
#ifdef XELL_ENABLE_PET
        if (extensionOverlay)
        {
            extensionOverlay->onConfigChanged("petEnabled", vis.petEnabled);
            extensionOverlay->onConfigChanged("petCat", vis.petCat);
            extensionOverlay->onConfigChanged("petFox", vis.petFox);
            extensionOverlay->onConfigChanged("petOwl", vis.petOwl);
            extensionOverlay->onConfigChanged("petAwarenessRadiusPx", static_cast<float>(vis.petAwarenessRadiusPx));
            extensionOverlay->onConfigChanged("petQuiet", vis.petQuiet);
            extensionOverlay->onConfigChanged("petHeadLookInnerPx", static_cast<float>(vis.petHeadLookInnerPx));
        }
#endif
        syncShellLayout();
        needs_redraw = true;
    };

    // --- Double-click detection ---
    Uint32 last_click_time = 0;
    int last_click_row = -1, last_click_col = -1;

    // --- Scrollbar & minimalist welcome banner state (Terminal mode) ---
    bool scrollbar_dragging = false;
    bool term_scrollbar_hovered = false;
    bool term_welcome_visible = true;
    xterm::PixelRect term_welcome_close_rect{};
    SDL_Cursor *term_arrow_cursor = nullptr;
    SDL_Cursor *term_hand_cursor = nullptr;
    SDL_Cursor *term_grab_cursor = nullptr;
    static constexpr int SCROLLBAR_WIDTH = 8; // must match renderer
    float scrollbar_drag_start_ratio = 0.0f;

    // --- Main event/render loop ---
    while (running.load())
    {
        // Compute wait timeout until next timer (cursor blink or IDE timer)
        auto now = std::chrono::steady_clock::now();
        auto ms_since_blink = std::chrono::duration_cast<std::chrono::milliseconds>(
                                  now - last_blink)
                                  .count();
        int wait_timeout_ms = static_cast<int>(std::max<int64_t>(1, CURSOR_BLINK_MS - ms_since_blink));
        if (appMode == AppMode::IDE && layout)
        {
            int layout_timeout = layout->nextTimeoutMs();
            if (layout_timeout >= 0 && layout_timeout < wait_timeout_ms)
                wait_timeout_ms = layout_timeout;
            if (layout->anyNotebookAnimating())
            {
                wait_timeout_ms = std::min(wait_timeout_ms, 10); // 100 FPS
                needs_redraw = true;
            }
        }

        if ((extensionOverlay && extensionOverlay->isActive()) || jellyField.hasActiveSprings())
        {
            wait_timeout_ms = std::min(wait_timeout_ms, 16); // 60 FPS
        }

        if (benchMaxFrames > 0)
        {
            wait_timeout_ms = 0;
            needs_redraw = true;
        }

        SDL_Event event;
        if (SDL_WaitEventTimeout(&event, wait_timeout_ms))
        {
            do
            {
                if (event.type == SDL_USEREVENT_PTY_DATA)
                {
                    needs_redraw = true;
                    continue;
                }

                // --- Global events (both modes) ---
                if (event.type == SDL_EVENT_QUIT)
                {
                    running.store(false);
                    break;
                }

                if (event.type == SDL_EVENT_WINDOW_RESIZED ||
                    event.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED ||
                    event.type == SDL_EVENT_WINDOW_DISPLAY_CHANGED ||
                    event.type == SDL_EVENT_WINDOW_MOVED ||
                    event.type == SDL_EVENT_WINDOW_EXPOSED ||
                    event.type == SDL_EVENT_WINDOW_FOCUS_LOST ||
                    event.type == SDL_EVENT_WINDOW_MOUSE_LEAVE)
                {
                    needs_redraw = true;
                    if (event.type == SDL_EVENT_WINDOW_RESIZED ||
                        event.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED ||
                        event.type == SDL_EVENT_WINDOW_DISPLAY_CHANGED)
                    {
                        renderer.update_dpi_scale();
                        uiRenderer.setDpiScale(renderer.get_dpi_scale());
                    }
                    if (event.type == SDL_EVENT_WINDOW_RESIZED ||
                        event.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED)
                    {
                        syncShellLayout();
                    }
                    if (event.type == SDL_EVENT_WINDOW_MOVED && jellyField.isEnabled())
                    {
                        static int lastWinX = 0, lastWinY = 0;
                        static bool hasLastWinPos = false;
                        int wx = event.window.data1;
                        int wy = event.window.data2;
                        if (hasLastWinPos)
                        {
                            float dx = static_cast<float>(wx - lastWinX);
                            float dy = static_cast<float>(wy - lastWinY);
                            if (std::abs(dx) > 0.5f || std::abs(dy) > 0.5f)
                            {
                                float mx = 0.0f, my = 0.0f;
                                SDL_GetMouseState(&mx, &my);
                                float fx = std::clamp(dx * 0.35f * jellyMouseSens, -6.5f, 6.5f);
                                float fy = std::clamp(dy * 0.35f * jellyMouseSens, -6.5f, 6.5f);
                                jellyField.addImpulse({0, mx, my, fy, 110.0f}, fx);
                            }
                        }
                        lastWinX = wx;
                        lastWinY = wy;
                        hasLastWinPos = true;
                    }
                    if (event.type == SDL_EVENT_WINDOW_FOCUS_LOST)
                        context_menu.hide();
                    if (event.type == SDL_EVENT_WINDOW_MOUSE_LEAVE)
                    {
                        windowChrome.handleEvent(event);
                        ideShell.handleEvent(event, appMode == AppMode::IDE);
                        if (appMode == AppMode::IDE && layout)
                            layout->handleEvent(event);
                    }
                    continue;
                }

            if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN)
            {
                if (jellyField.isEnabled())
                {
                    jellyField.addImpulse({0, event.button.x, event.button.y, 5.5f * jellyMouseSens, 82.0f});
                    needs_redraw = true;
                }
                if (extensionOverlay && extensionOverlay->isActive())
                    extensionOverlay->onEvent({xterm::IdeExtensionEvent::Type::CursorMoved, event.button.x, event.button.y, true});
            }
            else if (event.type == SDL_EVENT_MOUSE_MOTION)
            {
                if (jellyField.isEnabled() && (event.motion.state & SDL_BUTTON_LMASK))
                {
                    float fx = std::clamp(event.motion.xrel * 0.38f * jellyMouseSens, -6.5f, 6.5f);
                    float fy = std::clamp(event.motion.yrel * 0.38f * jellyMouseSens, -6.5f, 6.5f);
                    if (std::abs(fx) > 0.2f || std::abs(fy) > 0.2f)
                    {
                        jellyField.addImpulse({0, event.motion.x, event.motion.y, fy, 78.0f}, fx);
                        needs_redraw = true;
                    }
                }
                if (extensionOverlay && extensionOverlay->isActive())
                    extensionOverlay->onEvent({xterm::IdeExtensionEvent::Type::CursorMoved, event.motion.x, event.motion.y, true});
            }
            else if (event.type == SDL_EVENT_MOUSE_WHEEL)
            {
                if (jellyField.isEnabled())
                {
                    float mx = 0.0f, my = 0.0f;
                    SDL_GetMouseState(&mx, &my);
                    float wf = std::clamp(-event.wheel.y * 2.8f * jellyMouseSens, -6.5f, 6.5f);
                    jellyField.addImpulse({0, mx, my, wf, 82.0f});
                    needs_redraw = true;
                }
            }

            if (windowChrome.handleEvent(event))
            {
                needs_redraw = true;
                continue;
            }

            {
                auto shellAction = ideShell.handleEvent(event, appMode == AppMode::IDE);
                if (shellAction != xterm::ShellAction::None)
                {
                    needs_redraw = true;
                    if (layout)
                    {
                        switch (shellAction)
                        {
                        case xterm::ShellAction::ToggleSidebar:
                            layout->toggleSidebar();
                            break;
                        case xterm::ShellAction::ToggleBottom:
                            layout->toggleBottomPanel();
                            break;
                        case xterm::ShellAction::ToggleDashboard:
                            layout->toggleDashboard();
                            break;
                        case xterm::ShellAction::ActivateExplorer:
                            if (layout->sidebarVisible() && layout->sidebarView() == xterm::SidebarView::Explorer)
                                layout->toggleSidebar();
                            else
                                layout->setSidebarView(xterm::SidebarView::Explorer);
                            break;
                        case xterm::ShellAction::ActivateGit:
                            if (layout->sidebarVisible() && layout->sidebarView() == xterm::SidebarView::Git)
                                layout->toggleSidebar();
                            else
                                layout->setSidebarView(xterm::SidebarView::Git);
                            break;
                        case xterm::ShellAction::ActivateSearch:
                            layout->openFindBar();
                            break;
                        case xterm::ShellAction::ActivateDebug:
                            layout->runCurrentFile();
                            break;
                        case xterm::ShellAction::OpenDiagnostics:
                            settingsPanel.close();
                            layout->openDiagnosticsPanel();
                            break;
                        case xterm::ShellAction::OpenSettings:
                            settingsPanel.toggle();
                            break;
                        case xterm::ShellAction::CycleTheme:
                            xterm::ThemeManager::instance().cycleTheme();
                            break;
                        case xterm::ShellAction::ToggleAI:
                        case xterm::ShellAction::LayoutChanged:
                            syncShellLayout();
                            break;
                        case xterm::ShellAction::FileCommand:
                            layout->executeFileCommand(ideShell.takeFileCommand());
                            if (layout->consumePendingQuit())
                                running.store(false);
                            break;
                        default:
                            break;
                        }
                    }
                    else if (shellAction == xterm::ShellAction::ToggleAI ||
                             shellAction == xterm::ShellAction::LayoutChanged ||
                             shellAction == xterm::ShellAction::CycleTheme)
                    {
                        if (shellAction == xterm::ShellAction::CycleTheme)
                            xterm::ThemeManager::instance().cycleTheme();
                        else
                            syncShellLayout();
                    }
                    continue;
                }
            }

            {
                const auto &ws = ideShell.layout().workspace;
                if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN || event.type == SDL_EVENT_MOUSE_BUTTON_UP)
                {
                    int bx = static_cast<int>(event.button.x);
                    int by = static_cast<int>(event.button.y);
                    if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN && !ws.contains(bx, by))
                        continue;
                    event.button.x -= static_cast<float>(ws.x);
                    event.button.y -= static_cast<float>(ws.y);
                }
                else if (event.type == SDL_EVENT_MOUSE_MOTION)
                {
                    int mx = static_cast<int>(event.motion.x);
                    int my = static_cast<int>(event.motion.y);
                    if (appMode == AppMode::IDE && layout &&
                        !ws.contains(mx, my) &&
                        !(event.motion.state & SDL_BUTTON_LMASK))
                    {
                        layout->clearHoverState();
                        continue;
                    }
                    event.motion.x -= static_cast<float>(ws.x);
                    event.motion.y -= static_cast<float>(ws.y);
                }
            }

            // =================================================================
            // IDE MODE — Route events through LayoutManager
            // =================================================================
            if (appMode == AppMode::IDE && layout)
            {
                needs_redraw = true;

                // Global IDE shortcuts via KeymapManager (switch to terminal, settings, zoom)
                if (event.type == SDL_EVENT_KEY_DOWN)
                {
                    auto &km = xterm::KeymapManager::instance();
                    if (km.matches(xterm::KeyAction::OpenSettings, event.key))
                    {
                        settingsPanel.toggle();
                        continue;
                    }
                    if (settingsPanel.isOpen())
                    {
                        settingsPanel.handleEvent(event);
                        continue;
                    }
                    if (km.matches(xterm::KeyAction::SwitchToTerminal, event.key))
                    {
                        switchToTerminal();
                        continue;
                    }
                    if (km.matches(xterm::KeyAction::ZoomIn, event.key))
                    {
                        applyZoom(std::min(36, current_font_size + 1));
                        continue;
                    }
                    if (km.matches(xterm::KeyAction::ZoomOut, event.key))
                    {
                        applyZoom(std::max(8, current_font_size - 1));
                        continue;
                    }
                    if (km.matches(xterm::KeyAction::ZoomReset, event.key))
                    {
                        if (current_font_size != DEFAULT_FONT_SIZE)
                            applyZoom(DEFAULT_FONT_SIZE);
                        continue;
                    }
                }
                else if (settingsPanel.isOpen())
                {
                    if (settingsPanel.handleEvent(event))
                        continue;
                }

                // Route ALL events to layout (keyboard, mouse, etc.)
                {
                    auto action = layout->handleEvent(event);
                    if (layout->consumePendingQuit())
                        running.store(false);

                    switch (action)
                    {
                    case xterm::LayoutManager::LayoutAction::QUIT:
                        running.store(false);
                        break;
                    case xterm::LayoutManager::LayoutAction::SWITCH_TO_TERMINAL:
                        switchToTerminal();
                        break;
                    case xterm::LayoutManager::LayoutAction::SAVE:
                        // Handled internally by layout manager (save + lint)
                        break;
                    case xterm::LayoutManager::LayoutAction::COPY:
                    {
                        std::string text = layout->getClipboardText();
                        if (!text.empty())
                            SDL_SetClipboardText(text.c_str());
                        break;
                    }
                    case xterm::LayoutManager::LayoutAction::PASTE:
                    {
                        if (SDL_HasClipboardText())
                        {
                            char *clip = SDL_GetClipboardText();
                            if (clip)
                            {
                                layout->pasteText(clip);
                                SDL_free(clip);
                            }
                        }
                        break;
                    }
                    case xterm::LayoutManager::LayoutAction::CUT:
                    {
                        std::string text = layout->getClipboardText();
                        if (!text.empty())
                            SDL_SetClipboardText(text.c_str());
                        layout->cut();
                        break;
                    }
                    default:
                        break;
                    }
                }

                continue; // IDE mode handles everything above
            }

            // =================================================================
            // TERMINAL MODE — Original terminal emulator behavior
            // =================================================================
            switch (event.type)
            {

            case SDL_EVENT_KEY_DOWN:
            {
                if (extensionOverlay && extensionOverlay->isActive())
                    extensionOverlay->onEvent({xterm::IdeExtensionEvent::Type::LayoutChanged, 0.0f, 0.0f, true});
                needs_redraw = true;

                // Dismiss context menu on any keypress
                context_menu.hide();

                // Reset cursor blink (show cursor on keypress)
                cursor_visible = true;
                last_keypress = std::chrono::steady_clock::now();
                last_blink = last_keypress;

                bool shift = (event.key.mod & SDL_KMOD_SHIFT) != 0;

                // Shift+PageUp/Down for scrollback
                if (event.key.key == SDLK_PAGEUP && shift)
                {
                    std::lock_guard<std::mutex> lock(buffer_mutex);
                    scroll_offset = std::min(
                        scroll_offset + term_rows,
                        buffer.scrollback_size());
                    break;
                }
                if (event.key.key == SDLK_PAGEDOWN && shift)
                {
                    scroll_offset = std::max(scroll_offset - term_rows, 0);
                    break;
                }

                // Translate key through InputHandler
                auto result = xterm::InputHandler::translate(event, selection.has_selection);

                switch (result.action)
                {
                case xterm::InputAction::COPY:
                {
                    if (selection.has_selection)
                    {
                        std::lock_guard<std::mutex> lock(buffer_mutex);
                        std::string text = buffer.extract_text(selection, scroll_offset);
                        if (!text.empty())
                            SDL_SetClipboardText(text.c_str());
                    }
                    break;
                }
                case xterm::InputAction::PASTE:
                {
                    scroll_offset = 0;
                    if (SDL_HasClipboardText())
                    {
                        char *clip = SDL_GetClipboardText();
                        if (clip)
                        {
                            pty.write(std::string(clip));
                            SDL_free(clip);
                        }
                    }
                    selection.clear();
                    break;
                }
                case xterm::InputAction::SELECT_ALL:
                {
                    std::lock_guard<std::mutex> lock(buffer_mutex);
                    selection.has_selection = true;
                    selection.active = false;
                    selection.start = {0, 0};
                    selection.end = {term_rows - 1, term_cols - 1};
                    break;
                }
                case xterm::InputAction::ZOOM_IN:
                {
                    if (current_font_size < 36)
                        applyZoom(current_font_size + 1);
                    break;
                }
                case xterm::InputAction::ZOOM_OUT:
                {
                    if (current_font_size > 8)
                        applyZoom(current_font_size - 1);
                    break;
                }
                case xterm::InputAction::ZOOM_RESET:
                {
                    if (current_font_size != DEFAULT_FONT_SIZE)
                        applyZoom(DEFAULT_FONT_SIZE);
                    break;
                }
                case xterm::InputAction::SEND_TO_PTY:
                {
                    scroll_offset = 0;
                    selection.clear(); // clear selection on typed input
                    if (!result.data.empty())
                    {
                        // Check for Enter key — detect :ide / :terminal commands
                        if (result.data == "\r" || result.data == "\n")
                        {
                            // Trim the command buffer
                            std::string cmd = commandBuffer;
                            while (!cmd.empty() && (cmd.back() == ' ' || cmd.back() == '\t'))
                                cmd.pop_back();

                            if (cmd == ":ide")
                            {
                                commandBuffer.clear();
                                // Send Enter to clear the line in the shell
                                pty.write("\r");
                                switchToIDE();
                                break;
                            }
                            else if (cmd == ":terminal")
                            {
                                commandBuffer.clear();
                                pty.write("\r");
                                switchToTerminal();
                                break;
                            }
                            else if (cmd == ":help" || cmd == ":h")
                            {
                                commandBuffer.clear();
                                pty.write("\r");
                                // Display help text via PTY
                                std::string help =
                                    "\r\n"
                                    "\x1b[1;36m╭──────────────────────────────────────────────────╮\x1b[0m\r\n"
                                    "\x1b[1;36m│\x1b[0m  \x1b[1;33mXell Terminal — Quick Reference\x1b[0m                 \x1b[1;36m│\x1b[0m\r\n"
                                    "\x1b[1;36m├──────────────────────────────────────────────────┤\x1b[0m\r\n"
                                    "\x1b[1;36m│\x1b[0m                                                  \x1b[1;36m│\x1b[0m\r\n"
                                    "\x1b[1;36m│\x1b[0m  \x1b[1;32m:ide\x1b[0m                    Switch to IDE mode      \x1b[1;36m│\x1b[0m\r\n"
                                    "\x1b[1;36m│\x1b[0m  \x1b[1;32m:terminal\x1b[0m               Switch to terminal mode \x1b[1;36m│\x1b[0m\r\n"
                                    "\x1b[1;36m│\x1b[0m  \x1b[1;32m:help\x1b[0m                   Show this help          \x1b[1;36m│\x1b[0m\r\n"
                                    "\x1b[1;36m│\x1b[0m                                                  \x1b[1;36m│\x1b[0m\r\n"
                                    "\x1b[1;36m│\x1b[0m  \x1b[1;35mIDE Shortcuts:\x1b[0m                                  \x1b[1;36m│\x1b[0m\r\n"
                                    "\x1b[1;36m│\x1b[0m  \x1b[33mCtrl+T / Ctrl+Shift+`\x1b[0m  Switch to terminal      \x1b[1;36m│\x1b[0m\r\n"
                                    "\x1b[1;36m│\x1b[0m  \x1b[33mCtrl+Q\x1b[0m                  Quit                    \x1b[1;36m│\x1b[0m\r\n"
                                    "\x1b[1;36m│\x1b[0m  \x1b[33mCtrl+S\x1b[0m                  Save file               \x1b[1;36m│\x1b[0m\r\n"
                                    "\x1b[1;36m│\x1b[0m  \x1b[33mCtrl+B\x1b[0m                  Toggle sidebar          \x1b[1;36m│\x1b[0m\r\n"
                                    "\x1b[1;36m│\x1b[0m  \x1b[33mCtrl+Shift+G\x1b[0m            Toggle Git panel        \x1b[1;36m│\x1b[0m\r\n"
                                    "\x1b[1;36m│\x1b[0m  \x1b[33mCtrl+Shift+D\x1b[0m            Toggle Dashboard        \x1b[1;36m│\x1b[0m\r\n"
                                    "\x1b[1;36m│\x1b[0m  \x1b[33mCtrl+`\x1b[0m                  Toggle bottom panel     \x1b[1;36m│\x1b[0m\r\n"
                                    "\x1b[1;36m│\x1b[0m  \x1b[33mCtrl+N\x1b[0m                  New file                \x1b[1;36m│\x1b[0m\r\n"
                                    "\x1b[1;36m│\x1b[0m  \x1b[33mCtrl+Enter\x1b[0m              Quick run in REPL       \x1b[1;36m│\x1b[0m\r\n"
                                    "\x1b[1;36m│\x1b[0m  \x1b[33mCtrl+R\x1b[0m                  Run file                \x1b[1;36m│\x1b[0m\r\n"
                                    "\x1b[1;36m│\x1b[0m  \x1b[33mCtrl+Shift+R\x1b[0m            Debug run               \x1b[1;36m│\x1b[0m\r\n"
                                    "\x1b[1;36m│\x1b[0m  \x1b[33mCtrl+D\x1b[0m                  Duplicate line          \x1b[1;36m│\x1b[0m\r\n"
                                    "\x1b[1;36m│\x1b[0m  \x1b[33mCtrl+Shift+E\x1b[0m            Inline eval             \x1b[1;36m│\x1b[0m\r\n"
                                    "\x1b[1;36m│\x1b[0m  \x1b[33mCtrl+PageUp/PageDown\x1b[0m    Switch bottom tabs      \x1b[1;36m│\x1b[0m\r\n"
                                    "\x1b[1;36m│\x1b[0m  \x1b[33mCtrl+Tab\x1b[0m                Switch editor tabs      \x1b[1;36m│\x1b[0m\r\n"
                                    "\x1b[1;36m│\x1b[0m                                                  \x1b[1;36m│\x1b[0m\r\n"
                                    "\x1b[1;36m╰──────────────────────────────────────────────────╯\x1b[0m\r\n";
                                // Write directly to the VT parser so it renders on screen
                                {
                                    std::lock_guard<std::mutex> lock(buffer_mutex);
                                    vt_parser.feed(help);
                                    has_new_data.store(true);
                                }
                                break;
                            }
                            commandBuffer.clear();
                            pty.write(result.data);
                        }
                        else if (result.data == "\x7f" || result.data == "\b")
                        {
                            // Backspace — remove last char from buffer
                            if (!commandBuffer.empty())
                                commandBuffer.pop_back();
                            pty.write(result.data);
                        }
                        else if (result.data[0] == '\x03' || result.data[0] == '\x15')
                        {
                            // Ctrl+C or Ctrl+U — clear buffer
                            commandBuffer.clear();
                            pty.write(result.data);
                        }
                        else
                        {
                            commandBuffer += result.data;
                            pty.write(result.data);
                        }
                    }
                    break;
                }
                default:
                    break;
                }
                break;
            }

            case SDL_EVENT_TEXT_INPUT:
            {
                needs_redraw = true;

                // Dismiss context menu
                context_menu.hide();

                // Regular character input
                scroll_offset = 0;
                cursor_visible = true;
                last_keypress = std::chrono::steady_clock::now();
                last_blink = last_keypress;

                // Don't send text if Ctrl is held (Ctrl+C etc. already handled in KEYDOWN)
                if (SDL_GetModState() & SDL_KMOD_CTRL)
                    break;

                std::string bytes = xterm::InputHandler::translate_text(event);
                if (!bytes.empty())
                {
                    term_welcome_visible = false;
                    selection.clear();
                    commandBuffer += bytes; // Track for :ide/:terminal detection
                    pty.write(bytes);
                    if (extensionOverlay && extensionOverlay->isActive())
                    {
                        int cw = 8, ch = 16;
                        renderer.get_cell_size(cw, ch);
                        float cx = static_cast<float>(buffer.cursor_col * cw);
                        float cy = static_cast<float>(topBarH + buffer.cursor_row * ch);
                        extensionOverlay->onEvent({xterm::IdeExtensionEvent::Type::TextEdited, cx, cy, true});
                        g_lastTextEditedSec = steadyNowSec();
                    }
                }
                break;
            }

            case SDL_EVENT_MOUSE_WHEEL:
            {
                needs_redraw = true;

                // Scroll through history
                context_menu.hide();
                std::lock_guard<std::mutex> lock(buffer_mutex);
                if (event.wheel.y > 0)
                {
                    scroll_offset = std::min(
                        scroll_offset + 3,
                        buffer.scrollback_size());
                    if (scroll_offset > 0)
                        term_welcome_visible = false;
                }
                else if (event.wheel.y < 0)
                {
                    scroll_offset = std::max(scroll_offset - 3, 0);
                }
                break;
            }

            case SDL_EVENT_MOUSE_BUTTON_DOWN:
            {
                needs_redraw = true;

                if (event.button.button == SDL_BUTTON_LEFT)
                {
                    int bx = static_cast<int>(event.button.x);
                    int by = static_cast<int>(event.button.y);
                    // Check if clicking on the context menu
                    if (context_menu.visible)
                    {
                        int idx = context_menu.hit_test(bx, by);
                        if (idx >= 0)
                        {
                            auto action = context_menu.items[idx].action;
                            context_menu.hide();
                            // Execute the menu action
                            if (action == xterm::InputAction::COPY && selection.has_selection)
                            {
                                std::lock_guard<std::mutex> lock(buffer_mutex);
                                std::string text = buffer.extract_text(selection, scroll_offset);
                                if (!text.empty())
                                    SDL_SetClipboardText(text.c_str());
                            }
                            else if (action == xterm::InputAction::PASTE)
                            {
                                if (SDL_HasClipboardText())
                                {
                                    char *clip = SDL_GetClipboardText();
                                    if (clip)
                                    {
                                        pty.write(std::string(clip));
                                        SDL_free(clip);
                                    }
                                }
                            }
                            else if (action == xterm::InputAction::SELECT_ALL)
                            {
                                std::lock_guard<std::mutex> lock(buffer_mutex);
                                selection.has_selection = true;
                                selection.active = false;
                                selection.start = {0, 0};
                                selection.end = {term_rows - 1, term_cols - 1};
                            }
                            break;
                        }
                        context_menu.hide();
                        break;
                    }

                    if (term_welcome_visible && !term_welcome_close_rect.empty() &&
                        term_welcome_close_rect.contains(bx, by))
                    {
                        term_welcome_visible = false;
                        break;
                    }

                    // Check if clicking on the scrollbar
                    int win_w, win_h;
                    SDL_GetWindowSize(SDL_GetWindowFromID(event.button.windowID), &win_w, &win_h);
                    int sb_size = 0;
                    {
                        std::lock_guard<std::mutex> lock(buffer_mutex);
                        sb_size = buffer.scrollback_size();
                    }
                    if (sb_size > 0 && bx >= ideShell.layout().workspace.w - SCROLLBAR_WIDTH - 2)
                    {
                        // Click on scrollbar: jump to position and start dragging
                        scrollbar_dragging = true;
                        term_welcome_visible = false;
                        if (!term_grab_cursor)
                            term_grab_cursor = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_MOVE);
                        if (term_grab_cursor)
                            SDL_SetCursor(term_grab_cursor);
                        int avail_h = std::max(1, ideShell.layout().workspace.h);
                        float click_ratio = 1.0f - (event.button.y / static_cast<float>(avail_h));
                        scroll_offset = static_cast<int>(click_ratio * sb_size);
                        if (scroll_offset < 0)
                            scroll_offset = 0;
                        if (scroll_offset > sb_size)
                            scroll_offset = sb_size;
                        break;
                    }

                    int col = std::clamp(bx / cell_w, 0, std::max(0, term_cols - 1));
                    int row = std::clamp(by / cell_h, 0, std::max(0, term_rows - 1));

                    // Double-click detection → select word
                    Uint64 now_tick = SDL_GetTicks();
                    if (now_tick - last_click_time < 400 &&
                        row == last_click_row && col == last_click_col)
                    {
                        // Double-click: select word under cursor
                        std::lock_guard<std::mutex> lock(buffer_mutex);
                        auto get_visual_cell = [&](int vrow, int c) -> xterm::Cell
                        {
                            int abs_line = vrow - scroll_offset;
                            if (abs_line < 0)
                            {
                                int sb_size = buffer.scrollback_size();
                                int sb_idx = sb_size + abs_line;
                                if (sb_idx >= 0 && sb_idx < sb_size)
                                {
                                    const auto &line = buffer.scrollback_line(sb_idx);
                                    if (c >= 0 && c < static_cast<int>(line.size()))
                                        return line[c];
                                }
                                return xterm::Cell{};
                            }
                            return buffer.get_cell(abs_line, c);
                        };
                        int lo_col = col, hi_col = col;
                        while (lo_col > 0)
                        {
                            xterm::Cell c = get_visual_cell(row, lo_col - 1);
                            if (c.ch == U' ' || c.ch == 0)
                                break;
                            lo_col--;
                        }
                        while (hi_col < term_cols - 1)
                        {
                            xterm::Cell c = get_visual_cell(row, hi_col + 1);
                            if (c.ch == U' ' || c.ch == 0)
                                break;
                            hi_col++;
                        }
                        selection.active = false;
                        selection.has_selection = true;
                        selection.start = {row, lo_col};
                        selection.end = {row, hi_col};
                        last_click_time = 0; // prevent triple-click
                    }
                    else
                    {
                        // Single click: start drag selection
                        selection.active = true;
                        selection.has_selection = true;
                        selection.start = {row, col};
                        selection.end = {row, col};
                        last_click_time = now_tick;
                        last_click_row = row;
                        last_click_col = col;
                    }
                }
                else if (event.button.button == SDL_BUTTON_RIGHT)
                {
                    // Right-click: show context menu
                    int win_w = 0, win_h = 0;
                    SDL_GetWindowSize(SDL_GetWindowFromID(event.button.windowID), &win_w, &win_h);
                    context_menu.show(static_cast<int>(event.button.x), static_cast<int>(event.button.y),
                                      selection.has_selection, win_w, win_h);
                }
                break;
            }

            case SDL_EVENT_MOUSE_MOTION:
            {
                // Update context menu hover
                if (context_menu.visible)
                {
                    int old_hover = context_menu.hover_index;
                    context_menu.hover_index = context_menu.hit_test(
                        static_cast<int>(event.motion.x), static_cast<int>(event.motion.y));
                    if (context_menu.hover_index != old_hover)
                        needs_redraw = true;
                }

                // Scrollbar drag & hover cursor
                {
                    int sb_size = 0;
                    {
                        std::lock_guard<std::mutex> lock(buffer_mutex);
                        sb_size = buffer.scrollback_size();
                    }
                    bool overBar = (sb_size > 0 && static_cast<int>(event.motion.x) >= ideShell.layout().workspace.w - SCROLLBAR_WIDTH - 4);
                    if (overBar != term_scrollbar_hovered)
                    {
                        term_scrollbar_hovered = overBar;
                        needs_redraw = true;
                    }
                    if (scrollbar_dragging && (event.motion.state & SDL_BUTTON_LMASK))
                    {
                        if (!term_grab_cursor)
                            term_grab_cursor = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_MOVE);
                        if (term_grab_cursor)
                            SDL_SetCursor(term_grab_cursor);
                        if (sb_size > 0 && ideShell.layout().workspace.h > 0)
                        {
                            int old_offset = scroll_offset;
                            int avail_h = std::max(1, ideShell.layout().workspace.h);
                            float click_ratio = 1.0f - (event.motion.y / static_cast<float>(avail_h));
                            scroll_offset = std::clamp(static_cast<int>(click_ratio * sb_size), 0, sb_size);
                            if (scroll_offset != old_offset)
                                needs_redraw = true;
                        }
                        break;
                    }
                    else if (overBar)
                    {
                        if (!term_hand_cursor)
                            term_hand_cursor = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_POINTER);
                        if (term_hand_cursor)
                            SDL_SetCursor(term_hand_cursor);
                    }
                    else
                    {
                        if (!term_arrow_cursor)
                            term_arrow_cursor = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_DEFAULT);
                        if (term_arrow_cursor)
                            SDL_SetCursor(term_arrow_cursor);
                    }
                }

                if (selection.active && (event.motion.state & SDL_BUTTON_LMASK))
                {
                    int col = static_cast<int>(event.motion.x) / cell_w;
                    int row = static_cast<int>(event.motion.y) / cell_h;
                    if (col < 0)
                        col = 0;
                    if (row < 0)
                        row = 0;
                    if (col >= term_cols)
                        col = term_cols - 1;
                    if (row >= term_rows)
                        row = term_rows - 1;
                    if (selection.end.row != row || selection.end.col != col)
                    {
                        selection.end = {row, col};
                        needs_redraw = true;
                    }
                }
                break;
            }

            case SDL_EVENT_MOUSE_BUTTON_UP:
            {
                needs_redraw = true;
                if (event.button.button == SDL_BUTTON_LEFT)
                {
                    scrollbar_dragging = false;
                    if (selection.active)
                    {
                        selection.active = false;
                        if (selection.start == selection.end)
                            selection.clear();
                    }
                }
                break;
            }

            default:
                break;
            }
            } while (SDL_PollEvent(&event));
        }

        // --- PTY output notification ---
        if (has_new_data.exchange(false))
        {
            needs_redraw = true;
        }

        // --- Update window title if changed ---
        {
            std::lock_guard<std::mutex> lock(title_mutex);
            if (window_title != last_window_title)
            {
                SDL_SetWindowTitle(renderer.get_window(), window_title.c_str());
                last_window_title = window_title;
            }
        }

        // --- Cursor blink ---
        now = std::chrono::steady_clock::now();
        ms_since_blink = std::chrono::duration_cast<std::chrono::milliseconds>(
                             now - last_blink)
                             .count();
        if (ms_since_blink >= CURSOR_BLINK_MS)
        {
            cursor_visible = !cursor_visible;
            last_blink = now;
            needs_redraw = true;
        }

        // --- IDE Mode Timer Ticks ---
        if (appMode == AppMode::IDE && layout)
        {
            if (layout->tick())
            {
                needs_redraw = true;
            }
        }

        if ((extensionOverlay && extensionOverlay->isActive()) || jellyField.hasActiveSprings())
        {
            Uint64 nowOverlay = SDL_GetTicks();
            float dt = static_cast<float>(nowOverlay - lastOverlayTick) / 1000.0f;
            if (dt >= (1.0f / 60.0f))
            {
                lastOverlayTick = nowOverlay;
                if (extensionOverlay && extensionOverlay->isActive())
                {
                    extensionOverlay->update(dt);
                    if (jellyField.isEnabled())
                    {
                        static std::vector<xterm::SurfaceImpulse> impulses;
                        impulses.clear();
                        extensionOverlay->drainImpulses(impulses);
                        for (const auto &imp : impulses)
                            jellyField.addImpulse(imp);

                        impulses.clear();
                        extensionOverlay->collectWeights(impulses);
                        jellyField.clearWeights();
                        for (const auto &w : impulses)
                            jellyField.addWeight(w.x, w.y, w.force, w.radiusPx);
                    }
                }
                else
                {
                    jellyField.clearWeights();
                }
                jellyField.update(dt);
                needs_redraw = true;
            }
        }

        // --- Render only when needed ---
        if (needs_redraw)
        {
            const auto frameT0 = std::chrono::steady_clock::now();
            needs_redraw = false;

            renderer.set_bar_cursor(appMode == AppMode::IDE, xterm::ThemeRegistry::instance().active().editor.cursor);

            if (appMode == AppMode::IDE && layout)
            {
                // IDE mode: render LayoutManager output into dedicated ide_buffer
                const auto &ideOutput = layout->render();

                for (int r = 0; r < (int)ideOutput.cells.size() && r < term_rows; r++)
                {
                    const auto &nextRow = ideOutput.cells[r];
                    int rowCols = std::min(term_cols, (int)nextRow.size());

                    // Fast check if entire row is unchanged
                    bool rowChanged = false;
                    for (int c = 0; c < rowCols; c++)
                    {
                        if (!ide_buffer.cell_at(r, c).visual_equals(nextRow[c]))
                        {
                            rowChanged = true;
                            break;
                        }
                    }
                    if (!rowChanged)
                    {
                        continue;
                    }

                    for (int c = 0; c < rowCols; c++)
                    {
                        const xterm::Cell &next = nextRow[c];
                        const xterm::Cell &prev = ide_buffer.cell_at(r, c);

                        // Skip redundant writes to preserve dirty-cell wins.
                        if (prev.visual_equals(next))
                        {
                            continue;
                        }

                        ide_buffer.set_cell(r, c, next);
                    }
                }

                // Position cursor from IDE
                ide_buffer.cursor_visible = true;
                bool showCursor = cursor_visible && ideOutput.cursorRow >= 0;
                if (showCursor)
                {
                    ide_buffer.cursor_row = ideOutput.cursorRow;
                    ide_buffer.cursor_col = ideOutput.cursorCol;
                }
                renderer.render(ide_buffer, showCursor, 0, nullptr);
            }
            else
            {
                // Terminal mode: render PTY output
                std::lock_guard<std::mutex> lock(buffer_mutex);
                renderer.render(buffer, cursor_visible, scroll_offset, &selection);
            }

            // --- Draw context menu (on top of everything, terminal mode only) ---
            if (appMode == AppMode::TERMINAL && context_menu.visible)
            {
                renderer.draw_context_menu(
                    context_menu.x, context_menu.y,
                    context_menu.width, context_menu.height,
                    context_menu.items.size(),
                    [&](int i) -> const char *
                    { return context_menu.items[i].label.c_str(); },
                    context_menu.hover_index);
            }

            // --- Draw sleek pixel scrollbar & minimalist welcome banner (terminal mode only) ---
            if (appMode == AppMode::TERMINAL)
            {
                const auto &wsRect = ideShell.layout().workspace;
                const auto &activeTheme = xterm::ThemeRegistry::instance().active();
                int sb_total = 0;
                {
                    std::lock_guard<std::mutex> lock(buffer_mutex);
                    sb_total = buffer.scrollback_size();
                }
                if (sb_total > 0)
                {
                    float visRatio = static_cast<float>(term_rows) / static_cast<float>(term_rows + sb_total);
                    float scrRatio = 1.0f - (static_cast<float>(scroll_offset) / static_cast<float>(sb_total));
                    uiRenderer.drawScrollbar(
                        {wsRect.x + wsRect.w - SCROLLBAR_WIDTH - 2, wsRect.y + 4, SCROLLBAR_WIDTH, std::max(16, wsRect.h - 8)},
                        visRatio, scrRatio, activeTheme, term_scrollbar_hovered || scrollbar_dragging);
                }

                if (term_welcome_visible && scroll_offset == 0 && sb_total == 0 && wsRect.w > 260)
                {
                    const std::string welcomeTxt = "Xell Shell   ·   :help   ·   :ide   ·   Ctrl+D";
                    int tw = uiRenderer.measureText(welcomeTxt, xterm::UIFontRole::UISmall).first;
                    int th = uiRenderer.lineHeight(xterm::UIFontRole::UISmall);
                    int pillW = std::min(wsRect.w - 28, tw + 54);
                    int pillH = 28;
                    xterm::PixelRect card{wsRect.x + wsRect.w - pillW - 14, wsRect.y + 10, pillW, pillH};
                    uiRenderer.fillRoundedRect(card, 7.0f, activeTheme.surfaces.sidebarBg.withAlpha(225));
                    uiRenderer.strokeRoundedRect(card, 7.0f, activeTheme.surfaces.borderSubtle, 1.0f);
                    uiRenderer.fillCircle(static_cast<float>(card.x + 13), static_cast<float>(card.y + pillH / 2), 3.0f, activeTheme.text.accent);
                    uiRenderer.drawText(card.x + 22, card.y + (pillH - th) / 2, welcomeTxt,
                                        xterm::UIFontRole::UISmall, activeTheme.text.secondary, pillW - 44);
                    xterm::PixelRect closeR{card.x + card.w - 22, card.y + (pillH - 16) / 2, 16, 16};
                    term_welcome_close_rect = {closeR.x - wsRect.x, closeR.y - wsRect.y, closeR.w, closeR.h};
                    float cx = closeR.x + 8.0f;
                    float cy = closeR.y + 8.0f;
                    uiRenderer.drawLineThick(cx - 3.0f, cy - 3.0f, cx + 3.0f, cy + 3.0f, 1.2f, activeTheme.text.muted);
                    uiRenderer.drawLineThick(cx + 3.0f, cy - 3.0f, cx - 3.0f, cy + 3.0f, 1.2f, activeTheme.text.muted);
                }
                else
                {
                    term_welcome_close_rect = {};
                }
            }

            // --- Draw borderless window chrome (top bar) & 5-zone IDE shell ---
            {
                int win_w = 0, win_h = 0;
                SDL_GetWindowSize(renderer.get_window(), &win_w, &win_h);
                const auto &activeTheme = xterm::ThemeRegistry::instance().active();

                xterm::ShellState shellState;
                shellState.ideMode = (appMode == AppMode::IDE);
                static bool lastWindowIconIdeMode = false;
                if (shellState.ideMode != lastWindowIconIdeMode)
                {
                    lastWindowIconIdeMode = shellState.ideMode;
                    xterm::FileIconRenderer::setWindowIcon(renderer.get_window(), shellState.ideMode);
                }
                shellState.aiVisible = ideShell.aiVisible();
                shellState.settingsOpen = settingsPanel.isOpen();
                if (layout)
                {
                    shellState.sidebarVisible = layout->sidebarVisible();
                    shellState.bottomVisible = layout->bottomPanelVisible();
                    shellState.dashboardVisible = layout->dashboardVisible();
                    shellState.activeActivity = layout->isFindReplaceActive() ? 1 : ((layout->sidebarView() == xterm::SidebarView::Git) ? 2 : 0);
                    shellState.status = layout->getShellStatusInfo();
                    shellState.autoSaveEnabled = layout->autoSaveEnabled();
                    shellState.recentFiles = layout->recentFiles();
                    shellState.recentFolders = layout->recentFolders();
                }

                std::string chromeTitle;
                {
                    std::lock_guard<std::mutex> lock(title_mutex);
                    chromeTitle = window_title;
                }
                if (shellState.ideMode && !shellState.status.title.empty())
                    chromeTitle = shellState.status.title + " — Xell IDE";

                uiRenderer.setFrameSize(win_w, win_h);
                windowChrome.render(uiRenderer, win_w, chromeTitle, activeTheme);
                if (shellState.ideMode && layout)
                {
                    layout->tickNotebooks();
                    layout->renderPixelChrome(uiRenderer, ideShell.layout().workspace, activeTheme);
                    if (settingsPanel.isOpen())
                        settingsPanel.render(uiRenderer, ideShell.layout().workspace, activeTheme);
                }
                ideShell.render(uiRenderer, shellState, activeTheme);
                uiRenderer.drawFrostedGlassOverlay(win_w, win_h, activeTheme,
                                                   xterm::ThemeManager::instance().visualSettings().frostedGrainPct);

                const bool isMaximized = (SDL_GetWindowFlags(renderer.get_window()) & SDL_WINDOW_MAXIMIZED) != 0;
                const float winCornerR = isMaximized ? 0.0f : 12.0f;
                if (winCornerR > 0.0f)
                {
                    uiRenderer.maskRoundedWindowCorners(win_w, win_h, winCornerR);
                    uiRenderer.strokeRoundedRect({0, 0, win_w, win_h}, winCornerR, activeTheme.surfaces.borderStrong, 1.2f);
                }
                else
                {
                    uiRenderer.strokeRoundedRect({0, 0, win_w, win_h}, 0.0f, activeTheme.surfaces.borderSubtle, 1.0f);
                }
            }

            if (extensionOverlay && extensionOverlay->isActive())
            {
                int ovW = 0, ovH = 0;
                SDL_GetWindowSize(renderer.get_window(), &ovW, &ovH);
                const bool isIde = (appMode == AppMode::IDE);
                {
                    static std::vector<xterm::SurfaceRect> surfaces;
                    surfaces.clear();
                    int cw = 8, ch = 16;
                    renderer.get_cell_size(cw, ch);

                    const xterm::ScreenBuffer *activeBuf = &buffer;
                    int originX = 0;
                    int originY = topBarH;

                    if (isIde)
                    {
                        activeBuf = &ide_buffer;
                        const auto &sh = ideShell.layout();
                        originX = sh.workspace.x;
                        originY = sh.workspace.y;

                        // Panel tops with stable IDs from real rendered layout (zero hardcoding)
                        surfaces.push_back({0x1001ULL, static_cast<float>(sh.topBar.x), static_cast<float>(sh.topBar.y + sh.topBar.h), static_cast<float>(sh.topBar.w), 2.0f, xterm::SurfaceKind::PanelTop});
                        surfaces.push_back({0x1002ULL, static_cast<float>(sh.statusBar.x), static_cast<float>(sh.statusBar.y), static_cast<float>(sh.statusBar.w), 2.0f, xterm::SurfaceKind::PanelTop});
                        if (layout)
                            layout->collectLayoutSurfaces(sh.workspace, surfaces);
                        if (sh.activityBar.w > 0)
                        {
                            // Active activity bar button upper surface(s)
                            const auto &actRects = ideShell.activityRects();
                            const bool actOn[6] = {
                                layout && layout->sidebarVisible() && layout->sidebarView() == xterm::SidebarView::Explorer,
                                false,
                                layout && layout->sidebarVisible() && layout->sidebarView() == xterm::SidebarView::Git,
                                false,
                                layout && layout->dashboardVisible(),
                                settingsPanel.isOpen()};
                            for (int ai = 0; ai < 6; ++ai)
                            {
                                if (actOn[ai] && actRects[static_cast<std::size_t>(ai)].w > 0)
                                {
                                    const xterm::PixelRect &ab = actRects[static_cast<std::size_t>(ai)];
                                    surfaces.push_back({0x10050ULL + static_cast<std::uint64_t>(ai),
                                                        static_cast<float>(ab.x), static_cast<float>(ab.y),
                                                        static_cast<float>(ab.w), 2.0f, xterm::SurfaceKind::PanelTop});
                                }
                            }
                        }
                        if (sh.aiPanel.w > 0)
                        {
                            surfaces.push_back({0x1003ULL, static_cast<float>(sh.aiPanel.x), static_cast<float>(sh.aiPanel.y), static_cast<float>(sh.aiPanel.w), 2.0f, xterm::SurfaceKind::PanelTop});
                            const auto &comp = ideShell.aiPanel().composerRect();
                            if (comp.w > 0)
                                surfaces.push_back({0x1006ULL, static_cast<float>(comp.x), static_cast<float>(comp.y), static_cast<float>(comp.w), 2.0f, xterm::SurfaceKind::PanelTop});
                        }
                    }
                    else
                    {
                        surfaces.push_back({0x1001ULL, 0.0f, static_cast<float>(topBarH), static_cast<float>(ovW), 2.0f, xterm::SurfaceKind::PanelTop});
                    }

                    // Extract real non-empty text/code lines from the active ScreenBuffer.
                    // In IDE mode with sidebar open, only emit the active/highlighted file row
                    // in the sidebar, plus visible code lines in the editor columns.
                    const int bufRows = activeBuf->get_rows();
                    const int bufCols = activeBuf->get_cols();
                    const int sbCols = (isIde && layout && layout->sidebarVisible()) ? layout->sidebarWidthCols() : 0;
                    const xterm::Color sbBg = activeBuf->cell_at(std::min(2, bufRows - 1), 0).bg;
                    int lastEmittedRow = -10;
                    for (int r = 0; r < bufRows; ++r)
                    {
                        if (sbCols > 0)
                        {
                            const auto &sbCell = activeBuf->cell_at(r, std::min(2, sbCols - 1));
                            if (sbCell.bg.r != sbBg.r || sbCell.bg.g != sbBg.g || sbCell.bg.b != sbBg.b)
                            {
                                float fileY = static_cast<float>(originY + r * ch);
                                surfaces.push_back({0x200000ULL + static_cast<std::uint64_t>(r), static_cast<float>(originX + 4), fileY, static_cast<float>(std::max(24, sbCols * cw - 8)), 2.0f, xterm::SurfaceKind::PanelTop});
                            }
                        }

                        // Split row into contiguous non-whitespace segments (ignoring <= 2-space word gaps,
                        // never treating leading/trailing/wide whitespace as walkable).
                        if (r - lastEmittedRow >= 2)
                        {
                            bool emittedOnRow = false;
                            int c = sbCols;
                            while (c < bufCols)
                            {
                                while (c < bufCols && (activeBuf->cell_at(r, c).ch == U' ' || activeBuf->cell_at(r, c).ch == 0))
                                    ++c;
                                if (c >= bufCols)
                                    break;

                                int segStart = c;
                                int segEnd = c;
                                int spaceRun = 0;
                                while (c < bufCols)
                                {
                                    char32_t ch32 = activeBuf->cell_at(r, c).ch;
                                    if (ch32 == U' ' || ch32 == 0)
                                    {
                                        ++spaceRun;
                                        if (spaceRun >= 3)
                                            break;
                                    }
                                    else
                                    {
                                        spaceRun = 0;
                                        segEnd = c;
                                    }
                                    ++c;
                                }

                                if (segEnd - segStart + 1 >= 3)
                                {
                                    float lineX = static_cast<float>(originX + segStart * cw);
                                    float lineY = static_cast<float>(originY + r * ch);
                                    float lineW = static_cast<float>((segEnd - segStart + 1) * cw);
                                    std::uint64_t segId = 0x100000ULL + (static_cast<std::uint64_t>(r) << 12) + static_cast<std::uint64_t>(segStart);
                                    surfaces.push_back({segId, lineX, lineY, lineW, static_cast<float>(ch), xterm::SurfaceKind::CodeLineWalkable});
                                    emittedOnRow = true;
                                }
                            }
                            if (emittedOnRow)
                                lastEmittedRow = r;
                        }
                    }

                    // OutputBurst: streaming PTY output, filtered against echo/spinner noise.
                    {
                        static double burstWindowStart = 0.0, lastBurstSec = -1.0e9;
                        const double nowS = steadyNowSec();
                        const unsigned bytes = g_ptyBytes.load(std::memory_order_relaxed);
                        const unsigned lines = g_ptyLines.load(std::memory_order_relaxed);
                        if (bytes == 0)
                            burstWindowStart = nowS;
                        else if (nowS - burstWindowStart > 0.5)
                        {   // slow trickle (spinner / prompt): drop it
                            g_ptyBytes.store(0, std::memory_order_relaxed);
                            g_ptyLines.store(0, std::memory_order_relaxed);
                            burstWindowStart = nowS;
                        }
                        else if (nowS - lastBurstSec >= 0.25 && (bytes >= 32 || lines >= 2))
                        {
                            g_ptyBytes.store(0, std::memory_order_relaxed);
                            g_ptyLines.store(0, std::memory_order_relaxed);
                            burstWindowStart = nowS;
                            if (nowS - g_lastTextEditedSec >= 0.08) // not just the echo of a keystroke
                            {
                                lastBurstSec = nowS;
                                const float n = static_cast<float>(std::max<unsigned>(lines, bytes / 80u));
                                const float intensity = std::min(1.0f, std::log2(1.0f + n) / 5.0f);
                                const float bx = static_cast<float>(originX + activeBuf->cursor_col * cw);
                                const float by = static_cast<float>(originY + activeBuf->cursor_row * ch);
                                extensionOverlay->onEvent({xterm::IdeExtensionEvent::Type::OutputBurst, bx, by, true, intensity});
                            }
                        }
                    }

                    // Cursor obstacle + CaretMoved tracking
                    if (activeBuf->cursor_visible)
                    {
                        float curX = static_cast<float>(originX + activeBuf->cursor_col * cw);
                        float curY = static_cast<float>(originY + activeBuf->cursor_row * ch);
                        surfaces.push_back({0x2001ULL, curX, curY, static_cast<float>(cw * 2), static_cast<float>(ch), xterm::SurfaceKind::Obstacle});

                        static int lastCaretRow = -1;
                        static int lastCaretCol = -1;
                        static bool lastCaretIde = false;
                        if (activeBuf->cursor_row != lastCaretRow || activeBuf->cursor_col != lastCaretCol || isIde != lastCaretIde)
                        {
                            lastCaretRow = activeBuf->cursor_row;
                            lastCaretCol = activeBuf->cursor_col;
                            lastCaretIde = isIde;
                            extensionOverlay->onEvent({xterm::IdeExtensionEvent::Type::CaretMoved, curX, curY, true});
                        }
                    }

                    extensionOverlay->onLayoutChanged(surfaces.data(), surfaces.size());
                }
                extensionOverlay->renderOverlay(renderer.get_sdl_renderer(), ovW, ovH);
            }

            renderer.present();

            if (benchMaxFrames > 0)
            {
                const auto frameT1 = std::chrono::steady_clock::now();
                double ms = std::chrono::duration<double, std::milli>(frameT1 - frameT0).count();
                benchFrameMs.push_back(ms);
                ++benchFrameCount;

                if (benchDirEnv && layout)
                {
                    if (benchFrameCount == 40)
                    {
                        std::cout << "[BENCH_MEM] phase=baseline rss_mb=" << readRssMb() << "\n";
                        int opened = 0;
                        for (const auto &entry : fs::directory_iterator(benchDirEnv))
                        {
                            if (entry.is_regular_file())
                            {
                                layout->openFile(entry.path().string());
                                ++opened;
                            }
                        }
                        std::cout << "[BENCH_MEM] phase=opened_all files=" << opened << " rss_mb=" << readRssMb() << "\n";
                    }
                    else if (benchFrameCount > 40 && benchFrameCount < 140)
                    {
                        if (auto *v = layout->activeEditor().currentView())
                            v->scrollTo((benchFrameCount - 40) * 35);
                    }
                    else if (benchFrameCount == 140)
                    {
                        std::cout << "[BENCH_MEM] phase=after_scroll rss_mb=" << readRssMb() << "\n";
                        while (layout->activeEditor().tabCount() > 0)
                            layout->activeEditor().closeTabByIndex(0);
                        std::cout << "[BENCH_MEM] phase=closed_all rss_mb=" << readRssMb() << "\n";
                    }
                }

                if (benchFrameCount >= benchMaxFrames)
                    running.store(false);
            }
        }
    }

    // --- Cleanup ---
    if (benchMaxFrames > 0 && !benchFrameMs.empty())
    {
        std::sort(benchFrameMs.begin(), benchFrameMs.end());
        double sum = 0.0;
        for (double v : benchFrameMs) sum += v;
        double avg = sum / static_cast<double>(benchFrameMs.size());
        double p95 = benchFrameMs[static_cast<std::size_t>(benchFrameMs.size() * 0.95)];
        double maxv = benchFrameMs.back();
        std::cout << "[BENCH] frames=" << benchFrameMs.size()
                  << " avg_ms=" << avg
                  << " p95_ms=" << p95
                  << " max_ms=" << maxv
                  << " est_fps=" << (avg > 0.0 ? 1000.0 / avg : 0.0) << "\n";
    }
    if (extensionOverlay)
    {
        extensionOverlay->shutdown();
        extensionOverlay.reset();
    }
    running.store(false);
    if (reader_thread.joinable())
        reader_thread.join();

    if (terminal_started)
        pty.kill();

    if (layout)
    {
        layout->shutdownCursors();
        layout.reset();
    }

    if (term_arrow_cursor)
        SDL_DestroyCursor(term_arrow_cursor);
    if (term_hand_cursor)
        SDL_DestroyCursor(term_hand_cursor);
    if (term_grab_cursor)
        SDL_DestroyCursor(term_grab_cursor);

    ideShell.shutdown();
    xterm::EditorMinimap::shutdown();
    xterm::FileIconRenderer::instance().shutdown();
    uiRenderer.shutdown();
    backdropBlur.shutdown();
    renderer.shutdown();

    std::cout << "[Xell Terminal] Goodbye.\n";
    return 0;
}
