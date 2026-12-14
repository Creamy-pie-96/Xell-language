#include "settings_panel.hpp"
#include "terminal_settings.hpp"
#include "settings_paths.hpp"
#include "../ui/ui_button.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <iterator>

namespace xterm
{
    namespace
    {
        enum TargetKind
        {
            kClose = 1,
            kCategory = 2,
            kSelectTheme = 3,
            kNewTheme = 4,
            kDuplicateTheme = 5,
            kSaveTheme = 6,
            kDeleteTheme = 7,
            kThemeNameInput = 8,
            kStepper = 9,     // index = stepper id, sub = -1 or +1
            kColorField = 10, // index = field index
            kKeyFilter = 11,
            kResetKeys = 12,
            kKeyPill = 13, // index = binding index
            kToggleBlur = 14,
            kToggleBackdropMode = 15,
            kToggleSectionGlass = 16, // index = 0..7
            kColorSwatch = 17,        // index = color field index
            kOpacitySlider = 18,      // index = 0 (master), 1..8 (sections)
            kTogglePetSetting = 19,   // index = 0 (enabled), 1 (cat), 2 (fox), 3 (owl)
            kToggleJellySetting = 20, // index = 0 (jelly UI), 1 (jelly editor text)
            kPetAwarenessInput = 21,  // text input for pet awareness radius (px)
            kPetSpeciesTab = 22,      // index = species (0 cat, 1 fox, 2 owl)
            kPetSlider = 23,          // index = kPersonalityFields index
            kPetButton = 24,          // index = 0 open pets.json, 1 reset species, 2 reload
            kTermProfile = 25,        // index = termProfiles_ index
            kTermToggle = 26,         // index = 0 preserve scrollback, 1 OSC 52, 2 copy on select
            kTermScrollback = 27,     // sub = -1 / +1
            kTermButton = 28          // index = 0 open terminal.json
        };

        std::string toLowerStr(std::string s)
        {
            for (char &c : s)
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            return s;
        }
    } // namespace

    void SettingsPanel::open()
    {
        open_ = true;
        scrollY_ = 0;
        activeFieldIdx_ = -1;
        capturingKeyIdx_ = -1;
        draggingOpacityIdx_ = -1;
        colorPicker_.close(false);
        statusBanner_.clear();
        caretResetMs_ = SDL_GetTicks();
        syncDraftFromManager();
#ifdef XELL_ENABLE_PET
        draggingPetField_ = -1;
        loadPetDraft();
#endif
        colorPicker_.onColorChanged = [this](int idx, Color col, bool commit)
        {
            auto fields = buildColorFields();
            if (idx >= 0 && idx < static_cast<int>(fields.size()))
            {
                *fields[idx].ptr = col;
                if (activeFieldIdx_ == idx)
                {
                    fieldBuffer_ = ThemeManager::colorToHexRGBA(col);
                    fieldCursor_ = static_cast<int>(fieldBuffer_.size());
                }
                applyDraftLive(commit);
            }
        };
    }

    void SettingsPanel::refreshTerminalProfiles()
    {
        termProfiles_.clear();
        for (const auto &p : TerminalSettings::instance().availableProfiles())
        {
            std::string prog = p.spawn.program;
            for (const auto &a : p.spawn.args)
                prog += " " + a;
            termProfiles_.push_back({p.id, p.name, prog});
        }
    }

    void SettingsPanel::close()
    {
        colorPicker_.close(false);
        commitActiveTextField();
        open_ = false;
        activeFieldIdx_ = -1;
        capturingKeyIdx_ = -1;
        draggingOpacityIdx_ = -1;
    }

    void SettingsPanel::toggle()
    {
        if (open_)
            close();
        else
            open();
    }

    void SettingsPanel::syncDraftFromManager()
    {
        auto &tm = ThemeManager::instance();
        if (const auto *e = tm.activeEntry())
        {
            draftTheme_ = e->theme;
            draftVisual_ = tm.visualSettings();
        }
        else
        {
            draftTheme_ = makeMidnightGlassTheme();
            draftVisual_ = tm.visualSettings();
        }
        hasDraft_ = true;
        lastSyncedThemeIdx_ = tm.activeIndex();
    }

    std::vector<SettingsPanel::ColorFieldRef> SettingsPanel::buildColorFields()
    {
        return {
            {"Surfaces", "Window Backdrop", &draftTheme_.surfaces.windowBackdrop},
            {"Surfaces", "Title Bar", &draftTheme_.surfaces.titleBarBg},
            {"Surfaces", "Activity Bar", &draftTheme_.surfaces.activityBarBg},
            {"Surfaces", "Sidebar", &draftTheme_.surfaces.sidebarBg},
            {"Surfaces", "Editor", &draftTheme_.surfaces.editorBg},
            {"Surfaces", "Terminal", &draftTheme_.surfaces.terminalBg},
            {"Surfaces", "Inspector", &draftTheme_.surfaces.inspectorBg},
            {"Surfaces", "AI Panel", &draftTheme_.surfaces.aiPanelBg},
            {"Surfaces", "Status Bar", &draftTheme_.surfaces.statusBarBg},
            {"Surfaces", "Border Subtle", &draftTheme_.surfaces.borderSubtle},
            {"Surfaces", "Border Strong", &draftTheme_.surfaces.borderStrong},

            {"Text", "Primary Text", &draftTheme_.text.primary},
            {"Text", "Secondary Text", &draftTheme_.text.secondary},
            {"Text", "Muted Text", &draftTheme_.text.muted},
            {"Text", "Accent", &draftTheme_.text.accent},

            {"Controls", "Item Hover", &draftTheme_.controls.itemHover},
            {"Controls", "Item Selected", &draftTheme_.controls.itemSelected},
            {"Controls", "Active Tab", &draftTheme_.controls.tabActiveBg},
            {"Controls", "Input Background", &draftTheme_.controls.inputBg},
            {"Controls", "Input Focus Border", &draftTheme_.controls.inputFocusBorder},
            {"Controls", "Window Close", &draftTheme_.controls.windowClose},
            {"Controls", "Window Minimize", &draftTheme_.controls.windowMinimize},
            {"Controls", "Window Maximize", &draftTheme_.controls.windowMaximize},

            {"Syntax", "Keyword", &draftTheme_.syntax.keyword},
            {"Syntax", "Type", &draftTheme_.syntax.type},
            {"Syntax", "Function", &draftTheme_.syntax.function},
            {"Syntax", "String", &draftTheme_.syntax.string},
            {"Syntax", "Number", &draftTheme_.syntax.number},
            {"Syntax", "Comment", &draftTheme_.syntax.comment},
            {"Syntax", "Operator", &draftTheme_.syntax.operatorToken},

            {"Editor & Terminal", "Gutter Background", &draftTheme_.editor.gutterBg},
            {"Editor & Terminal", "Active Line", &draftTheme_.editor.activeLineBg},
            {"Editor & Terminal", "Selection", &draftTheme_.editor.selectionBg},
            {"Editor & Terminal", "Cursor", &draftTheme_.editor.cursor},
            {"Editor & Terminal", "Terminal Foreground", &draftTheme_.terminal.fg},

            {"Status", "Success", &draftTheme_.status.success},
            {"Status", "Warning", &draftTheme_.status.warning},
            {"Status", "Error", &draftTheme_.status.error},
        };
    }

    void SettingsPanel::applyDraftLive(bool persist)
    {
        auto &tm = ThemeManager::instance();
        if (auto *e = tm.activeEntry())
        {
            e->theme = draftTheme_;
            e->visual = draftVisual_;
        }
        tm.applyLive(draftTheme_, draftVisual_, persist);
    }

    void SettingsPanel::commitActiveTextField()
    {
        if (activeFieldIdx_ == -2)
        {
            if (!fieldBuffer_.empty())
            {
                draftTheme_.displayName = fieldBuffer_;
                applyDraftLive(true);
            }
        }
#ifdef XELL_ENABLE_PET
        else if (activeFieldIdx_ == -4)
        {
            try
            {
                if (!fieldBuffer_.empty())
                {
                    int val = std::stoi(fieldBuffer_);
                    draftVisual_.petAwarenessRadiusPx = std::clamp(val, 30, 800);
                    applyDraftLive(true);
                }
            }
            catch (...) {}
        }
#endif
        else if (activeFieldIdx_ >= 0)
        {
            auto fields = buildColorFields();
            if (activeFieldIdx_ < static_cast<int>(fields.size()))
            {
                Color parsed;
                if (ThemeManager::parseHexColor(fieldBuffer_, parsed))
                {
                    *fields[activeFieldIdx_].ptr = parsed;
                    applyDraftLive(true);
                }
            }
        }
    }

    void SettingsPanel::applyOpacityFromMouseX(int mx, bool persist)
    {
        if (draggingOpacityIdx_ < 0 || draggingSliderRect_.w <= 0)
            return;
        float t = std::clamp(static_cast<float>(mx - draggingSliderRect_.x) /
                                 static_cast<float>(std::max(1, draggingSliderRect_.w)),
                             0.0f, 1.0f);
        if (draggingOpacityIdx_ == 0)
        {
            draftVisual_.glassOpacityPct = std::clamp(15 + static_cast<int>(std::lround(t * 85.0f)), 15, 100);
        }
        else
        {
            int pct = std::clamp(static_cast<int>(std::lround(t * 100.0f)), 0, 100);
            switch (draggingOpacityIdx_)
            {
            case 1: draftTheme_.opacities.titleBar = pct; break;
            case 2: draftTheme_.opacities.statusBar = pct; break;
            case 3: draftTheme_.opacities.activityBar = pct; break;
            case 4: draftTheme_.opacities.sidebar = pct; break;
            case 5: draftTheme_.opacities.editor = pct; break;
            case 6: draftTheme_.opacities.terminal = pct; break;
            case 7: draftTheme_.opacities.inspector = pct; break;
            case 8: draftTheme_.opacities.aiPanel = pct; break;
            default: break;
            }
        }
        applyDraftLive(persist);
    }

#ifdef XELL_ENABLE_PET
    namespace pets = xell::pets;

