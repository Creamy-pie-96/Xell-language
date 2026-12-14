#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>

struct SDL_Window;
struct SDL_Renderer;

namespace xterm
{
    enum class SurfaceKind : std::uint8_t
    {
        PanelTop = 0,
        CodeLineWalkable = 1,
        Obstacle = 2
    };

    struct SurfaceRect
    {
        std::uint64_t id = 0;
        float x = 0.0f;
        float y = 0.0f;
        float w = 0.0f;
        float h = 0.0f;
        SurfaceKind kind = SurfaceKind::PanelTop;
    };

    struct IdeExtensionEvent
    {
        enum class Type : std::uint8_t
        {
            CursorMoved = 0,
            CaretMoved,
            TextEdited,
            FileSaved,
            BuildStarted,
            BuildCompleted,
            DiagnosticRaised,
            BreakpointHit,
            DebugContinued,
            LayoutChanged,
            OutputBurst // streaming terminal/build output; value = intensity 0..1
        };

        Type type = Type::LayoutChanged;
        float x = 0.0f;
        float y = 0.0f;
        bool ok = true;
        float value = 1.0f; // event intensity (OutputBurst)
    };

    struct SurfaceImpulse
    {
        std::uint64_t surfaceId = 0;
        float x = 0.0f;
        float y = 0.0f;
        float force = 0.0f;
        float radiusPx = 72.0f;
    };

    /// Pet-agnostic extension overlay interface.
    /// The IDE and language core emit generic layout/lifecycle events without
    /// knowing anything about what extensions consume them.
    class IExtensionOverlay
    {
    public:
        virtual ~IExtensionOverlay() = default;

        virtual bool init(SDL_Window *window, SDL_Renderer *renderer) = 0;
        virtual void shutdown() = 0;

        virtual void onEvent(const IdeExtensionEvent &event) = 0;
        virtual void onLayoutChanged(const SurfaceRect *rects, std::size_t count) = 0;
        virtual void onConfigChanged(const char * /*key*/, bool /*value*/) {}
        virtual void onConfigChanged(const char * /*key*/, float /*value*/) {}
        virtual bool isActive() const { return true; }
        virtual void drainImpulses(std::vector<SurfaceImpulse> & /*out*/) {}
        virtual void collectWeights(std::vector<SurfaceImpulse> & /*out*/) const {}
        using VisualOffsetFn = std::function<float(float x, float y)>;
        virtual void setVisualOffsetSampler(VisualOffsetFn /*fn*/) {}

        virtual void update(float dtSeconds) = 0;
        virtual void renderOverlay(SDL_Renderer *renderer, int width, int height) = 0;
    };
} // namespace xterm
