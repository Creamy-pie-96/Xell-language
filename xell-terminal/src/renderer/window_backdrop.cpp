#include "window_backdrop.hpp"

#include <SDL3/SDL.h>

#ifdef _WIN32
#include <windows.h>
#elif defined(__linux__)
#include <dlfcn.h>
#include <cstdint>
#endif

namespace xterm
{
#ifdef __APPLE__
    void applyMacWindowBackdrop(SDL_Window *window, bool darkMode, bool blurEnabled);
#endif

    void applyWindowBackdrop(SDL_Window *window, bool darkMode, bool blurEnabled)
    {
        if (!window)
            return;

        SDL_PropertiesID props = SDL_GetWindowProperties(window);
        if (!props)
            return;

#ifdef _WIN32
        void *hwndPtr = SDL_GetPointerProperty(props, SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr);
        if (!hwndPtr)
            return;

        HWND hwnd = static_cast<HWND>(hwndPtr);
        HMODULE dwm = LoadLibraryA("dwmapi.dll");
        if (!dwm)
            return;

        using DwmSetWindowAttributeFn = HRESULT(WINAPI *)(HWND, DWORD, LPCVOID, DWORD);
        auto pDwmSetWindowAttribute =
            reinterpret_cast<DwmSetWindowAttributeFn>(GetProcAddress(dwm, "DwmSetWindowAttribute"));
        if (pDwmSetWindowAttribute)
        {
            constexpr DWORD kDwmwaUseImmersiveDarkMode = 20;
            constexpr DWORD kDwmwaSystemBackdropType = 38;
            constexpr int kDwmsbtNone = 1;
            constexpr int kDwmsbtTransientWindow = 3; // Acrylic

            BOOL useDark = darkMode ? TRUE : FALSE;
            pDwmSetWindowAttribute(hwnd, kDwmwaUseImmersiveDarkMode, &useDark, sizeof(useDark));

            int backdrop = blurEnabled ? kDwmsbtTransientWindow : kDwmsbtNone;
            pDwmSetWindowAttribute(hwnd, kDwmwaSystemBackdropType, &backdrop, sizeof(backdrop));
        }
        FreeLibrary(dwm);
#elif defined(__linux__)
        (void)darkMode;
        void *xdisplay = SDL_GetPointerProperty(props, SDL_PROP_WINDOW_X11_DISPLAY_POINTER, nullptr);
        Sint64 xwindow = SDL_GetNumberProperty(props, SDL_PROP_WINDOW_X11_WINDOW_NUMBER, 0);
        if (!xdisplay || xwindow == 0)
            return; // Wayland compositors blur SDL_WINDOW_TRANSPARENT windows natively

        void *x11 = dlopen("libX11.so.6", RTLD_LAZY);
        if (!x11)
            return;

        using XInternAtomFn = unsigned long (*)(void *, const char *, int);
        using XChangePropertyFn = int (*)(void *, unsigned long, unsigned long, unsigned long, int, int,
                                          const unsigned char *, int);
        using XDeletePropertyFn = int (*)(void *, unsigned long, unsigned long);
        using XFlushFn = int (*)(void *);

        auto pXInternAtom = reinterpret_cast<XInternAtomFn>(dlsym(x11, "XInternAtom"));
        auto pXChangeProperty = reinterpret_cast<XChangePropertyFn>(dlsym(x11, "XChangeProperty"));
        auto pXDeleteProperty = reinterpret_cast<XDeletePropertyFn>(dlsym(x11, "XDeleteProperty"));
        auto pXFlush = reinterpret_cast<XFlushFn>(dlsym(x11, "XFlush"));

        if (pXInternAtom)
        {
            unsigned long blurAtom = pXInternAtom(xdisplay, "_KDE_NET_WM_BLUR_BEHIND_REGION", 0);
            unsigned long cardinalAtom = pXInternAtom(xdisplay, "CARDINAL", 0);
            if (blurAtom != 0)
            {
                if (blurEnabled && pXChangeProperty && cardinalAtom != 0)
                {
                    constexpr int kPropModeReplace = 0;
                    uint32_t region = 0;
                    pXChangeProperty(xdisplay,
                                     static_cast<unsigned long>(xwindow),
                                     blurAtom,
                                     cardinalAtom,
                                     32,
                                     kPropModeReplace,
                                     reinterpret_cast<const unsigned char *>(&region),
                                     1);
                }
                else if (!blurEnabled && pXDeleteProperty)
                {
                    pXDeleteProperty(xdisplay, static_cast<unsigned long>(xwindow), blurAtom);
                }
                if (pXFlush)
                    pXFlush(xdisplay);
            }
        }
        dlclose(x11);
#elif defined(__APPLE__)
        applyMacWindowBackdrop(window, darkMode, blurEnabled);
#else
        (void)darkMode;
        (void)blurEnabled;
#endif
    }

} // namespace xterm