    void SettingsPanel::loadPetDraft()
    {
        petDraft_ = pets::PetConfig::defaults();
        std::string text;
        if (pets::readTextFile(pets::petConfigPath(), text))
            pets::petConfigFromJson(text, petDraft_);
    }

    // Re-reads the file and changes just this one value, so hand edits made meanwhile survive.
    void SettingsPanel::savePetField(int fieldIdx)
    {
        if (fieldIdx < 0 || fieldIdx >= static_cast<int>(std::size(pets::kPersonalityFields)))
            return;
        pets::PetConfig fresh = pets::PetConfig::defaults();
        std::string text;
        if (pets::readTextFile(pets::petConfigPath(), text) && !pets::petConfigFromJson(text, fresh).ok)
        {
            statusBanner_ = "pets.json has a syntax error: fix it, or Reset to defaults";
            return;
        }
        const char *key = pets::kPersonalityFields[fieldIdx].key;
        double v = 0.0;
        pets::getField(petDraft_.species[static_cast<std::size_t>(petSpecies_)], key, v);
        pets::setField(fresh.species[static_cast<std::size_t>(petSpecies_)], key, v);
        if (pets::writeTextFile(pets::petConfigPath(), pets::petConfigToJson(fresh)))
            petDraft_ = fresh;
        petLastSaveMs_ = SDL_GetTicks();
    }

    void SettingsPanel::applyPetSliderFromMouseX(int mx, bool save)
    {
        if (draggingPetField_ < 0 || petDragRect_.w <= 0)
            return;
        const pets::PetFieldInfo &f = pets::kPersonalityFields[draggingPetField_];
        const double t = std::clamp(static_cast<double>(mx - petDragRect_.x) / std::max(1, petDragRect_.w), 0.0, 1.0);
        pets::setField(petDraft_.species[static_cast<std::size_t>(petSpecies_)], f.key, f.min + t * (f.max - f.min));
        if (save || SDL_GetTicks() - petLastSaveMs_ > 150) // live while dragging, without hammering the disk
            savePetField(draggingPetField_);
    }

    void SettingsPanel::resetPetSpecies()
    {
        pets::PetConfig fresh = pets::PetConfig::defaults();
        std::string text;
        if (pets::readTextFile(pets::petConfigPath(), text))
            pets::petConfigFromJson(text, fresh); // a broken file is replaced wholesale below
        const auto sp = static_cast<pets::PetSpecies>(petSpecies_);
        fresh.of(sp) = pets::defaultPersonality(sp);
        if (pets::writeTextFile(pets::petConfigPath(), pets::petConfigToJson(fresh)))
        {
            petDraft_ = fresh;
            statusBanner_ = std::string("Reset the ") + pets::speciesKey(sp) + " to its defaults";
        }
    }
#endif

