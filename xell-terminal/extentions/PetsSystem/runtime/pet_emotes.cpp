#include "pet_emotes.hpp"

#include "pet_renderer.hpp"

#include <glad/glad.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iostream>

namespace xell::pets
{
    namespace
    {
        // Fullscreen triangle, no vertex buffers.
        const char *kEmoteVertexShader = R"(#version 450 core
out vec2 v_uv;
void main()
{
    vec2 p = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
    v_uv = p * 2.0 - 1.0;
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
)";

        // SDF artwork. Straight alpha; rgb stays meaningful where alpha is 0 so linear
        // filtering never produces a dark fringe when the sprite is scaled.
        const char *kEmoteFragmentShader = R"(#version 450 core
in vec2 v_uv;
uniform int u_Kind;   // 0 heart, 1 Z, 2 pop ring, 3 puff, 4 spark, 5 note
uniform float u_Px;   // one texel in uv units
out vec4 o_Color;

float dot2(vec2 v) { return dot(v, v); }

// Inigo Quilez' exact heart SDF (tip at the origin, lobes up, ~1.1 tall).
float sdHeart(vec2 p)
{
    p.x = abs(p.x);
    if (p.y + p.x > 1.0)
        return sqrt(dot2(p - vec2(0.25, 0.75))) - sqrt(2.0) / 4.0;
    return sqrt(min(dot2(p - vec2(0.0, 1.0)), dot2(p - 0.5 * max(p.x + p.y, 0.0)))) * sign(p.x - p.y);
}

// Inigo Quilez' n-pointed star (m between 2 and n sets how pinched it is).
float sdStar(vec2 p, float r, int n, float m)
{
    float an = 3.141593 / float(n);
    float en = 3.141593 / m;
    vec2 acs = vec2(cos(an), sin(an));
    vec2 ecs = vec2(cos(en), sin(en));
    float bn = mod(atan(p.x, p.y), 2.0 * an) - an;
    p = length(p) * vec2(cos(bn), abs(sin(bn)));
    p -= r * acs;
    p += ecs * clamp(-dot(p, ecs), 0.0, r * acs.y / ecs.y);
    return length(p) * sign(p.x);
}

float smin(float a, float b, float k)
{
    float h = clamp(0.5 + 0.5 * (b - a) / k, 0.0, 1.0);
    return mix(b, a, h) - k * h * (1.0 - h);
}

float sdSegment(vec2 p, vec2 a, vec2 b)
{
    vec2 pa = p - a, ba = b - a;
    float h = clamp(dot(pa, ba) / dot(ba, ba), 0.0, 1.0);
    return length(pa - ba * h);
}

// fill inside d<0, a light outline band, then a soft glow that fades out before the sprite edge
vec4 compose(float d, float aa, vec3 fill, float outlineW, vec3 outlineCol, float glowK, float glowA, float window)
{
    float fillA = 1.0 - smoothstep(-aa, aa, d);
    float lineA = 1.0 - smoothstep(outlineW - aa, outlineW + aa, d);
    float glow = glowA * exp(-max(d - outlineW, 0.0) * glowK) * window;
    return vec4(mix(outlineCol, fill, fillA), max(lineA, glow));
}

void main()
{
    vec2 uv = v_uv;
    float window = 1.0 - smoothstep(0.80, 0.98, max(abs(uv.x), abs(uv.y)));

    if (u_Kind == 0)
    {
        const float k = 0.72;
        vec2 p = uv * k + vec2(0.0, 0.52);
        float aa = u_Px * k * 1.1;
        float d = sdHeart(p);

        vec3 fill = mix(vec3(0.90, 0.16, 0.36), vec3(1.00, 0.56, 0.68), smoothstep(0.0, 1.05, p.y));
        fill *= 0.78 + 0.22 * smoothstep(0.0, -0.16, d);                      // rounded rim shading
        float gloss = 1.0 - smoothstep(0.0, 0.04 + aa, length((p - vec2(-0.21, 0.80)) * vec2(1.0, 1.55)) - 0.07);
        float glint = 1.0 - smoothstep(0.0, 2.0 * aa, length(p - vec2(0.27, 0.86)) - 0.035);
        fill = mix(fill, vec3(1.0), 0.75 * gloss);
        fill = mix(fill, vec3(1.0), 0.60 * glint);
        o_Color = compose(d, aa, fill, 0.055, vec3(1.0, 0.95, 0.97), 16.0, 0.35, window);
    }
    else if (u_Kind == 1)
    {
        const float k = 0.86;
        vec2 p = uv * k;
        float aa = u_Px * k * 1.1;
        const float r = 0.12;
        float d = min(min(sdSegment(p, vec2(-0.42, 0.44), vec2(0.42, 0.44)),
                          sdSegment(p, vec2(0.42, 0.44), vec2(-0.42, -0.44))),
                      sdSegment(p, vec2(-0.42, -0.44), vec2(0.42, -0.44))) - r;

        vec3 fill = mix(vec3(0.47, 0.64, 1.00), vec3(0.82, 0.78, 1.00), smoothstep(-0.6, 0.6, p.y));
        fill *= 0.80 + 0.20 * smoothstep(0.0, -r, d);                         // rounded stroke
        fill += 0.10 * smoothstep(-0.2, 0.5, p.y);                             // soft top light
        o_Color = compose(d, aa, fill, 0.06, vec3(0.97, 0.97, 1.0), 14.0, 0.30, window);
    }
    else if (u_Kind == 3)
    {
        // puff: a soft little cloud of breath, three lobes melted together
        const float k = 0.95;
        vec2 p = uv * k;
        float aa = u_Px * k * 1.1;
        float d = smin(smin(length(p - vec2(-0.34, -0.10)) - 0.30, length(p - vec2(0.02, 0.10)) - 0.40, 0.12),
                       length(p - vec2(0.36, -0.12)) - 0.27, 0.12);
        d = max(d, -(p.y + 0.40)); // flat-ish bottom
        vec3 fill = mix(vec3(0.80, 0.84, 0.92), vec3(1.0), smoothstep(-0.35, 0.45, p.y));
        fill *= 0.86 + 0.14 * smoothstep(0.0, -0.18, d);
        float gloss = 1.0 - smoothstep(0.0, 0.05 + aa, length((p - vec2(-0.06, 0.30)) * vec2(1.0, 1.8)) - 0.08);
        fill = mix(fill, vec3(1.0), 0.6 * gloss);
        o_Color = compose(d, aa, fill, 0.055, vec3(0.42, 0.46, 0.56), 14.0, 0.22, window);
    }
    else if (u_Kind == 4)
    {
        // spark: a pinched four-point star, hot core, orange rim
        const float k = 1.05;
        vec2 p = uv * k;
        float aa = u_Px * k * 1.1;
        float d = sdStar(p, 0.80, 4, 2.9) - 0.03;
        float r = length(p);
        vec3 fill = mix(vec3(1.0, 0.97, 0.70), vec3(1.0, 0.56, 0.14), smoothstep(0.0, 0.75, r));
        fill = mix(fill, vec3(1.0), 1.0 - smoothstep(0.0, 0.16 + aa, r)); // white-hot centre
        o_Color = compose(d, aa, fill, 0.05, vec3(1.0, 0.98, 0.90), 9.0, 0.45, window);
    }
    else if (u_Kind == 5)
    {
        // note: an eighth note, tilted head, stem and a curled flag
        const float k = 1.0;
        vec2 p = uv * k;
        float aa = u_Px * k * 1.1;
        vec2 c = p - vec2(-0.18, -0.46);
        float cs = cos(0.45), sn = sin(0.45);
        c = vec2(cs * c.x + sn * c.y, -sn * c.x + cs * c.y);
        float dHead = (length(c * vec2(1.0, 1.45)) - 0.25) / 1.45;
        float dStem = sdSegment(p, vec2(0.05, -0.44), vec2(0.05, 0.62)) - 0.055;
        float dFlag = min(sdSegment(p, vec2(0.05, 0.62), vec2(0.30, 0.42)),
                          sdSegment(p, vec2(0.30, 0.42), vec2(0.34, 0.14))) - 0.05;
        float d = smin(min(dStem, dFlag), dHead, 0.06);
        vec3 fill = mix(vec3(0.22, 0.74, 0.66), vec3(0.56, 0.96, 0.86), smoothstep(-0.7, 0.7, p.y));
        fill *= 0.82 + 0.18 * smoothstep(0.0, -0.10, d);
        float gloss = 1.0 - smoothstep(0.0, 0.03 + aa, length(c - vec2(-0.08, 0.10)) - 0.05);
        fill = mix(fill, vec3(1.0), 0.7 * gloss);
        o_Color = compose(d, aa, fill, 0.055, vec3(0.95, 1.0, 0.98), 14.0, 0.30, window);
    }
    else
    {
        float aa = u_Px * 1.1;
        float ring = abs(length(uv) - 0.60) - 0.05;
        float dots = 1.0e9;
        for (int i = 0; i < 6; ++i)
        {
            float a = 6.2831853 * float(i) / 6.0 + 0.26;
            dots = min(dots, length(uv - 0.84 * vec2(cos(a), sin(a))) - 0.07);
        }
        float d = min(ring, dots);
        float a = max(1.0 - smoothstep(-aa, aa, d), 0.4 * exp(-max(d, 0.0) * 18.0) * window);
        o_Color = vec4(1.0, 1.0, 1.0, a);
    }
}
)";

