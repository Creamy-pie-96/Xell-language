#import <Cocoa/Cocoa.h>
#include <SDL3/SDL.h>

namespace xterm
{
    void applyMacWindowBackdrop(SDL_Window *window, bool darkMode, bool blurEnabled)
    {
        if (!window)
            return;
        SDL_PropertiesID props = SDL_GetWindowProperties(window);
        if (!props)
            return;

        NSWindow *nsWin = (__bridge NSWindow *)SDL_GetPointerProperty(props, SDL_PROP_WINDOW_COCOA_WINDOW_POINTER, nullptr);
        if (!nsWin || !nsWin.contentView)
            return;

        nsWin.appearance = [NSAppearance appearanceNamed:(darkMode ? NSAppearanceNameDarkAqua : NSAppearanceNameAqua)];
        nsWin.opaque = NO;
        nsWin.backgroundColor = [NSColor clearColor];

        static constexpr NSInteger kBackdropTag = 0x58454C4C; // 'XELL'
        NSView *content = nsWin.contentView;
        NSVisualEffectView *existing = [content viewWithTag:kBackdropTag];

        if (!blurEnabled)
        {
            if (existing)
                [existing removeFromSuperview];
            return;
        }

        if (!existing)
        {
            NSVisualEffectView *fx = [[NSVisualEffectView alloc] initWithFrame:content.bounds];
            fx.tag = kBackdropTag;
            fx.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
            fx.blendingMode = NSVisualEffectBlendingModeBehindWindow;
            fx.material = NSVisualEffectMaterialHUDWindow;
            fx.state = NSVisualEffectStateActive;
            [content addSubview:fx positioned:NSWindowBelow relativeTo:nil];
        }
        else
        {
            existing.state = NSVisualEffectStateActive;
        }
    }
} // namespace xterm