    bool SettingsPanel::handleEvent(const SDL_Event &event)
    {
        if (!open_)
            return false;

        if (colorPicker_.isOpen())
        {
            return colorPicker_.handleEvent(event);
        }

        if (event.type == SDL_EVENT_KEY_DOWN)
        {
            const auto &key = event.key;
            caretResetMs_ = SDL_GetTicks();

            // Keybinding capture mode
            if (capturingKeyIdx_ >= 0)
            {
                if (key.key == SDLK_ESCAPE)
                {
                    capturingKeyIdx_ = -1;
                    return true;
                }
                if (key.key == SDLK_LCTRL || key.key == SDLK_RCTRL ||
                    key.key == SDLK_LSHIFT || key.key == SDLK_RSHIFT ||
                    key.key == SDLK_LALT || key.key == SDLK_RALT ||
                    key.key == SDLK_LGUI || key.key == SDLK_RGUI)
                {
                    return true;
                }
                KeyChord chord;
                chord.key = key.key;
                chord.ctrl = (key.mod & SDL_KMOD_CTRL) != 0;
                chord.shift = (key.mod & SDL_KMOD_SHIFT) != 0;
                chord.alt = (key.mod & SDL_KMOD_ALT) != 0;

                const auto &bindings = KeymapManager::instance().bindings();
                if (capturingKeyIdx_ < static_cast<int>(bindings.size()))
                {
                    KeymapManager::instance().setBinding(bindings[capturingKeyIdx_].action, chord);
                    statusBanner_ = "Bound " + bindings[capturingKeyIdx_].label + " to " + KeymapManager::formatChord(chord);
                }
                capturingKeyIdx_ = -1;
                return true;
            }

            // Text field editing
            if (activeFieldIdx_ != -1)
            {
                std::string &buf = (activeFieldIdx_ == -3) ? keyFilter_ : fieldBuffer_;
                int &cur = fieldCursor_;
                cur = std::clamp(cur, 0, static_cast<int>(buf.size()));
                bool ctrl = (key.mod & SDL_KMOD_CTRL) != 0;
                bool shift = (key.mod & SDL_KMOD_SHIFT) != 0;

                auto hasSel = [&]() { return fieldSelAnchor_ >= 0 && fieldSelAnchor_ != cur; };
                auto selRange = [&]() -> std::pair<int, int> {
                    int a = std::clamp(fieldSelAnchor_, 0, static_cast<int>(buf.size()));
                    return {std::min(a, cur), std::max(a, cur)};
                };
                auto deleteSel = [&]() {
                    if (!hasSel()) return false;
                    auto [s, e] = selRange();
                    buf.erase(s, e - s);
                    cur = s;
                    fieldSelAnchor_ = -1;
                    return true;
                };
                auto notifyChanged = [&]() {
                    if (activeFieldIdx_ >= 0)
                    {
                        Color parsed;
                        auto fields = buildColorFields();
                        if (activeFieldIdx_ < static_cast<int>(fields.size()) &&
                            ThemeManager::parseHexColor(buf, parsed))
                        {
                            *fields[activeFieldIdx_].ptr = parsed;
                            applyDraftLive(false);
                        }
                    }
                    else if (activeFieldIdx_ == -2 && !buf.empty())
                    {
                        draftTheme_.displayName = buf;
                    }
                };
                auto isWord = [](char c) {
                    return std::isalnum(static_cast<unsigned char>(c)) || c == '_';
                };

                if (key.key == SDLK_ESCAPE)
                {
                    fieldSelAnchor_ = -1;
                    activeFieldIdx_ = -1;
                    return true;
                }
                if (key.key == SDLK_RETURN || key.key == SDLK_KP_ENTER)
                {
                    fieldSelAnchor_ = -1;
                    commitActiveTextField();
                    activeFieldIdx_ = -1;
                    return true;
                }
                if (ctrl && key.key == SDLK_A)
                {
                    fieldSelAnchor_ = 0;
                    cur = static_cast<int>(buf.size());
                    return true;
                }
                if (ctrl && key.key == SDLK_C)
                {
                    if (hasSel())
                    {
                        auto [s, e] = selRange();
                        SDL_SetClipboardText(buf.substr(s, e - s).c_str());
                    }
                    return true;
                }
                if (ctrl && key.key == SDLK_X)
                {
                    if (hasSel())
                    {
                        auto [s, e] = selRange();
                        SDL_SetClipboardText(buf.substr(s, e - s).c_str());
                        deleteSel();
                        notifyChanged();
                    }
                    return true;
                }
                if (ctrl && key.key == SDLK_V)
                {
                    if (char *clip = SDL_GetClipboardText())
                    {
                        std::string paste(clip);
                        SDL_free(clip);
                        // Strip newlines for single-line field
                        paste.erase(std::remove(paste.begin(), paste.end(), '\n'), paste.end());
                        paste.erase(std::remove(paste.begin(), paste.end(), '\r'), paste.end());
                        deleteSel();
                        buf.insert(cur, paste);
                        cur += static_cast<int>(paste.size());
                        notifyChanged();
                    }
                    return true;
                }
                if (key.key == SDLK_BACKSPACE)
                {
                    if (deleteSel())
                    {
                        notifyChanged();
                    }
                    else if (!buf.empty() && cur > 0)
                    {
                        buf.erase(cur - 1, 1);
                        --cur;
                        notifyChanged();
                    }
                    return true;
                }
                if (key.key == SDLK_DELETE)
                {
                    if (deleteSel())
                    {
                        notifyChanged();
                    }
                    else if (cur < static_cast<int>(buf.size()))
                    {
                        buf.erase(cur, 1);
                        notifyChanged();
                    }
                    return true;
                }
                if (key.key == SDLK_LEFT)
                {
                    if (shift && fieldSelAnchor_ < 0) fieldSelAnchor_ = cur;
                    if (!shift && hasSel()) { cur = selRange().first; fieldSelAnchor_ = -1; return true; }
                    if (ctrl)
                    {
                        while (cur > 0 && !isWord(buf[cur - 1])) --cur;
                        while (cur > 0 && isWord(buf[cur - 1])) --cur;
                    }
                    else if (cur > 0) --cur;
                    if (!shift) fieldSelAnchor_ = -1;
                    return true;
                }
                if (key.key == SDLK_RIGHT)
                {
                    if (shift && fieldSelAnchor_ < 0) fieldSelAnchor_ = cur;
                    if (!shift && hasSel()) { cur = selRange().second; fieldSelAnchor_ = -1; return true; }
                    int len = static_cast<int>(buf.size());
                    if (ctrl)
                    {
                        while (cur < len && !isWord(buf[cur])) ++cur;
                        while (cur < len && isWord(buf[cur])) ++cur;
                    }
                    else if (cur < len) ++cur;
                    if (!shift) fieldSelAnchor_ = -1;
                    return true;
                }
                if (key.key == SDLK_HOME)
                {
                    if (shift && fieldSelAnchor_ < 0) fieldSelAnchor_ = cur;
                    cur = 0;
                    if (!shift) fieldSelAnchor_ = -1;
                    return true;
                }
                if (key.key == SDLK_END)
                {
                    if (shift && fieldSelAnchor_ < 0) fieldSelAnchor_ = cur;
                    cur = static_cast<int>(buf.size());
                    if (!shift) fieldSelAnchor_ = -1;
                    return true;
                }
                return true;
            }

            if (key.key == SDLK_ESCAPE)
            {
                close();
                return true;
            }
            return true;
        }

        if (event.type == SDL_EVENT_TEXT_INPUT)
        {
            if (capturingKeyIdx_ >= 0)
                return true;
            if (activeFieldIdx_ != -1)
            {
                caretResetMs_ = SDL_GetTicks();
                std::string &buf = (activeFieldIdx_ == -3) ? keyFilter_ : fieldBuffer_;
                std::string text = event.text.text;
                if (activeFieldIdx_ == -4)
                {
                    std::string digits;
                    for (char ch : text)
                    {
                        if (std::isdigit(static_cast<unsigned char>(ch)))
                            digits.push_back(ch);
                    }
                    text = std::move(digits);
                    if (text.empty())
                        return true;
                }
                fieldCursor_ = std::clamp(fieldCursor_, 0, static_cast<int>(buf.size()));
                if (fieldSelAnchor_ >= 0 && fieldSelAnchor_ != fieldCursor_)
                {
                    int a = std::clamp(fieldSelAnchor_, 0, static_cast<int>(buf.size()));
                    int s = std::min(a, fieldCursor_);
                    int e = std::max(a, fieldCursor_);
                    buf.erase(s, e - s);
                    fieldCursor_ = s;
                    fieldSelAnchor_ = -1;
                }
                buf.insert(fieldCursor_, text);
                fieldCursor_ += static_cast<int>(text.size());

                if (activeFieldIdx_ >= 0)
                {
                    Color parsed;
                    auto fields = buildColorFields();
                    if (activeFieldIdx_ < static_cast<int>(fields.size()) &&
                        ThemeManager::parseHexColor(buf, parsed))
                    {
                        *fields[activeFieldIdx_].ptr = parsed;
                        applyDraftLive(false);
                    }
                }
                else if (activeFieldIdx_ == -2 && !buf.empty())
                {
                    draftTheme_.displayName = buf;
                }
            }
            return true;
        }

        if (event.type == SDL_EVENT_MOUSE_MOTION)
        {
            hoverPxX_ = static_cast<int>(event.motion.x);
            hoverPxY_ = static_cast<int>(event.motion.y);
            if (draggingOpacityIdx_ >= 0 && (event.motion.state & SDL_BUTTON_LMASK))
                applyOpacityFromMouseX(hoverPxX_, false);
#ifdef XELL_ENABLE_PET
            if (draggingPetField_ >= 0 && (event.motion.state & SDL_BUTTON_LMASK))
                applyPetSliderFromMouseX(hoverPxX_, false);
#endif
            return true;
        }

        if (event.type == SDL_EVENT_MOUSE_BUTTON_UP && event.button.button == SDL_BUTTON_LEFT)
        {
            if (draggingOpacityIdx_ >= 0)
            {
                applyOpacityFromMouseX(static_cast<int>(event.button.x), true);
                draggingOpacityIdx_ = -1;
            }
#ifdef XELL_ENABLE_PET
            if (draggingPetField_ >= 0)
            {
                applyPetSliderFromMouseX(static_cast<int>(event.button.x), true);
                draggingPetField_ = -1;
            }
#endif
            return true;
        }

        if (event.type == SDL_EVENT_MOUSE_WHEEL)
        {
            int dy = static_cast<int>(std::lround(event.wheel.y * 36.0f));
            scrollY_ = std::clamp(scrollY_ - dy, 0, maxScrollY_);
            return true;
        }

        if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN && event.button.button == SDL_BUTTON_LEFT)
        {
            int mx = static_cast<int>(event.button.x);
            int my = static_cast<int>(event.button.y);
            caretResetMs_ = SDL_GetTicks();
            capturingKeyIdx_ = -1;

            for (auto it = clickTargets_.rbegin(); it != clickTargets_.rend(); ++it)
            {
                if (!it->rect.contains(mx, my))
                    continue;

                if (it->kind != kThemeNameInput && it->kind != kColorField && it->kind != kKeyFilter)
                {
                    commitActiveTextField();
                    activeFieldIdx_ = -1;
                }

                switch (it->kind)
                {
                case kClose:
                    close();
                    return true;
                case kCategory:
                    category_ = static_cast<Category>(it->index);
                    scrollY_ = 0;
                    if (category_ == Category::Terminal)
                        refreshTerminalProfiles();
                    return true;
                case kTermProfile:
                case kTermToggle:
                case kTermScrollback:
                {
                    auto &ts = TerminalSettings::instance();
                    TerminalSettingsData d = ts.data();
                    if (it->kind == kTermProfile && it->index >= 0 && it->index < static_cast<int>(termProfiles_.size()))
                        d.defaultProfile = termProfiles_[static_cast<size_t>(it->index)].id;
                    else if (it->kind == kTermToggle && it->index == 0)
                        d.preserveScrollbackOnClear = !d.preserveScrollbackOnClear;
                    else if (it->kind == kTermToggle && it->index == 1)
                        d.allowClipboardWrite = !d.allowClipboardWrite;
                    else if (it->kind == kTermToggle && it->index == 2)
                        d.copyOnSelect = !d.copyOnSelect;
                    else if (it->kind == kTermScrollback)
                        d.scrollbackLines += it->sub * (d.scrollbackLines >= 20000 ? 10000 : 1000);
                    ts.set(d);
                    statusBanner_ = ts.save() ? "Saved — applies to new terminals" : "Could not save terminal.json";
                    return true;
                }
                case kTermButton:
                {
                    auto &ts = TerminalSettings::instance();
                    ts.save(); // make sure the file exists before opening it
                    if (onOpenFile)
                        onOpenFile((std::filesystem::path(settings_paths::getUserConfigDir()) / "terminal.json").string());
                    close();
                    return true;
                }
                case kSelectTheme:
                {
                    const auto &themes = ThemeManager::instance().themes();
                    if (it->index >= 0 && it->index < static_cast<int>(themes.size()))
                    {
                        ThemeManager::instance().selectTheme(themes[it->index].theme.id);
                        syncDraftFromManager();
                        statusBanner_ = "Selected: " + draftTheme_.displayName;
                    }
                    return true;
                }
                case kNewTheme:
                {
                    std::string newName = "Custom Theme";
                    ThemeManager::instance().createNewTheme(newName);
                    syncDraftFromManager();
                    statusBanner_ = "Created new theme file";
                    return true;
                }
                case kDuplicateTheme:
                {
                    auto *cur = ThemeManager::instance().activeEntry();
                    std::string dupName = draftTheme_.displayName + " Copy";
                    ThemeManager::instance().createNewTheme(dupName, cur);
                    syncDraftFromManager();
                    statusBanner_ = "Duplicated theme";
                    return true;
                }
                case kSaveTheme:
                {
                    auto &tm = ThemeManager::instance();
                    if (auto *e = tm.activeEntry())
                    {
                        bool wasBuiltIn = e->builtIn;
                        e->theme = draftTheme_;
                        e->visual = draftVisual_;
                        if (wasBuiltIn)
                            e->theme.displayName = draftTheme_.displayName + " Custom";
                        if (tm.saveTheme(*e))
                        {
                            syncDraftFromManager();
                            tm.applyLive(draftTheme_, draftVisual_, true);
                            statusBanner_ = "Saved to " + e->filePath;
                        }
                    }
                    return true;
                }
                case kDeleteTheme:
                {
                    if (ThemeManager::instance().deleteTheme(draftTheme_.id))
                    {
                        syncDraftFromManager();
                        statusBanner_ = "Deleted custom theme";
                    }
                    else
                    {
                        statusBanner_ = "Built-in themes cannot be deleted";
                    }
                    return true;
                }
                case kThemeNameInput:
                    commitActiveTextField();
                    activeFieldIdx_ = -2;
                    fieldBuffer_ = draftTheme_.displayName;
                    fieldCursor_ = static_cast<int>(fieldBuffer_.size());
                    return true;
                case kToggleBlur:
                    draftVisual_.blurEnabled = !draftVisual_.blurEnabled;
                    applyDraftLive(true);
                    return true;
                case kToggleBackdropMode:
                    draftVisual_.wallpaperBlurMode = !draftVisual_.wallpaperBlurMode;
                    applyDraftLive(true);
                    return true;
                case kToggleSectionGlass:
                {
                    if (it->index == 0 || it->index == 1) draftVisual_.glassTitleBar = !draftVisual_.glassTitleBar;
                    else if (it->index == 2 || it->index == 3) draftVisual_.glassSidebar = !draftVisual_.glassSidebar;
                    else if (it->index == 4) draftVisual_.glassEditor = !draftVisual_.glassEditor;
                    else if (it->index == 5) draftVisual_.glassTerminal = !draftVisual_.glassTerminal;
                    else if (it->index == 6) draftVisual_.glassInspector = !draftVisual_.glassInspector;
                    else if (it->index == 7) draftVisual_.glassAI = !draftVisual_.glassAI;
                    applyDraftLive(true);
                    return true;
                }
                case kTogglePetSetting:
                {
                    if (it->index == 0) draftVisual_.petEnabled = !draftVisual_.petEnabled;
                    else if (it->index == 1) draftVisual_.petCat = !draftVisual_.petCat;
                    else if (it->index == 2) draftVisual_.petFox = !draftVisual_.petFox;
                    else if (it->index == 3) draftVisual_.petOwl = !draftVisual_.petOwl;
                    else if (it->index == 4) draftVisual_.petQuiet = !draftVisual_.petQuiet;
                    applyDraftLive(true);
                    return true;
                }
#ifdef XELL_ENABLE_PET
                case kPetSpeciesTab:
                    petSpecies_ = std::clamp(it->index, 0, 2);
                    return true;
                case kPetSlider:
                    draggingPetField_ = it->index;
                    petDragRect_ = it->rect;
                    applyPetSliderFromMouseX(mx, false);
                    return true;
                case kPetButton:
                    if (it->index == 0)
                    {
                        // make sure it exists (the pets create it on start; this covers a deleted file)
                        std::error_code ec;
                        if (!std::filesystem::exists(pets::petConfigPath(), ec))
                            pets::writeTextFile(pets::petConfigPath(), pets::petConfigToJson(petDraft_));
                        if (onOpenFile)
                        {
                            onOpenFile(pets::petConfigPath().string());
                            close();
                        }
                        else
                            statusBanner_ = pets::petConfigPath().string();
                    }
                    else if (it->index == 1)
                        resetPetSpecies();
                    else
                    {
                        loadPetDraft();
                        statusBanner_ = "Reloaded pets.json";
                    }
                    return true;
#endif
                case kToggleJellySetting:
                {
                    if (it->index == 0) draftVisual_.jellyUiEnabled = !draftVisual_.jellyUiEnabled;
                    else if (it->index == 1) draftVisual_.jellyTextEnabled = !draftVisual_.jellyTextEnabled;
                    applyDraftLive(true);
                    return true;
                }
                case kOpacitySlider:
                {
                    draggingOpacityIdx_ = it->index;
                    draggingSliderRect_ = it->rect;
                    applyOpacityFromMouseX(mx, false);
                    return true;
                }
                case kColorSwatch:
                {
                    commitActiveTextField();
                    auto fields = buildColorFields();
                    if (it->index >= 0 && it->index < static_cast<int>(fields.size()))
                    {
                        PixelRect containerLocal{0, 0, lastBounds_.w, lastBounds_.h};
                        colorPicker_.open(it->index, fields[it->index].label, *fields[it->index].ptr, it->rect, containerLocal);
                    }
                    return true;
                }
                case kStepper:
                {
                    int delta = it->sub;
                    if (it->index == 0)
                        draftVisual_.editorFontSize = std::clamp(draftVisual_.editorFontSize + delta, 8, 36);
                    else if (it->index == 1)
                        draftVisual_.uiFontScale = std::clamp(draftVisual_.uiFontScale + delta * 0.05f, 0.80f, 1.50f);
                    else if (it->index == 2)
                        draftVisual_.glassOpacityPct = std::clamp(draftVisual_.glassOpacityPct + delta * 5, 0, 100);
                    else if (it->index == 3)
                        draftVisual_.blurRadius = std::clamp(draftVisual_.blurRadius + delta * 2, 0, 40);
                    else if (it->index == 4)
                        draftVisual_.frostedGrainPct = std::clamp(draftVisual_.frostedGrainPct + delta * 10, 0, 100);
                    else if (it->index == 5)
                        draftTheme_.metrics.tabBarHeight = std::clamp(draftTheme_.metrics.tabBarHeight + delta * 2, 24, 46);
                    else if (it->index == 6)
                        draftTheme_.metrics.treeRowHeight = std::clamp(draftTheme_.metrics.treeRowHeight + delta * 2, 20, 36);
                    else if (it->index == 7)
                        draftVisual_.jellyWobblinessPct = std::clamp(draftVisual_.jellyWobblinessPct + delta * 5, 25, 200);
                    else if (it->index == 8)
                        draftVisual_.jellyMouseSensitivityPct = std::clamp(draftVisual_.jellyMouseSensitivityPct + delta * 10, 10, 200);
                    else if (it->index == 9)
                        draftVisual_.petHeadLookInnerPx = std::clamp(draftVisual_.petHeadLookInnerPx + delta * 4, 0, 400);
                    applyDraftLive(true);
                    return true;
                }
#ifdef XELL_ENABLE_PET
                case kPetAwarenessInput:
                    commitActiveTextField();
                    activeFieldIdx_ = -4;
                    fieldBuffer_ = std::to_string(draftVisual_.petAwarenessRadiusPx);
                    fieldCursor_ = static_cast<int>(fieldBuffer_.size());
                    fieldSelAnchor_ = 0;
                    return true;
#endif
                case kColorField:
                {
                    commitActiveTextField();
                    auto fields = buildColorFields();
                    if (it->index >= 0 && it->index < static_cast<int>(fields.size()))
                    {
                        activeFieldIdx_ = it->index;
                        fieldBuffer_ = ThemeManager::colorToHexRGBA(*fields[it->index].ptr);
                        fieldCursor_ = static_cast<int>(fieldBuffer_.size());
                    }
                    return true;
                }
                case kKeyFilter:
                    commitActiveTextField();
                    activeFieldIdx_ = -3;
                    fieldCursor_ = static_cast<int>(keyFilter_.size());
                    return true;
                case kResetKeys:
                    KeymapManager::instance().resetToDefaults();
                    statusBanner_ = "Reset all keybindings to defaults";
                    return true;
                case kKeyPill:
                    capturingKeyIdx_ = it->index;
                    statusBanner_ = "Press new key combination (Esc to cancel)...";
                    return true;
                default:
                    break;
                }
            }

            commitActiveTextField();
            activeFieldIdx_ = -1;
            return true;
        }