        GLuint compile(GLenum type, const char *src)
        {
            GLuint id = glCreateShader(type);
            glShaderSource(id, 1, &src, nullptr);
            glCompileShader(id);
            GLint ok = 0;
            glGetShaderiv(id, GL_COMPILE_STATUS, &ok);
            if (!ok)
            {
                char log[1024];
                glGetShaderInfoLog(id, sizeof(log), nullptr, log);
                std::cerr << "[PetEmotes] shader compile error: " << log << "\n";
                glDeleteShader(id);
                return 0;
            }
            return id;
        }

        float easeOutCubic(float x)
        {
            const float u = 1.0f - std::clamp(x, 0.0f, 1.0f);
            return 1.0f - u * u * u;
        }

        float easeOutBack(float x)
        {
            constexpr float c1 = 1.70158f, c3 = c1 + 1.0f;
            const float u = std::clamp(x, 0.0f, 1.0f) - 1.0f;
            return 1.0f + c3 * u * u * u + c1 * u * u;
        }

        constexpr float kTwoPi = 6.28318530718f;
        const glm::vec3 kHeartRingTint{1.0f, 0.42f, 0.60f}; // saturated enough to read on light themes too
        const glm::vec3 kZeeRingTint{0.52f, 0.62f, 1.0f};
        const glm::vec3 kSparkRingTint{1.0f, 0.62f, 0.20f};
        const glm::vec3 kNoteRingTint{0.30f, 0.80f, 0.70f};
    } // namespace

    EmoteSystem::~EmoteSystem()
    {
        shutdown();
    }

    bool EmoteSystem::init(PetRenderer &glOwner, SDL_Renderer *renderer, float displaySizePx)
    {
        shutdown();
        if (!renderer || !glOwner.isReady())
            return false;

        // Bake near the largest on-screen size (a popping heart's ring), so scaling stays crisp.
        const int size = std::clamp(static_cast<int>(std::lround(displaySizePx * 0.6f)), 32, 128);

        SDL_Window *prevWin = SDL_GL_GetCurrentWindow();
        SDL_GLContext prevCtx = SDL_GL_GetCurrentContext();
        glOwner.makeCurrent();

        std::array<std::vector<std::uint8_t>, SpriteCount> pixels;
        bool ok = false;
        GLuint vs = compile(GL_VERTEX_SHADER, kEmoteVertexShader);
        GLuint fs = compile(GL_FRAGMENT_SHADER, kEmoteFragmentShader);
        GLuint prog = 0, vao = 0, fbo = 0, tex = 0;
        if (vs && fs)
        {
            prog = glCreateProgram();
            glAttachShader(prog, vs);
            glAttachShader(prog, fs);
            glLinkProgram(prog);
            GLint linked = 0;
            glGetProgramiv(prog, GL_LINK_STATUS, &linked);
            if (!linked)
            {
                char log[1024];
                glGetProgramInfoLog(prog, sizeof(log), nullptr, log);
                std::cerr << "[PetEmotes] program link error: " << log << "\n";
            }
            else
            {
                glGenVertexArrays(1, &vao);
                glGenTextures(1, &tex);
                glBindTexture(GL_TEXTURE_2D, tex);
                glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, size, size, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
                glGenFramebuffers(1, &fbo);
                glBindFramebuffer(GL_FRAMEBUFFER, fbo);
                glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
                if (glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE)
                {
                    glViewport(0, 0, size, size);
                    glDisable(GL_DEPTH_TEST);
                    glDisable(GL_BLEND);
                    glUseProgram(prog);
                    glUniform1f(glGetUniformLocation(prog, "u_Px"), 2.0f / static_cast<float>(size));
                    const GLint locKind = glGetUniformLocation(prog, "u_Kind");
                    glBindVertexArray(vao);
                    glPixelStorei(GL_PACK_ALIGNMENT, 1);
                    const std::size_t rowBytes = static_cast<std::size_t>(size) * 4;
                    std::vector<std::uint8_t> raw(rowBytes * static_cast<std::size_t>(size));
                    for (int k = 0; k < SpriteCount; ++k)
                    {
                        glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
                        glClear(GL_COLOR_BUFFER_BIT);
                        glUniform1i(locKind, k);
                        glDrawArrays(GL_TRIANGLES, 0, 3);
                        glReadPixels(0, 0, size, size, GL_RGBA, GL_UNSIGNED_BYTE, raw.data());
                        auto &dst = pixels[static_cast<std::size_t>(k)];
                        dst.resize(raw.size());
                        for (int y = 0; y < size; ++y) // GL rows are bottom-up
                            std::memcpy(dst.data() + static_cast<std::size_t>(y) * rowBytes,
                                        raw.data() + static_cast<std::size_t>(size - 1 - y) * rowBytes, rowBytes);
                    }
                    glBindVertexArray(0);
                    glUseProgram(0);
                    ok = true;
                }
                glBindFramebuffer(GL_FRAMEBUFFER, 0);
            }
        }
        if (fbo)
            glDeleteFramebuffers(1, &fbo);
        if (tex)
            glDeleteTextures(1, &tex);
        if (vao)
            glDeleteVertexArrays(1, &vao);
        if (prog)
            glDeleteProgram(prog);
        if (vs)
            glDeleteShader(vs);
        if (fs)
            glDeleteShader(fs);
        if (prevWin && prevCtx)
            SDL_GL_MakeCurrent(prevWin, prevCtx);
        if (!ok)
            return false;

        for (int k = 0; k < SpriteCount; ++k)
        {
            SDL_Texture *t = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ABGR8888, SDL_TEXTUREACCESS_STATIC, size, size);
            if (!t)
            {
                shutdown();
                return false;
            }
            SDL_UpdateTexture(t, nullptr, pixels[static_cast<std::size_t>(k)].data(), size * 4);
            SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND);
            SDL_SetTextureScaleMode(t, SDL_SCALEMODE_LINEAR);
            tex_[static_cast<std::size_t>(k)] = t;
        }
        ready_ = true;
        return true;
    }

    void EmoteSystem::shutdown()
    {
        for (auto &t : tex_)
        {
            if (t)
                SDL_DestroyTexture(t);
            t = nullptr;
        }
        particles_.clear();
        emitters_.clear();
        ready_ = false;
    }

    void EmoteSystem::forget(entt::entity e)
    {
        emitters_.erase(e);
        particles_.erase(std::remove_if(particles_.begin(), particles_.end(),
                                        [e](const Particle &p) { return p.owner == e || p.pair == e; }),
                         particles_.end());
    }

    void EmoteSystem::spawnHearts(entt::entity e, entt::entity pair, Emitter &em, float scale)
    {
        const EmoteTuning &k = tuning_;
        Particle p;
        p.owner = e;
        p.pair = pair;
        p.sprite = Heart;
        p.continuous = true;
        p.life = k.heartGrowSec + k.heartHoldSec + k.heartPopSec;
        p.size = k.heartSize * scale;
        p.side = em.side;
        particles_.push_back(p);
        em.side = -em.side; // next one from the other side of the head
    }

    void EmoteSystem::spawnZzz(entt::entity e, entt::entity pair, float side, float scale)
    {
        const EmoteTuning &k = tuning_;
        for (int i = 0; i < 3; ++i)
        {
            Particle p;
            p.owner = e;
            p.pair = pair;
            p.sprite = Zee;
            p.continuous = true;
            p.age = -k.zStaggerSec * static_cast<float>(i); // one after another
            p.life = k.zLifeSec;
            p.size = k.zSize * scale;
            p.side = side;
            p.index = i;
            particles_.push_back(p);
        }
    }

    void EmoteSystem::spawnBurst(entt::entity e, EmoteKind kind, float side, float scale)
    {
        const EmoteTuning &k = tuning_;
        Particle p;
        p.owner = e;
        p.side = side;
        switch (kind)
        {
        case EmoteKind::Puff:
            // two little clouds, the second a beat later and slightly higher
            for (int i = 0; i < 2; ++i)
            {
                p.sprite = PuffS;
                p.life = k.puffLifeSec;
                p.size = k.puffSize * scale * (i ? 0.75f : 1.0f);
                p.age = -0.12f * static_cast<float>(i);
                p.index = i;
                particles_.push_back(p);
            }
            return;
        case EmoteKind::Spark:
            p.sprite = SparkS;
            p.life = k.sparkLifeSec;
            p.size = k.sparkSize * scale;
            break;
        case EmoteKind::Note:
            p.sprite = NoteS;
            p.life = k.noteLifeSec;
            p.size = k.noteSize * scale;
            break;
        case EmoteKind::Hearts:
        case EmoteKind::Zzz:
        case EmoteKind::None:
        case EmoteKind::Count:
            return;
        }
        particles_.push_back(p);
    }

    void EmoteSystem::endContinuous(entt::entity e)
    {
        particles_.erase(std::remove_if(particles_.begin(), particles_.end(),
                                        [e](const Particle &p) {
                                            return p.continuous && (p.owner == e || p.pair == e) && p.age < 0.0f;
                                        }),
                         particles_.end());
        for (Particle &p : particles_)
            if (p.continuous && (p.owner == e || p.pair == e) && !p.ending)
            {
                p.ending = true;
                p.endAge = p.age;
            }
    }

    void EmoteSystem::update(const entt::registry &registry, float dt)
    {
        if (!ready_)
            return;
        const EmoteTuning &k = tuning_;

        for (Particle &p : particles_)
            p.age += dt;
        particles_.erase(std::remove_if(particles_.begin(), particles_.end(),
                                        [&](const Particle &p) {
                                            if (!registry.valid(p.owner) || (p.pair != entt::null && !registry.valid(p.pair)))
                                                return true;
                                            if (p.ending && p.age - p.endAge >= k.endFadeSec)
                                                return true;
                                            return p.age >= p.life;
                                        }),
                         particles_.end());

        for (auto it = emitters_.begin(); it != emitters_.end();)
            it = registry.valid(it->first) ? std::next(it) : emitters_.erase(it);

        auto view = registry.view<const PetComponent, const PetPhysicsState>();

        // A shared expression (both show the same thing and one points at the other) is one stream,
        // emitted by the lower id and anchored between their heads.
        auto sharedWith = [&](entt::entity e, const Expression &x) -> entt::entity {
            if (x.kind == EmoteKind::None)
                return entt::null;
            for (auto o : view)
            {
                if (o == e)
                    continue;
                const Expression &y = view.get<const PetComponent>(o).expression;
                if (y.kind == x.kind && (x.target == o || y.target == e))
                    return o;
            }
            return entt::null;
        };

        for (auto e : view)
        {
            const auto &pet = view.get<const PetComponent>(e);
            const auto &phys = view.get<const PetPhysicsState>(e);
            const PetPersonality &P = pet.personality;
            Emitter &em = emitters_[e];
            if (!em.seen)
            {
                em.seen = true;
                em.burstSeq = pet.burstSeq; // don't replay what happened before we started watching
            }

            const Expression &x = pet.expression;
            const entt::entity mate = sharedWith(e, x);
            const bool follower = mate != entt::null && entt::to_integral(mate) < entt::to_integral(e);
            const EmoteKind shown = follower ? EmoteKind::None : x.kind;
            const entt::entity pair = follower ? entt::null : mate;

            // The reason changed (petting stopped, woke up, nap partner left): what is in the air
            // fades out quickly instead of living its full life.
            if (shown != em.shown || pair != em.shownPair)
            {
                endContinuous(e);
                em.heartTimer = 0.0f;                                   // the first heart comes right away
                em.zzzTimer = em.shown == EmoteKind::Zzz ? 0.0f : 0.8f; // dozes off first, then the Zzz
                em.shown = shown;
                em.shownPair = pair;
            }

            if (shown == EmoteKind::Hearts)
            {
                em.heartTimer -= dt;
                if (em.heartTimer <= 0.0f)
                {
                    spawnHearts(e, pair, em, P.emoteScale);
                    em.heartTimer = std::max(0.05f, P.heartIntervalSec);
                }
            }
            else if (shown == EmoteKind::Zzz)
            {
                em.zzzTimer -= dt;
                if (em.zzzTimer <= 0.0f)
                {
                    spawnZzz(e, pair, phys.facingRight ? 1.0f : -1.0f, P.emoteScale);
                    em.zzzTimer = std::max(P.zzzIntervalSec, 2.0f * k.zStaggerSec + k.zLifeSec * 0.5f);
                }
            }

            if (pet.burstSeq != em.burstSeq)
            {
                em.burstSeq = pet.burstSeq;
                float side = phys.facingRight ? 1.0f : -1.0f;
                if (pet.burstTarget != entt::null && registry.valid(pet.burstTarget))
                    if (const auto *tp = registry.try_get<PetPhysicsState>(pet.burstTarget))
                        side = tp->x >= phys.x ? 1.0f : -1.0f; // aimed at whoever it is about
                spawnBurst(e, pet.burstKind, side, P.emoteScale);
            }
        }
    }

    void EmoteSystem::drawSprite(SDL_Renderer *r, Sprite s, glm::vec2 centre, float sizePx, float alpha,
                                 float angleDeg, glm::vec3 tint) const
    {
        SDL_Texture *t = tex_[static_cast<std::size_t>(s)];
        if (!t || sizePx < 0.5f || alpha <= 0.004f)
            return;
        SDL_SetTextureAlphaModFloat(t, std::clamp(alpha, 0.0f, 1.0f));
        SDL_SetTextureColorModFloat(t, tint.r, tint.g, tint.b);
        const SDL_FRect dst{centre.x - sizePx * 0.5f, centre.y - sizePx * 0.5f, sizePx, sizePx};
        SDL_RenderTextureRotated(r, t, nullptr, &dst, angleDeg, nullptr, SDL_FLIP_NONE);
    }

    void EmoteSystem::render(SDL_Renderer *renderer, const entt::registry &registry, float displaySizePx) const
    {
        if (!ready_ || !renderer)
            return;
        const EmoteTuning &k = tuning_;
        const float D = displaySizePx;

        auto headOf = [&](entt::entity e, glm::vec2 &out) {
            const auto *phys = registry.try_get<PetPhysicsState>(e);
            const auto *pet = registry.try_get<PetComponent>(e);
            if (!phys || !pet)
                return false;
            // The head bone as rendered (follows sitting, eating, lying down).
            const glm::vec2 headUV = pet->headKnown ? pet->headUV : glm::vec2(0.5f, PetRenderer::kFootPivot - 0.5f);
            out = glm::vec2(phys->x, phys->y) + D * (headUV - glm::vec2(0.5f, PetRenderer::kFootPivot));
            return true;
        };

        for (const Particle &p : particles_)
        {
            if (p.age < 0.0f)
                continue;
            glm::vec2 head;
            if (!headOf(p.owner, head))
                continue;
            glm::vec2 other;
            const bool between = p.pair != entt::null && headOf(p.pair, other);
            if (between)
                head = 0.5f * (head + other);
            const float u = std::clamp(p.age / p.life, 0.0f, 1.0f);
            const float size = D * p.size;

            // Reason gone: a quick shrink-and-fade instead of the full life.
            float endFade = 1.0f, endScale = 1.0f;
            if (p.ending)
            {
                const float t = std::clamp((p.age - p.endAge) / std::max(0.01f, k.endFadeSec), 0.0f, 1.0f);
                endFade = 1.0f - t;
                endScale = 1.0f - 0.35f * easeOutCubic(t);
            }

            switch (p.sprite)
            {
            case Heart:
            {
                float scale = 1.0f, alpha = 1.0f, ringT = -1.0f;
                const float t = p.age;
                if (t < k.heartGrowSec)
                    scale = easeOutBack(t / k.heartGrowSec); // pops into being, slight overshoot
                else if (t < k.heartGrowSec + k.heartHoldSec)
                    scale = 1.0f + 0.05f * std::sin((t - k.heartGrowSec) * kTwoPi * 1.6f); // heartbeat
                else
                {
                    ringT = std::clamp((t - k.heartGrowSec - k.heartHoldSec) / k.heartPopSec, 0.0f, 1.0f);
                    scale = 1.0f + 0.35f * easeOutCubic(ringT);
                    alpha = 1.0f - ringT;
                }
                const float move = easeOutCubic(u);
                // Between two pets the stream rises almost straight up from where their heads meet.
                const float spread = between ? 0.35f : 1.0f;
                const glm::vec2 c = head + D * glm::vec2(p.side * spread * (k.heartStartX + k.heartSpread * move),
                                                         -(k.heartStartY + k.heartRise * move));
                drawSprite(renderer, Heart, c, size * scale * endScale, alpha * endFade,
                           p.side * k.heartTiltDeg * (1.0f - 0.5f * move), glm::vec3(1.0f));
                if (ringT >= 0.0f && !p.ending)
                    drawSprite(renderer, Ring, c, size * (0.6f + (k.popRingScale - 0.6f) * easeOutCubic(ringT)),
                               0.9f * (1.0f - ringT), 0.0f, kHeartRingTint);
                break;
            }
            case Zee:
            {
                float alpha = std::min(1.0f, p.age / 0.15f), ringT = -1.0f;
                float scale = k.zStartScale + (1.0f - k.zStartScale) * easeOutCubic(std::min(1.0f, u / 0.75f));
                const float popStart = p.life - k.zPopSec;
                if (p.age > popStart)
                {
                    ringT = std::clamp((p.age - popStart) / k.zPopSec, 0.0f, 1.0f);
                    scale *= 1.0f + 0.3f * easeOutCubic(ringT);
                    alpha *= 1.0f - ringT;
                }
                const float wave = std::sin(u * kTwoPi + static_cast<float>(p.index) * 1.3f);
                const float drift = between ? 0.3f : 1.0f;
                const glm::vec2 c = head + D * glm::vec2(p.side * drift * (k.zStartX + k.zDrift * u) + k.zSway * wave,
                                                         -(k.zStartY + k.zRise * u));
                drawSprite(renderer, Zee, c, size * scale * endScale, alpha * endFade,
                           p.side * -k.zTiltDeg + 6.0f * wave, glm::vec3(1.0f));
                if (ringT >= 0.0f && !p.ending)
                    drawSprite(renderer, Ring, c, size * scale * (0.6f + (k.popRingScale - 0.6f) * easeOutCubic(ringT)),
                               0.8f * (1.0f - ringT), 0.0f, kZeeRingTint);
                break;
            }
            case PuffS:
            {
                // huffed out sideways from the face: swells, drifts, thins out
                const float grow = easeOutCubic(std::min(1.0f, u / 0.6f));
                const float alpha = std::min(1.0f, p.age / 0.08f) * std::pow(1.0f - u, 1.4f);
                const glm::vec2 c = head + D * glm::vec2(p.side * (0.14f + k.puffDrift * grow),
                                                         -(0.02f + 0.06f * static_cast<float>(p.index) + k.puffRise * u));
                drawSprite(renderer, PuffS, c, size * (0.45f + 0.75f * grow) * endScale, alpha * endFade,
                           p.side * (8.0f + 14.0f * u), glm::vec3(1.0f));
                break;
            }
            case SparkS:
            {
                // snaps in with an overshoot, spins, pops with a ring
                const float in = easeOutBack(std::min(1.0f, u / 0.25f));
                float alpha = 1.0f, ringT = -1.0f;
                if (u > 0.6f)
                {
                    ringT = (u - 0.6f) / 0.4f;
                    alpha = 1.0f - ringT;
                }
                const glm::vec2 c = head + D * glm::vec2(p.side * 0.14f, -(0.12f + k.sparkRise * u));
                drawSprite(renderer, SparkS, c, size * in * (1.0f - 0.25f * u) * endScale, alpha * endFade,
                           p.side * k.sparkSpinDeg * u, glm::vec3(1.0f));
                if (ringT >= 0.0f && !p.ending)
                    drawSprite(renderer, Ring, c, size * (0.5f + (k.popRingScale - 0.5f) * easeOutCubic(ringT)),
                               0.8f * (1.0f - ringT), 0.0f, kSparkRingTint);
                break;
            }
            case NoteS:
            {
                // floats up with a lazy sway and a little rock
                const float wave = std::sin(u * kTwoPi);
                const float alpha = std::min(1.0f, p.age / 0.15f) * (u > 0.75f ? 1.0f - (u - 0.75f) / 0.25f : 1.0f);
                const float scale = 0.6f + 0.4f * easeOutBack(std::min(1.0f, u / 0.3f));
                const glm::vec2 c = head + D * glm::vec2(p.side * (0.10f + 0.06f * u) + k.noteSway * wave,
                                                         -(0.12f + k.noteRise * u));
                drawSprite(renderer, NoteS, c, size * scale * endScale, alpha * endFade, p.side * k.noteTiltDeg * wave,
                           glm::vec3(1.0f));
                if (u > 0.85f && !p.ending)
                {
                    const float ringT = (u - 0.85f) / 0.15f;
                    drawSprite(renderer, Ring, c, size * (0.5f + 0.6f * ringT), 0.5f * (1.0f - ringT), 0.0f,
                               kNoteRingTint);
                }
                break;
            }
            case Ring:
            case SpriteCount:
                break;
            }
        }
    }
} // namespace xell::pets