        return true;
    }

    void SettingsPanel::render(UIRenderer &ui, const PixelRect &ws, const UITheme &theme)
    {
        if (!open_ || ws.empty())
            return;

        if (!hasDraft_ || ThemeManager::instance().activeIndex() != lastSyncedThemeIdx_)
            syncDraftFromManager();

        lastBounds_ = ws;
        clickTargets_.clear();

        auto pushTarget = [&](PixelRect absR, int kind, int index = 0, int sub = 0)
        {
            clickTargets_.push_back({{absR.x - ws.x, absR.y - ws.y, absR.w, absR.h}, kind, index, sub});
        };
        auto isHovered = [&](PixelRect absR) -> bool
        {
            return hoverPxX_ >= 0 && hoverPxY_ >= 0 &&
                   absR.contains(ws.x + hoverPxX_, ws.y + hoverPxY_);
        };

        ui.pushClip(ws);
        ui.fillSurface(ws, theme.surfaces.editorBg);

        // Header bar
        const int hdrH = 44;
        PixelRect hdr{ws.x, ws.y, ws.w, hdrH};
        ui.fillSurface(hdr, theme.surfaces.titleBarBg);
        ui.drawHairlineH(hdr.x, hdr.y + hdr.h - 1, hdr.w, theme.surfaces.borderSubtle);

        int titleH = ui.lineHeight(UIFontRole::UISemiBold);
        int smallH = ui.lineHeight(UIFontRole::UISmall);
        int regH = ui.lineHeight(UIFontRole::UIRegular);
        ui.drawText(hdr.x + 20, hdr.y + (hdrH - titleH) / 2, "Settings", UIFontRole::UISemiBold, theme.text.primary);

        if (!statusBanner_.empty())
        {
            int bw = ui.measureText(statusBanner_, UIFontRole::UISmall).first;
            ui.drawText(hdr.x + hdr.w - 64 - bw, hdr.y + (hdrH - smallH) / 2,
                        statusBanner_, UIFontRole::UISmall, theme.text.accent, std::max(60, hdr.w - 220));
        }

        PixelRect closeBtn{hdr.x + hdr.w - 38, hdr.y + (hdrH - 26) / 2, 26, 26};
        pushTarget(closeBtn, kClose);
        if (isHovered(closeBtn))
            ui.fillRoundedRect(closeBtn, 6.0f, theme.controls.itemHover);
        {
            float cx = closeBtn.x + closeBtn.w * 0.5f;
            float cy = closeBtn.y + closeBtn.h * 0.5f;
            Color xCol = isHovered(closeBtn) ? theme.status.error : theme.text.secondary;
            ui.drawLineThick(cx - 4.5f, cy - 4.5f, cx + 4.5f, cy + 4.5f, 1.5f, xCol);
            ui.drawLineThick(cx + 4.5f, cy - 4.5f, cx - 4.5f, cy + 4.5f, 1.5f, xCol);
        }

        // Left category rail
        const int railW = std::min(190, std::max(140, ws.w / 5));
        PixelRect rail{ws.x, ws.y + hdrH, railW, std::max(0, ws.h - hdrH)};
        ui.fillSurface(rail, theme.surfaces.sidebarBg);
        ui.drawHairlineV(rail.x + rail.w - 1, rail.y, rail.h, theme.surfaces.borderSubtle);

        if (!petAvailable_ && category_ == Category::Pet)
            category_ = Category::Themes;
        struct CatItem { Category cat; const char *label; };
        std::vector<CatItem> cats = {{Category::Themes, "Themes & Visuals"},
                                     {Category::Keybindings, "Keybindings"},
                                     {Category::Terminal, "Terminal"}};
        if (petAvailable_)
            cats.push_back({Category::Pet, "Pet"});
        for (int i = 0; i < static_cast<int>(cats.size()); ++i)
        {
            PixelRect cr{rail.x + 10, rail.y + 14 + i * 38, rail.w - 20, 32};
            pushTarget(cr, kCategory, static_cast<int>(cats[static_cast<size_t>(i)].cat));
            bool active = (category_ == cats[static_cast<size_t>(i)].cat);
            if (active)
            {
                ui.fillRoundedRect(cr, 6.0f, theme.controls.itemSelected);
                ui.strokeRoundedRect(cr, 6.0f, theme.text.accent.withAlpha(90), 1.0f);
            }
            else if (isHovered(cr))
            {
                ui.fillRoundedRect(cr, 6.0f, theme.controls.itemHover);
            }
            ui.drawText(cr.x + 12, cr.y + (cr.h - regH) / 2, cats[static_cast<size_t>(i)].label, UIFontRole::UIRegular,
                        active ? theme.text.primary : theme.text.secondary, cr.w - 20);
        }

        // Right content pane
        PixelRect body{rail.x + rail.w, ws.y + hdrH, std::max(0, ws.w - railW), std::max(0, ws.h - hdrH)};
        ui.pushClip(body);

        const bool caretOn = (((SDL_GetTicks() - caretResetMs_) / 530) % 2) == 0;
        const int padX = body.x + 24;
        const int contentW = std::max(200, body.w - 56);
        int y = body.y + 18 - scrollY_;

        auto drawBtn = [&](PixelRect br, const std::string &lbl, bool accent = false)
        {
            ButtonSpec spec;
            spec.label = lbl;
            spec.variant = accent ? ButtonVariant::Primary : ButtonVariant::Secondary;
            spec.size = ButtonSize::Default;
            spec.radius = 6.0f;
            ButtonState st;
            st.hovered = isHovered(br);
            UIButton::draw(ui, br, spec, st, theme);
        };

        if (category_ == Category::Themes)
        {
            // 1. Theme selector pills
            ui.drawText(padX, y, "SAVED & BUILT-IN THEMES", UIFontRole::UISmall, theme.text.muted);
            y += smallH + 10;

            const auto &themes = ThemeManager::instance().themes();
            int curX = padX;
            const int cardH = 34;
            for (size_t i = 0; i < themes.size(); ++i)
            {
                const auto &te = themes[i];
                int nameW = ui.measureText(te.theme.displayName, UIFontRole::UIRegular).first;
                int cardW = std::min(220, nameW + 58);
                if (curX + cardW > padX + contentW && curX > padX)
                {
                    curX = padX;
                    y += cardH + 8;
                }
                PixelRect tc{curX, y, cardW, cardH};
                pushTarget(tc, kSelectTheme, static_cast<int>(i));

                bool isSel = (static_cast<int>(i) == ThemeManager::instance().activeIndex());
                ui.fillRoundedRect(tc, 7.0f, isSel ? theme.controls.itemSelected : (isHovered(tc) ? theme.controls.itemHover : theme.controls.inputBg));
                ui.strokeRoundedRect(tc, 7.0f, isSel ? theme.text.accent : theme.surfaces.borderSubtle, 1.0f);

                // 3-dot palette swatch
                ui.fillCircle(static_cast<float>(tc.x + 14), static_cast<float>(tc.y + cardH / 2), 4.5f, te.theme.surfaces.editorBg.withAlpha(255));
                ui.fillCircle(static_cast<float>(tc.x + 23), static_cast<float>(tc.y + cardH / 2), 4.5f, te.theme.text.accent);
                ui.fillCircle(static_cast<float>(tc.x + 32), static_cast<float>(tc.y + cardH / 2), 4.5f, te.theme.syntax.keyword);

                ui.drawText(tc.x + 44, tc.y + (cardH - regH) / 2, te.theme.displayName, UIFontRole::UIRegular,
                            isSel ? theme.text.primary : theme.text.secondary, tc.w - 50);
                curX += cardW + 8;
            }
            y += cardH + 12;

            // Theme actions row + editable Theme Name
            PixelRect nameBox{padX, y, std::min(220, contentW / 2), 30};
            pushTarget(nameBox, kThemeNameInput);
            bool editingName = (activeFieldIdx_ == -2);
            ui.fillRoundedRect(nameBox, 6.0f, theme.controls.inputBg);
            ui.strokeRoundedRect(nameBox, 6.0f, editingName ? theme.controls.inputFocusBorder : theme.controls.inputBorder, 1.0f);
            std::string nameVal = editingName ? fieldBuffer_ : draftTheme_.displayName;
            ui.drawText(nameBox.x + 10, nameBox.y + (nameBox.h - regH) / 2, nameVal, UIFontRole::UIRegular, theme.text.primary, nameBox.w - 20);
            if (editingName && caretOn)
            {
                int cc = std::clamp(fieldCursor_, 0, static_cast<int>(nameVal.size()));
                int cx = nameBox.x + 10 + ui.measureText(nameVal.substr(0, cc), UIFontRole::UIRegular).first;
                ui.fillRect({cx, nameBox.y + 6, 2, nameBox.h - 12}, theme.editor.cursor);
            }

            int bx = nameBox.x + nameBox.w + 10;
            PixelRect btnNew{bx, y, 70, 30};
            pushTarget(btnNew, kNewTheme);
            drawBtn(btnNew, "+ New", true);
            bx += 76;

            PixelRect btnDup{bx, y, 82, 30};
            pushTarget(btnDup, kDuplicateTheme);
            drawBtn(btnDup, "Duplicate");
            bx += 88;

            PixelRect btnSave{bx, y, 66, 30};
            pushTarget(btnSave, kSaveTheme);
            drawBtn(btnSave, "Save", true);
            bx += 72;

            PixelRect btnDel{bx, y, 68, 30};
            pushTarget(btnDel, kDeleteTheme);
            drawBtn(btnDel, "Delete");

            y += 46;

            // 2. Typography & Glass steppers + Background Blur toggle
            ui.drawText(padX, y, "TYPOGRAPHY, METRICS & GLASS", UIFontRole::UISmall, theme.text.muted);
            y += smallH + 8;

            {
                PixelRect modeRow{padX, y, contentW, 32};
                ui.fillRoundedRect(modeRow, 6.0f, theme.controls.inputBg.withAlpha(140));
                ui.drawText(modeRow.x + 12, modeRow.y + (modeRow.h - regH) / 2,
                            "Backdrop Mode", UIFontRole::UIRegular, theme.text.primary);
                PixelRect modeBtn{modeRow.x + modeRow.w - 134, modeRow.y + 4, 126, 24};
                pushTarget(modeBtn, kToggleBackdropMode);
                drawBtn(modeBtn, draftVisual_.wallpaperBlurMode ? "Wallpaper Blur" : "OS Glass", true);
                y += 36;
            }
            {
                PixelRect blurRow{padX, y, contentW, 32};
                ui.fillRoundedRect(blurRow, 6.0f, theme.controls.inputBg.withAlpha(140));
                ui.drawText(blurRow.x + 12, blurRow.y + (blurRow.h - regH) / 2,
                            "Native OS Blur Hint", UIFontRole::UIRegular, theme.text.primary);
                PixelRect toggleR{blurRow.x + blurRow.w - 78, blurRow.y + 4, 70, 24};
                pushTarget(toggleR, kToggleBlur);
                drawBtn(toggleR, draftVisual_.blurEnabled ? "On" : "Off", draftVisual_.blurEnabled);
                y += 36;
            }

            struct StepperDef
            {
                const char *label;
                std::string valueStr;
            };
            char scaleBuf[16];
            std::snprintf(scaleBuf, sizeof(scaleBuf), "%d%%", static_cast<int>(std::lround(draftVisual_.uiFontScale * 100.0f)));
            StepperDef steppers[7] = {
                {"Editor & Terminal Font Size", std::to_string(draftVisual_.editorFontSize) + " px"},
                {"UI Chrome Font Scale", std::string(scaleBuf)},
                {"Master Base Opacity", std::to_string(draftVisual_.glassOpacityPct) + "%"},
                {"Background Blur Radius", std::to_string(draftVisual_.blurRadius) + " px"},
                {"Frosted Glass Grain", std::to_string(draftVisual_.frostedGrainPct) + "%"},
                {"Editor Tab Bar Height", std::to_string(draftTheme_.metrics.tabBarHeight) + " px"},
                {"Explorer / Panel Row Height", std::to_string(draftTheme_.metrics.treeRowHeight) + " px"}};

            auto drawSliderBar = [&](PixelRect trackR, float ratio, bool enabled, int sliderIdx)
            {
                pushTarget(trackR, kOpacitySlider, sliderIdx);
                int barY = trackR.y + (trackR.h - 6) / 2;
                PixelRect barR{trackR.x, barY, trackR.w, 6};
                ui.fillRoundedRect(barR, 3.0f, theme.surfaces.borderSubtle);
                int fillW = std::clamp(static_cast<int>(std::lround(ratio * static_cast<float>(trackR.w))), 0, trackR.w);
                if (fillW > 0)
                    ui.fillRoundedRect({barR.x, barR.y, fillW, barR.h}, 3.0f,
                                       enabled ? theme.text.accent : theme.text.muted);
                float knobX = static_cast<float>(barR.x + fillW);
                float knobY = static_cast<float>(barR.y + 3);
                ui.fillCircle(knobX, knobY, 5.5f, enabled ? theme.text.primary : theme.text.muted);
            };

            for (int si = 0; si < 7; ++si)
            {
                PixelRect rowR{padX, y, contentW, 32};
                ui.fillRoundedRect(rowR, 6.0f, theme.controls.inputBg.withAlpha(140));
                ui.drawText(rowR.x + 12, rowR.y + (rowR.h - regH) / 2, steppers[si].label, UIFontRole::UIRegular, theme.text.primary);

                PixelRect plusR{rowR.x + rowR.w - 34, rowR.y + 4, 26, 24};
                PixelRect valR{plusR.x - 62, rowR.y + 4, 58, 24};
                PixelRect minusR{valR.x - 30, rowR.y + 4, 26, 24};
                pushTarget(minusR, kStepper, si, -1);
                pushTarget(plusR, kStepper, si, +1);

                drawBtn(minusR, "-");
                int vw = ui.measureText(steppers[si].valueStr, UIFontRole::UISmall).first;
                ui.drawText(valR.x + (valR.w - vw) / 2, valR.y + (valR.h - smallH) / 2, steppers[si].valueStr, UIFontRole::UISmall, theme.text.accent);
                drawBtn(plusR, "+");
                y += 36;
            }
            y += 8;

            ui.drawText(padX, y, "PER-SECTION OPACITY & GLASS (MULTIPLIED BY MASTER)", UIFontRole::UISmall, theme.text.muted);
            y += smallH + 6;
            {
                struct SecControl
                {
                    const char *label;
                    int pct;
                    bool on;
                };
                SecControl secs[8] = {
                    {"Title Bar", draftTheme_.opacities.titleBar, draftVisual_.glassTitleBar},
                    {"Status Bar", draftTheme_.opacities.statusBar, draftVisual_.glassTitleBar},
                    {"Activity Bar", draftTheme_.opacities.activityBar, draftVisual_.glassSidebar},
                    {"Sidebar", draftTheme_.opacities.sidebar, draftVisual_.glassSidebar},
                    {"Editor", draftTheme_.opacities.editor, draftVisual_.glassEditor},
                    {"Terminal", draftTheme_.opacities.terminal, draftVisual_.glassTerminal},
                    {"Inspector", draftTheme_.opacities.inspector, draftVisual_.glassInspector},
                    {"AI Panel", draftTheme_.opacities.aiPanel, draftVisual_.glassAI}};
                for (int si = 0; si < 8; ++si)
                {
                    PixelRect sr{padX, y, contentW, 32};
                    ui.fillRoundedRect(sr, 6.0f, theme.controls.inputBg.withAlpha(130));
                    ui.drawText(sr.x + 12, sr.y + (sr.h - smallH) / 2, secs[si].label, UIFontRole::UISmall, theme.text.primary, 130);

                    PixelRect pill{sr.x + sr.w - 64, sr.y + 4, 56, 24};
                    pushTarget(pill, kToggleSectionGlass, si);
                    drawBtn(pill, secs[si].on ? "Glass" : "Solid", secs[si].on);

                    std::string pctStr = std::to_string(secs[si].pct) + "%";
                    PixelRect pctR{pill.x - 46, sr.y + 4, 40, 24};
                    int pw = ui.measureText(pctStr, UIFontRole::UISmall).first;
                    ui.drawText(pctR.x + (pctR.w - pw) / 2, pctR.y + (pctR.h - smallH) / 2, pctStr,
                                UIFontRole::UISmall, secs[si].on ? theme.text.accent : theme.text.muted);

                    int sliderLeft = sr.x + 136;
                    int sliderRight = pctR.x - 10;
                    if (sliderRight - sliderLeft >= 60)
                    {
                        PixelRect sRect{sliderLeft, sr.y + 4, sliderRight - sliderLeft, 24};
                        drawSliderBar(sRect, static_cast<float>(secs[si].pct) / 100.0f, secs[si].on, si + 1);
                    }
                    y += 35;
                }
            }
            y += 8;


            // 2c. Jelly UI Physics Effects (works independently with or without pets)
            ui.drawText(padX, y, "JELLY UI EFFECTS", UIFontRole::UISmall, theme.text.muted);
            y += smallH + 6;
            {
                struct JellyToggleItem { const char *label; bool on; };
                JellyToggleItem jellyItems[2] = {
                    {"Jelly UI Deformation", draftVisual_.jellyUiEnabled},
                    {"Deform Editor Text", draftVisual_.jellyTextEnabled}};
                for (int ji = 0; ji < 2; ++ji)
                {
                    PixelRect jr{padX, y, contentW, 30};
                    ui.fillRoundedRect(jr, 6.0f, theme.controls.inputBg.withAlpha(130));
                    ui.drawText(jr.x + 12, jr.y + (jr.h - smallH) / 2, jellyItems[ji].label, UIFontRole::UISmall, theme.text.primary);
                    PixelRect pill{jr.x + jr.w - 64, jr.y + 3, 56, 24};
                    pushTarget(pill, kToggleJellySetting, ji);
                    drawBtn(pill, jellyItems[ji].on ? "On" : "Off", jellyItems[ji].on);
                    y += 33;
                }
                // Wobbliness stepper row (index = 7)
                {
                    PixelRect wr{padX, y, contentW, 30};
                    ui.fillRoundedRect(wr, 6.0f, theme.controls.inputBg.withAlpha(130));
                    ui.drawText(wr.x + 12, wr.y + (wr.h - smallH) / 2, "Wobbliness", UIFontRole::UISmall, theme.text.primary);

                    PixelRect plusBtn{wr.x + wr.w - 32, wr.y + 3, 24, 24};
                    PixelRect valBox{plusBtn.x - 54, wr.y + 3, 50, 24};
                    PixelRect minusBtn{valBox.x - 28, wr.y + 3, 24, 24};
                    pushTarget(minusBtn, kStepper, 7, -1);
                    pushTarget(plusBtn, kStepper, 7, +1);
                    drawBtn(minusBtn, "-", false);
                    std::string wStr = std::to_string(draftVisual_.jellyWobblinessPct) + "%";
                    int ww = ui.measureText(wStr, UIFontRole::UISmall).first;
                    ui.drawText(valBox.x + (valBox.w - ww) / 2, valBox.y + (valBox.h - smallH) / 2, wStr, UIFontRole::UISmall, theme.text.accent);
                    drawBtn(plusBtn, "+", false);
                    y += 33;
                }
                // Mouse Sensitivity stepper row (index = 8)
                {
                    PixelRect sr{padX, y, contentW, 30};
                    ui.fillRoundedRect(sr, 6.0f, theme.controls.inputBg.withAlpha(130));
                    ui.drawText(sr.x + 12, sr.y + (sr.h - smallH) / 2, "Mouse Sensitivity", UIFontRole::UISmall, theme.text.primary);

                    PixelRect plusBtn{sr.x + sr.w - 32, sr.y + 3, 24, 24};
                    PixelRect valBox{plusBtn.x - 54, sr.y + 3, 50, 24};
                    PixelRect minusBtn{valBox.x - 28, sr.y + 3, 24, 24};
                    pushTarget(minusBtn, kStepper, 8, -1);
                    pushTarget(plusBtn, kStepper, 8, +1);
                    drawBtn(minusBtn, "-", false);
                    std::string sStr = std::to_string(draftVisual_.jellyMouseSensitivityPct) + "%";
                    int sw = ui.measureText(sStr, UIFontRole::UISmall).first;
                    ui.drawText(valBox.x + (valBox.w - sw) / 2, valBox.y + (valBox.h - smallH) / 2, sStr, UIFontRole::UISmall, theme.text.accent);
                    drawBtn(plusBtn, "+", false);
                    y += 33;
                }
            }
            y += 8;

            // 3. Live Color Fields
            auto fields = buildColorFields();
            std::string lastGroup;
            const int colCount = (contentW >= 620) ? 2 : 1;
            const int colW = (colCount == 2) ? (contentW - 12) / 2 : contentW;
            int colIdx = 0;

            for (size_t fi = 0; fi < fields.size(); ++fi)
            {
                if (lastGroup != fields[fi].group)
                {
                    if (colIdx != 0)
                    {
                        y += 34;
                        colIdx = 0;
                    }
                    if (!lastGroup.empty())
                        y += 8;
                    lastGroup = fields[fi].group;
                    ui.drawText(padX, y, toLowerStr(lastGroup) == "surfaces" ? "SURFACES" : fields[fi].group, UIFontRole::UISmall, theme.text.muted);
                    y += smallH + 6;
                }

                int fx = padX + colIdx * (colW + 12);
                PixelRect fr{fx, y, colW, 30};
                ui.fillRoundedRect(fr, 6.0f, theme.controls.inputBg.withAlpha(130));
                ui.drawText(fr.x + 10, fr.y + (fr.h - smallH) / 2, fields[fi].label, UIFontRole::UISmall, theme.text.secondary, colW - 140);

                // Live swatch (click to open ColorPickerPopup) + hex input box
                PixelRect sw{fr.x + colW - 126, fr.y + 6, 18, 18};
                pushTarget(sw, kColorSwatch, static_cast<int>(fi));
                bool swActive = isHovered(sw) || (colorPicker_.isOpen() && colorPicker_.fieldIndex() == static_cast<int>(fi));
                ui.fillRoundedRect(sw, 4.0f, *fields[fi].ptr);
                ui.strokeRoundedRect(sw, 4.0f, swActive ? theme.text.accent : theme.surfaces.borderStrong, swActive ? 1.5f : 1.0f);

                PixelRect hexBox{fr.x + colW - 102, fr.y + 3, 94, 24};
                pushTarget(hexBox, kColorField, static_cast<int>(fi));
                bool editingHex = (activeFieldIdx_ == static_cast<int>(fi));
                ui.fillRoundedRect(hexBox, 4.0f, theme.controls.inputBg);
                ui.strokeRoundedRect(hexBox, 4.0f, editingHex ? theme.controls.inputFocusBorder : theme.controls.inputBorder, 1.0f);
                std::string hexText = editingHex ? fieldBuffer_ : ThemeManager::colorToHexRGBA(*fields[fi].ptr);
                if (editingHex && fieldSelAnchor_ >= 0 && fieldSelAnchor_ != fieldCursor_)
                {
                    int len = static_cast<int>(hexText.size());
                    int a = std::clamp(fieldSelAnchor_, 0, len);
                    int b = std::clamp(fieldCursor_, 0, len);
                    int s = std::min(a, b), e = std::max(a, b);
                    int sx = hexBox.x + 6 + ui.measureText(hexText.substr(0, s), UIFontRole::MonoSmall).first;
                    int ex = hexBox.x + 6 + ui.measureText(hexText.substr(0, e), UIFontRole::MonoSmall).first;
                    ui.fillRect({sx, hexBox.y + 4, std::max(2, ex - sx), hexBox.h - 8}, theme.text.accent.withAlpha(75));
                }
                ui.drawText(hexBox.x + 6, hexBox.y + (hexBox.h - smallH) / 2, hexText, UIFontRole::MonoSmall, theme.text.primary, hexBox.w - 10);

                if (editingHex && caretOn)
                {
                    int cc = std::clamp(fieldCursor_, 0, static_cast<int>(hexText.size()));
                    int cx = hexBox.x + 6 + ui.measureText(hexText.substr(0, cc), UIFontRole::MonoSmall).first;
                    ui.fillRect({cx, hexBox.y + 4, 2, hexBox.h - 8}, theme.editor.cursor);
                }

                ++colIdx;
                if (colIdx >= colCount)
                {
                    colIdx = 0;
                    y += 34;
                }
            }
            if (colIdx != 0)
                y += 34;
        }
        else if (category_ == Category::Pet)
        {
#ifdef XELL_ENABLE_PET
            auto rowBg = [&](PixelRect r) { ui.fillRoundedRect(r, 6.0f, theme.controls.inputBg.withAlpha(130)); };

            // 1. Which pets, and how they treat you
            ui.drawText(padX, y, "COMPANIONS", UIFontRole::UISmall, theme.text.muted);
            y += smallH + 6;
            {
                struct PetToggleItem { const char *label; bool on; };
                PetToggleItem petItems[5] = {
                    {"Enable 3D Pets", draftVisual_.petEnabled},
                    {"Cat (CC0)", draftVisual_.petCat},
                    {"Fox (CC0)", draftVisual_.petFox},
                    {"Owl (CC0)", draftVisual_.petOwl},
                    {"Quiet mode (no games, fewer interruptions)", draftVisual_.petQuiet}};
                for (int pi = 0; pi < 5; ++pi)
                {
                    PixelRect pr{padX, y, contentW, 30};
                    rowBg(pr);
                    ui.drawText(pr.x + 12, pr.y + (pr.h - smallH) / 2, petItems[pi].label, UIFontRole::UISmall, theme.text.primary, pr.w - 90);
                    PixelRect pill{pr.x + pr.w - 64, pr.y + 3, 56, 24};
                    pushTarget(pill, kTogglePetSetting, pi);
                    drawBtn(pill, petItems[pi].on ? "On" : "Off", petItems[pi].on);
                    y += 33;
                }
                // Awareness radius text input (30..800 px)
                {
                    PixelRect ar{padX, y, contentW, 30};
                    rowBg(ar);
                    ui.drawText(ar.x + 12, ar.y + (ar.h - smallH) / 2, "Awareness radius (px)", UIFontRole::UISmall, theme.text.primary);
                    bool editingRad = (activeFieldIdx_ == -4);
                    PixelRect radBox{ar.x + ar.w - 88, ar.y + 3, 80, 24};
                    pushTarget(radBox, kPetAwarenessInput);
                    ui.fillRoundedRect(radBox, 5.0f, theme.controls.inputBg);
                    ui.strokeRoundedRect(radBox, 5.0f,
                                         editingRad ? theme.controls.inputFocusBorder : theme.controls.inputBorder, 1.0f);
                    std::string radVal = editingRad ? fieldBuffer_ : std::to_string(draftVisual_.petAwarenessRadiusPx);
                    if (editingRad && fieldSelAnchor_ >= 0 && fieldSelAnchor_ != fieldCursor_)
                    {
                        int a = std::clamp(fieldSelAnchor_, 0, static_cast<int>(radVal.size()));
                        int b = std::clamp(fieldCursor_, 0, static_cast<int>(radVal.size()));
                        int s0 = std::min(a, b), e0 = std::max(a, b);
                        int x1 = radBox.x + 8 + ui.measureText(radVal.substr(0, s0), UIFontRole::UISmall).first;
                        int x2 = radBox.x + 8 + ui.measureText(radVal.substr(0, e0), UIFontRole::UISmall).first;
                        ui.fillRect({x1, radBox.y + 4, std::max(2, x2 - x1), radBox.h - 8}, theme.controls.itemSelected);
                    }
                    ui.drawText(radBox.x + 8, radBox.y + (radBox.h - smallH) / 2, radVal, UIFontRole::UISmall, theme.text.accent, radBox.w - 16);
                    if (editingRad && caretOn)
                    {
                        int cpos = std::clamp(fieldCursor_, 0, static_cast<int>(radVal.size()));
                        int cx = radBox.x + 8 + ui.measureText(radVal.substr(0, cpos), UIFontRole::UISmall).first;
                        ui.drawHairlineV(cx, radBox.y + 4, radBox.h - 8, theme.text.accent);
                    }
                    y += 33;
                }
                // Interaction (head-look inner) radius stepper (index = 9)
                {
                    PixelRect hr{padX, y, contentW, 30};
                    rowBg(hr);
                    ui.drawText(hr.x + 12, hr.y + (hr.h - smallH) / 2, "Interaction radius (px)", UIFontRole::UISmall, theme.text.primary);
                    PixelRect plusBtn{hr.x + hr.w - 32, hr.y + 3, 24, 24};
                    PixelRect valBox{plusBtn.x - 54, hr.y + 3, 50, 24};
                    PixelRect minusBtn{valBox.x - 28, hr.y + 3, 24, 24};
                    pushTarget(minusBtn, kStepper, 9, -1);
                    pushTarget(plusBtn, kStepper, 9, +1);
                    drawBtn(minusBtn, "-", false);
                    std::string hStr = std::to_string(draftVisual_.petHeadLookInnerPx);
                    int hw = ui.measureText(hStr, UIFontRole::UISmall).first;
                    ui.drawText(valBox.x + (valBox.w - hw) / 2, valBox.y + (valBox.h - smallH) / 2, hStr, UIFontRole::UISmall, theme.text.accent);
                    drawBtn(plusBtn, "+", false);
                    y += 33;
                }
            }
            y += 10;

            // 2. Each pet's character (pets.json; the pets pick changes up live)
            ui.drawText(padX, y, "CHARACTER", UIFontRole::UISmall, theme.text.muted);
            y += smallH + 6;
            {
                const char *names[3] = {"Cat", "Fox", "Owl"};
                int tx = padX;
                for (int i = 0; i < 3; ++i)
                {
                    PixelRect tr{tx, y, 76, 28};
                    pushTarget(tr, kPetSpeciesTab, i);
                    drawBtn(tr, names[i], petSpecies_ == i);
                    tx += 82;
                }
                y += 34;
                PixelRect openB{padX, y, 132, 28};
                PixelRect resetB{openB.x + openB.w + 8, y, 132, 28};
                PixelRect reloadB{resetB.x + resetB.w + 8, y, 80, 28};
                pushTarget(openB, kPetButton, 0);
                pushTarget(resetB, kPetButton, 1);
                pushTarget(reloadB, kPetButton, 2);
                drawBtn(openB, "Open pets.json");
                drawBtn(resetB, std::string("Reset ") + names[petSpecies_]);
                drawBtn(reloadB, "Reload");
                y += 36;
                ui.drawText(padX, y, "Saved to pets.json as you drag and applied to the pet live. Everything else "
                                     "(mood weights, hops, emotes, social rules) is in the file.",
                            UIFontRole::UISmall, theme.text.muted, contentW);
                y += smallH + 10;
            }

            const auto &P = petDraft_.species[static_cast<std::size_t>(std::clamp(petSpecies_, 0, 2))];
            std::string lastGroup;
            const int fieldCount = static_cast<int>(std::size(pets::kPersonalityFields));
            for (int fi = 0; fi < fieldCount; ++fi)
            {
                const pets::PetFieldInfo &f = pets::kPersonalityFields[fi];
                if (!f.ui)
                    continue;
                if (lastGroup != f.group)
                {
                    lastGroup = f.group;
                    y += 4;
                    ui.drawText(padX + 2, y, f.group, UIFontRole::UISmall, theme.text.secondary);
                    y += smallH + 4;
                }
                PixelRect r{padX, y, contentW, 30};
                rowBg(r);
                const int sliderL = r.x + std::min(250, r.w / 2);
                const int sliderR = r.x + r.w - 84;
                ui.drawText(r.x + 12, r.y + (r.h - smallH) / 2, f.label, UIFontRole::UISmall, theme.text.primary,
                            std::max(40, sliderL - r.x - 20));
                double v = 0.0;
                pets::getField(P, f.key, v);
                const double range = f.max - f.min;
                char buf[32];
                if (range <= 0.11)
                    std::snprintf(buf, sizeof(buf), "%.4f", v);
                else if (range <= 3.1)
                    std::snprintf(buf, sizeof(buf), "%.2f", v);
                else
                    std::snprintf(buf, sizeof(buf), "%.0f", v);
                int vw = ui.measureText(buf, UIFontRole::UISmall).first;
                ui.drawText(r.x + r.w - 12 - vw, r.y + (r.h - smallH) / 2, buf, UIFontRole::UISmall, theme.text.accent);
                if (sliderR - sliderL >= 60)
                {
                    PixelRect track{sliderL, r.y + 4, sliderR - sliderL, 22};
                    pushTarget(track, kPetSlider, fi);
                    const float ratio = range > 0.0 ? static_cast<float>((v - f.min) / range) : 0.0f;
                    const bool active = draggingPetField_ == fi;
                    PixelRect barR{track.x, track.y + (track.h - 6) / 2, track.w, 6};
                    ui.fillRoundedRect(barR, 3.0f, theme.surfaces.borderSubtle);
                    int fillW = std::clamp(static_cast<int>(std::lround(ratio * static_cast<float>(track.w))), 0, track.w);
                    if (fillW > 0)
                        ui.fillRoundedRect({barR.x, barR.y, fillW, barR.h}, 3.0f, theme.text.accent);
                    ui.fillCircle(static_cast<float>(barR.x + fillW), static_cast<float>(barR.y + 3), active ? 7.0f : 5.5f,
                                  theme.text.primary);
                }
                y += 33;
            }
            y += 8;
#endif
        }
        else if (category_ == Category::Terminal)
        {
            const auto &td = TerminalSettings::instance().data();
            auto rowBg = [&](PixelRect r) { ui.fillRoundedRect(r, 6.0f, theme.controls.inputBg.withAlpha(130)); };

            ui.drawText(padX, y, "PROGRAM FOR NEW TERMINALS", UIFontRole::UISmall, theme.text.muted);
            y += smallH + 6;
            ui.drawText(padX, y, "The terminal runs this program as-is and never reads your input; "
                                 "completion, history and prompts come from the program itself.",
                        UIFontRole::UISmall, theme.text.muted, contentW);
            y += smallH + 10;
            if (termProfiles_.empty())
                refreshTerminalProfiles();
            for (size_t i = 0; i < termProfiles_.size(); ++i)
            {
                const auto &pr = termProfiles_[i];
                PixelRect r{padX, y, contentW, 34};
                bool sel = (pr.id == td.defaultProfile);
                if (sel)
                {
                    ui.fillRoundedRect(r, 6.0f, theme.controls.itemSelected);
                    ui.strokeRoundedRect(r, 6.0f, theme.text.accent.withAlpha(110), 1.0f);
                }
                else
                {
                    rowBg(r);
                    if (isHovered(r))
                        ui.fillRoundedRect(r, 6.0f, theme.controls.itemHover);
                }
                pushTarget(r, kTermProfile, static_cast<int>(i));
                float dotX = static_cast<float>(r.x + 16), dotY = static_cast<float>(r.y + r.h / 2);
                ui.fillCircle(dotX, dotY, 5.0f, sel ? theme.text.accent : theme.surfaces.borderStrong);
                if (!sel)
                    ui.fillCircle(dotX, dotY, 3.5f, theme.controls.inputBg);
                int nameW = std::min(contentW / 2, ui.measureText(pr.name, UIFontRole::UIRegular).first);
                ui.drawText(r.x + 30, r.y + (r.h - regH) / 2, pr.name, UIFontRole::UIRegular, theme.text.primary, contentW / 2);
                ui.drawText(r.x + 42 + nameW, r.y + (r.h - smallH) / 2, pr.program, UIFontRole::UISmall,
                            theme.text.muted, std::max(40, r.w - nameW - 56));
                y += 38;
            }
            {
                PixelRect openB{padX, y + 2, 160, 28};
                pushTarget(openB, kTermButton, 0);
                drawBtn(openB, "Open terminal.json");
                ui.drawText(openB.x + openB.w + 12, openB.y + (openB.h - smallH) / 2,
                            "Custom program: set \"customProgram\" / \"customArgs\" there.",
                            UIFontRole::UISmall, theme.text.muted, contentW - openB.w - 12);
                y += 42;
            }

            ui.drawText(padX, y, "BEHAVIOR", UIFontRole::UISmall, theme.text.muted);
            y += smallH + 6;
            struct TermToggle { const char *label; bool on; };
            TermToggle toggles[3] = {
                {"Keep scrollback when a program clears it (ESC[3J)", td.preserveScrollbackOnClear},
                {"Let programs copy to the clipboard (OSC 52)", td.allowClipboardWrite},
                {"Copy selected text automatically", td.copyOnSelect}};
            for (int ti = 0; ti < 3; ++ti)
            {
                PixelRect r{padX, y, contentW, 30};
                rowBg(r);
                ui.drawText(r.x + 12, r.y + (r.h - smallH) / 2, toggles[ti].label, UIFontRole::UISmall, theme.text.primary, r.w - 90);
                PixelRect pill{r.x + r.w - 64, r.y + 3, 56, 24};
                pushTarget(pill, kTermToggle, ti);
                drawBtn(pill, toggles[ti].on ? "On" : "Off", toggles[ti].on);
                y += 33;
            }
            {
                PixelRect r{padX, y, contentW, 30};
                rowBg(r);
                ui.drawText(r.x + 12, r.y + (r.h - smallH) / 2, "Scrollback lines", UIFontRole::UISmall, theme.text.primary);
                PixelRect plusBtn{r.x + r.w - 32, r.y + 3, 24, 24};
                PixelRect valBox{plusBtn.x - 74, r.y + 3, 70, 24};
                PixelRect minusBtn{valBox.x - 28, r.y + 3, 24, 24};
                pushTarget(minusBtn, kTermScrollback, 0, -1);
                pushTarget(plusBtn, kTermScrollback, 0, +1);
                drawBtn(minusBtn, "-", false);
                std::string v = std::to_string(td.scrollbackLines);
                int vw = ui.measureText(v, UIFontRole::UISmall).first;
                ui.drawText(valBox.x + (valBox.w - vw) / 2, valBox.y + (valBox.h - smallH) / 2, v, UIFontRole::UISmall, theme.text.accent);
                drawBtn(plusBtn, "+", false);
                y += 33;
            }
            y += 6;
            ui.drawText(padX, y, "Changes apply to terminals opened after saving.", UIFontRole::UISmall, theme.text.muted, contentW);
            y += smallH + 8;
        }
        else // Keybindings
        {
            // Filter box + Reset Defaults button
            PixelRect filterBox{padX, y, std::max(140, contentW - 140), 30};
            pushTarget(filterBox, kKeyFilter);
            bool editingFilter = (activeFieldIdx_ == -3);
            ui.fillRoundedRect(filterBox, 6.0f, theme.controls.inputBg);
            ui.strokeRoundedRect(filterBox, 6.0f, editingFilter ? theme.controls.inputFocusBorder : theme.controls.inputBorder, 1.0f);
            ui.drawText(filterBox.x + 10, filterBox.y + (filterBox.h - regH) / 2,
                        keyFilter_.empty() ? "Filter keybindings..." : keyFilter_,
                        UIFontRole::UIRegular, keyFilter_.empty() ? theme.text.muted : theme.text.primary, filterBox.w - 20);
            if (editingFilter && caretOn)
            {
                int cc = std::clamp(fieldCursor_, 0, static_cast<int>(keyFilter_.size()));
                int cx = filterBox.x + 10 + ui.measureText(keyFilter_.substr(0, cc), UIFontRole::UIRegular).first;
                ui.fillRect({cx, filterBox.y + 6, 2, filterBox.h - 12}, theme.editor.cursor);
            }

            PixelRect resetBtn{filterBox.x + filterBox.w + 10, y, 130, 30};
            pushTarget(resetBtn, kResetKeys);
            drawBtn(resetBtn, "Reset Defaults");
            y += 42;

            const auto &bindings = KeymapManager::instance().bindings();
            std::string filterLow = toLowerStr(keyFilter_);
            std::string lastCat;

            for (size_t i = 0; i < bindings.size(); ++i)
            {
                const auto &b = bindings[i];
                std::string shortcut = KeymapManager::formatChord(b.chord);
                if (!filterLow.empty())
                {
                    std::string hay = toLowerStr(b.label + " " + b.category + " " + shortcut);
                    if (hay.find(filterLow) == std::string::npos)
                        continue;
                }

                if (b.category != lastCat)
                {
                    if (!lastCat.empty())
                        y += 8;
                    lastCat = b.category;
                    ui.drawText(padX, y, lastCat, UIFontRole::UISmall, theme.text.muted);
                    y += smallH + 6;
                }

                PixelRect rowR{padX, y, contentW, 32};
                if (isHovered(rowR))
                    ui.fillRoundedRect(rowR, 6.0f, theme.controls.itemHover);
                ui.drawText(rowR.x + 10, rowR.y + (rowR.h - regH) / 2, b.label, UIFontRole::UIRegular, theme.text.primary, contentW - 180);

                bool isCap = (capturingKeyIdx_ == static_cast<int>(i));
                std::string pillText = isCap ? "Press keys..." : shortcut;
                int pw = std::max(72, ui.measureText(pillText, UIFontRole::UISmall).first + 20);
                PixelRect pill{rowR.x + rowR.w - pw - 6, rowR.y + 4, pw, 24};
                pushTarget(pill, kKeyPill, static_cast<int>(i));
                ui.fillRoundedRect(pill, 5.0f, isCap ? theme.controls.itemSelected : theme.controls.inputBg);
                ui.strokeRoundedRect(pill, 5.0f, isCap ? theme.text.accent : theme.surfaces.borderStrong, 1.0f);
                int tw = ui.measureText(pillText, UIFontRole::UISmall).first;
                ui.drawText(pill.x + (pill.w - tw) / 2, pill.y + (pill.h - smallH) / 2, pillText,
                            UIFontRole::UISmall, isCap ? theme.text.accent : theme.text.secondary);

                y += 34;
            }
        }

        int totalContentH = (y + scrollY_) - (body.y + 18) + 24;
        maxScrollY_ = std::max(0, totalContentH - body.h);
        scrollY_ = std::clamp(scrollY_, 0, maxScrollY_);

        if (maxScrollY_ > 0)
        {
            float visRatio = static_cast<float>(body.h) / static_cast<float>(totalContentH);
            float scrRatio = static_cast<float>(scrollY_) / static_cast<float>(maxScrollY_);
            ui.drawScrollbar({body.x + body.w - 10, body.y + 4, 8, body.h - 8}, visRatio, scrRatio, theme);
        }

        ui.popClip();
        if (colorPicker_.isOpen())
            colorPicker_.render(ui, ws, theme);
        ui.popClip();
    }
} // namespace xterm
