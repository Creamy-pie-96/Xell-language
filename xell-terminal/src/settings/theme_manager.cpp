#include "theme_manager.hpp"
#include "settings_paths.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <unordered_map>

namespace fs = std::filesystem;

namespace xterm
{
    namespace
    {
        std::string trimCopy(const std::string &s)
        {
            size_t a = 0;
            while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a])))
                ++a;
            size_t b = s.size();
            while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1])))
                --b;
            return s.substr(a, b - a);
        }

        // Minimal flat/nested JSON string/number/bool extractor for .xell-theme.json
        // Supports section.key lookup via recursive object scanning.
        void parseJsonObject(const std::string &src, size_t &pos, const std::string &prefix,
                             std::unordered_map<std::string, std::string> &out)
        {
            auto skipWs = [&]()
            {
                while (pos < src.size() && std::isspace(static_cast<unsigned char>(src[pos])))
                    ++pos;
            };
            auto parseStr = [&]() -> std::string
            {
                if (pos >= src.size() || src[pos] != '"')
                    return "";
                ++pos;
                std::string res;
                while (pos < src.size())
                {
                    char ch = src[pos++];
                    if (ch == '"')
                        break;
                    if (ch == '\\' && pos < src.size())
                    {
                        char esc = src[pos++];
                        if (esc == 'n')
                            res.push_back('\n');
                        else if (esc == 't')
                            res.push_back('\t');
                        else
                            res.push_back(esc);
                    }
                    else
                    {
                        res.push_back(ch);
                    }
                }
                return res;
            };

            skipWs();
            if (pos >= src.size() || src[pos] != '{')
                return;
            ++pos;

            while (pos < src.size())
            {
                skipWs();
                if (pos >= src.size() || src[pos] == '}')
                {
                    if (pos < src.size())
                        ++pos;
                    return;
                }
                if (src[pos] == ',')
                {
                    ++pos;
                    continue;
                }
                if (src[pos] != '"')
                {
                    ++pos;
                    continue;
                }

                std::string key = parseStr();
                skipWs();
                if (pos < src.size() && src[pos] == ':')
                    ++pos;
                skipWs();

                std::string fullKey = prefix.empty() ? key : (prefix + "." + key);
                if (pos < src.size() && src[pos] == '{')
                {
                    parseJsonObject(src, pos, fullKey, out);
                }
                else if (pos < src.size() && src[pos] == '[')
                {
                    int depth = 1;
                    size_t start = pos++;
                    while (pos < src.size() && depth > 0)
                    {
                        if (src[pos] == '"')
                        {
                            parseStr();
                            continue;
                        }
                        if (src[pos] == '[')
                            ++depth;
                        else if (src[pos] == ']')
                            --depth;
                        ++pos;
                    }
                    out[fullKey] = src.substr(start, pos - start);
                }
                else if (pos < src.size() && src[pos] == '"')
                {
                    out[fullKey] = parseStr();
                }
                else
                {
                    size_t start = pos;
                    while (pos < src.size() && src[pos] != ',' && src[pos] != '}' &&
                           !std::isspace(static_cast<unsigned char>(src[pos])))
                        ++pos;
                    out[fullKey] = src.substr(start, pos - start);
                }
            }
        }

        std::string escapeJson(const std::string &s)
        {
            std::string out;
            out.reserve(s.size());
            for (char ch : s)
            {
                if (ch == '"' || ch == '\\')
                    out.push_back('\\');
                out.push_back(ch);
            }
            return out;
        }
    } // namespace

    ThemeManager &ThemeManager::instance()
    {
        static ThemeManager inst;
        return inst;
    }

    std::string ThemeManager::colorToHexRGBA(Color c)
    {
        char buf[16];
        std::snprintf(buf, sizeof(buf), "#%02X%02X%02X%02X", c.r, c.g, c.b, c.a);
        return std::string(buf);
    }

    bool ThemeManager::parseHexColor(const std::string &raw, Color &out)
    {
        std::string s = trimCopy(raw);
        if (!s.empty() && s[0] == '#')
            s = s.substr(1);
        if (s.size() != 6 && s.size() != 8)
            return false;
        for (char ch : s)
        {
            if (!std::isxdigit(static_cast<unsigned char>(ch)))
                return false;
        }
        unsigned long v = std::stoul(s, nullptr, 16);
        if (s.size() == 6)
        {
            out = Color{
                static_cast<uint8_t>((v >> 16) & 0xFF),
                static_cast<uint8_t>((v >> 8) & 0xFF),
                static_cast<uint8_t>(v & 0xFF),
                255};
        }
        else
        {
            out = Color{
                static_cast<uint8_t>((v >> 24) & 0xFF),
                static_cast<uint8_t>((v >> 16) & 0xFF),
                static_cast<uint8_t>((v >> 8) & 0xFF),
                static_cast<uint8_t>(v & 0xFF)};
        }
        return true;
    }

    std::string ThemeManager::slugify(const std::string &name)
    {
        std::string out;
        bool lastDash = false;
        for (char ch : name)
        {
            unsigned char uc = static_cast<unsigned char>(ch);
            if (std::isalnum(uc))
            {
                out.push_back(static_cast<char>(std::tolower(uc)));
                lastDash = false;
            }
            else if (!lastDash && !out.empty())
            {
                out.push_back('-');
                lastDash = true;
            }
        }
        while (!out.empty() && out.back() == '-')
            out.pop_back();
        return out.empty() ? "custom-theme" : out;
    }

    void ThemeManager::loadAll()
    {
        themes_.clear();
        activeIdx_ = 0;
        visual_ = VisualSettings{};

        // 1. Register built-in themes
        {
            ThemeEntry mg;
            mg.theme = makeMidnightGlassTheme();
            mg.builtIn = true;
            themes_.push_back(std::move(mg));

            ThemeEntry obs;
            obs.theme = makeDeepObsidianTheme();
            obs.builtIn = true;
            themes_.push_back(std::move(obs));
        }

        // 2. Load installed themes
        for (const auto &dir : settings_paths::getInstalledThemesDirs())
        {
            std::error_code ec;
            if (!fs::exists(dir, ec) || !fs::is_directory(dir, ec))
                continue;
            for (const auto &entry : fs::directory_iterator(dir, ec))
            {
                if (!entry.is_regular_file(ec))
                    continue;
                std::string fn = entry.path().filename().string();
                if (fn.size() > 16 && fn.substr(fn.size() - 16) == ".xell-theme.json")
                    loadThemeFile(entry.path().string(), true);
            }
        }

        // 3. Load user custom themes (overrides installed themes with same id)
        std::string userDir = settings_paths::getUserThemesDir();
        {
            std::error_code ec;
            if (fs::exists(userDir, ec) && fs::is_directory(userDir, ec))
            {
                for (const auto &entry : fs::directory_iterator(userDir, ec))
                {
                    if (!entry.is_regular_file(ec))
                        continue;
                    std::string fn = entry.path().filename().string();
                    if (fn.size() > 16 && fn.substr(fn.size() - 16) == ".xell-theme.json")
                        loadThemeFile(entry.path().string(), false);
                }
            }
        }

        // 4. Load active selection & visual settings
        loadSettingsFile();

        if (activeIdx_ >= 0 && activeIdx_ < static_cast<int>(themes_.size()))
        {
            UITheme t = themes_[activeIdx_].theme;
            applyGlassOpacity(t, visual_);
            ThemeRegistry::instance().registerTheme(t);
            ThemeRegistry::instance().setActive(t.id);
        }
    }

    void ThemeManager::loadThemeFile(const std::string &path, bool builtIn)
    {
        std::ifstream f(path);
        if (!f.is_open())
            return;
        std::string src((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        std::unordered_map<std::string, std::string> kv;
        size_t pos = 0;
        parseJsonObject(src, pos, "", kv);
        if (kv.empty())
            return;

        ThemeEntry entry;
        entry.theme = makeMidnightGlassTheme();
        entry.filePath = path;
        entry.builtIn = builtIn;

        auto getStr = [&](const char *k, std::string &dst)
        {
            auto it = kv.find(k);
            if (it != kv.end() && !it->second.empty())
                dst = it->second;
        };
        auto getBool = [&](const char *k, bool &dst)
        {
            auto it = kv.find(k);
            if (it != kv.end())
                dst = (it->second == "true");
        };
        auto getInt = [&](const char *k, int &dst)
        {
            auto it = kv.find(k);
            if (it != kv.end())
            {
                try
                {
                    dst = std::stoi(it->second);
                }
                catch (...)
                {
                }
            }
        };
        auto getFloat = [&](const char *k, float &dst)
        {
            auto it = kv.find(k);
            if (it != kv.end())
            {
                try
                {
                    dst = std::stof(it->second);
                }
                catch (...)
                {
                }
            }
        };
        auto getCol = [&](const char *k, Color &dst)
        {
            auto it = kv.find(k);
            if (it != kv.end())
                parseHexColor(it->second, dst);
        };

        getStr("id", entry.theme.id);
        getStr("displayName", entry.theme.displayName);
        getBool("isDark", entry.theme.isDark);

        getInt("visual.editorFontSize", entry.visual.editorFontSize);
        getFloat("visual.uiFontScale", entry.visual.uiFontScale);
        getInt("visual.glassOpacityPct", entry.visual.glassOpacityPct);
        getBool("visual.blurEnabled", entry.visual.blurEnabled);
        getBool("visual.wallpaperBlurMode", entry.visual.wallpaperBlurMode);
        getInt("visual.blurRadius", entry.visual.blurRadius);
        getInt("visual.frostedGrainPct", entry.visual.frostedGrainPct);
        getBool("visual.glassTitleBar", entry.visual.glassTitleBar);
        getBool("visual.glassSidebar", entry.visual.glassSidebar);
        getBool("visual.glassEditor", entry.visual.glassEditor);
        getBool("visual.glassTerminal", entry.visual.glassTerminal);
        getBool("visual.glassInspector", entry.visual.glassInspector);
        getBool("visual.glassAI", entry.visual.glassAI);

        getInt("metrics.topBarHeight", entry.theme.metrics.topBarHeight);
        getInt("metrics.statusBarHeight", entry.theme.metrics.statusBarHeight);
        getInt("metrics.activityBarWidth", entry.theme.metrics.activityBarWidth);
        getInt("metrics.tabBarHeight", entry.theme.metrics.tabBarHeight);
        getInt("metrics.panelHeaderHeight", entry.theme.metrics.panelHeaderHeight);
        getInt("metrics.treeRowHeight", entry.theme.metrics.treeRowHeight);
        getInt("metrics.treeIndent", entry.theme.metrics.treeIndent);
        getInt("metrics.windowRadius", entry.theme.metrics.windowRadius);
        getInt("metrics.cardRadius", entry.theme.metrics.cardRadius);

        getInt("opacities.titleBar", entry.theme.opacities.titleBar);
        getInt("opacities.statusBar", entry.theme.opacities.statusBar);
        getInt("opacities.activityBar", entry.theme.opacities.activityBar);
        getInt("opacities.sidebar", entry.theme.opacities.sidebar);
        getInt("opacities.editor", entry.theme.opacities.editor);
        getInt("opacities.terminal", entry.theme.opacities.terminal);
        getInt("opacities.inspector", entry.theme.opacities.inspector);
        getInt("opacities.aiPanel", entry.theme.opacities.aiPanel);
        entry.theme.opacities.titleBar = std::clamp(entry.theme.opacities.titleBar, 0, 100);
        entry.theme.opacities.statusBar = std::clamp(entry.theme.opacities.statusBar, 0, 100);
        entry.theme.opacities.activityBar = std::clamp(entry.theme.opacities.activityBar, 0, 100);
        entry.theme.opacities.sidebar = std::clamp(entry.theme.opacities.sidebar, 0, 100);
        entry.theme.opacities.editor = std::clamp(entry.theme.opacities.editor, 0, 100);
        entry.theme.opacities.terminal = std::clamp(entry.theme.opacities.terminal, 0, 100);
        entry.theme.opacities.inspector = std::clamp(entry.theme.opacities.inspector, 0, 100);
        entry.theme.opacities.aiPanel = std::clamp(entry.theme.opacities.aiPanel, 0, 100);

        getCol("surfaces.windowBackdrop", entry.theme.surfaces.windowBackdrop);
        getCol("surfaces.titleBarBg", entry.theme.surfaces.titleBarBg);
        getCol("surfaces.activityBarBg", entry.theme.surfaces.activityBarBg);
        getCol("surfaces.sidebarBg", entry.theme.surfaces.sidebarBg);
        getCol("surfaces.editorBg", entry.theme.surfaces.editorBg);
        getCol("surfaces.terminalBg", entry.theme.surfaces.terminalBg);
        getCol("surfaces.inspectorBg", entry.theme.surfaces.inspectorBg);
        getCol("surfaces.aiPanelBg", entry.theme.surfaces.aiPanelBg);
        getCol("surfaces.statusBarBg", entry.theme.surfaces.statusBarBg);
        getCol("surfaces.elevatedBg", entry.theme.surfaces.elevatedBg);
        getCol("surfaces.borderSubtle", entry.theme.surfaces.borderSubtle);
        getCol("surfaces.borderStrong", entry.theme.surfaces.borderStrong);
        getCol("surfaces.borderFocus", entry.theme.surfaces.borderFocus);

        getCol("text.primary", entry.theme.text.primary);
        getCol("text.secondary", entry.theme.text.secondary);
        getCol("text.muted", entry.theme.text.muted);
        getCol("text.disabled", entry.theme.text.disabled);
        getCol("text.accent", entry.theme.text.accent);
        getCol("text.onAccent", entry.theme.text.onAccent);

        getCol("controls.itemHover", entry.theme.controls.itemHover);
        getCol("controls.itemActive", entry.theme.controls.itemActive);
        getCol("controls.itemSelected", entry.theme.controls.itemSelected);
        getCol("controls.tabActiveBg", entry.theme.controls.tabActiveBg);
        getCol("controls.tabInactiveBg", entry.theme.controls.tabInactiveBg);
        getCol("controls.tabActiveIndicator", entry.theme.controls.tabActiveIndicator);
        getCol("controls.scrollbarThumb", entry.theme.controls.scrollbarThumb);
        getCol("controls.scrollbarThumbHover", entry.theme.controls.scrollbarThumbHover);
        getCol("controls.buttonBg", entry.theme.controls.buttonBg);
        getCol("controls.buttonHover", entry.theme.controls.buttonHover);
        getCol("controls.inputBg", entry.theme.controls.inputBg);
        getCol("controls.inputBorder", entry.theme.controls.inputBorder);
        getCol("controls.inputFocusBorder", entry.theme.controls.inputFocusBorder);
        getCol("controls.windowClose", entry.theme.controls.windowClose);
        getCol("controls.windowMinimize", entry.theme.controls.windowMinimize);
        getCol("controls.windowMaximize", entry.theme.controls.windowMaximize);

        getCol("syntax.keyword", entry.theme.syntax.keyword);
        getCol("syntax.preprocessor", entry.theme.syntax.preprocessor);
        getCol("syntax.type", entry.theme.syntax.type);
        getCol("syntax.function", entry.theme.syntax.function);
        getCol("syntax.variable", entry.theme.syntax.variable);
        getCol("syntax.member", entry.theme.syntax.member);
        getCol("syntax.string", entry.theme.syntax.string);
        getCol("syntax.number", entry.theme.syntax.number);
        getCol("syntax.comment", entry.theme.syntax.comment);
        getCol("syntax.operatorToken", entry.theme.syntax.operatorToken);
        getCol("syntax.punctuation", entry.theme.syntax.punctuation);
        getCol("syntax.constant", entry.theme.syntax.constant);
        getCol("syntax.errorUnderline", entry.theme.syntax.errorUnderline);
        getCol("syntax.warningUnderline", entry.theme.syntax.warningUnderline);

        getCol("editor.gutterBg", entry.theme.editor.gutterBg);
        getCol("editor.gutterText", entry.theme.editor.gutterText);
        getCol("editor.gutterActiveText", entry.theme.editor.gutterActiveText);
        getCol("editor.activeLineBg", entry.theme.editor.activeLineBg);
        getCol("editor.selectionBg", entry.theme.editor.selectionBg);
        getCol("editor.cursor", entry.theme.editor.cursor);
        getCol("editor.indentGuide", entry.theme.editor.indentGuide);
        getCol("editor.indentGuideActive", entry.theme.editor.indentGuideActive);

        getCol("terminal.bg", entry.theme.terminal.bg);
        getCol("terminal.fg", entry.theme.terminal.fg);
        getCol("terminal.cursor", entry.theme.terminal.cursor);
        getCol("terminal.selection", entry.theme.terminal.selection);

        getCol("status.info", entry.theme.status.info);
        getCol("status.success", entry.theme.status.success);
        getCol("status.warning", entry.theme.status.warning);
        getCol("status.error", entry.theme.status.error);
        getCol("status.gitAdded", entry.theme.status.gitAdded);
        getCol("status.gitModified", entry.theme.status.gitModified);
        getCol("status.gitDeleted", entry.theme.status.gitDeleted);

        for (auto &existing : themes_)
        {
            if (existing.theme.id == entry.theme.id)
            {
                existing = entry;
                return;
            }
        }
        themes_.push_back(std::move(entry));
    }

    void ThemeManager::loadSettingsFile()
    {
        std::string path = settings_paths::getSettingsFilePath();
        std::ifstream f(path);
        if (!f.is_open())
            return;
        std::string src((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        std::unordered_map<std::string, std::string> kv;
        size_t pos = 0;
        parseJsonObject(src, pos, "", kv);

        auto itId = kv.find("activeThemeId");
        if (itId != kv.end())
        {
            for (size_t i = 0; i < themes_.size(); ++i)
            {
                if (themes_[i].theme.id == itId->second)
                {
                    activeIdx_ = static_cast<int>(i);
                    break;
                }
            }
        }
        if (auto it = kv.find("editorFontSize"); it != kv.end())
        {
            try
            {
                visual_.editorFontSize = std::clamp(std::stoi(it->second), 8, 36);
            }
            catch (...)
            {
            }
        }
        if (auto it = kv.find("uiFontScale"); it != kv.end())
        {
            try
            {
                visual_.uiFontScale = std::clamp(std::stof(it->second), 0.8f, 1.5f);
            }
            catch (...)
            {
            }
        }
        if (auto it = kv.find("glassOpacityPct"); it != kv.end())
        {
            try
            {
                visual_.glassOpacityPct = std::clamp(std::stoi(it->second), 0, 100);
            }
            catch (...)
            {
            }
        }
        if (auto it = kv.find("blurEnabled"); it != kv.end())
            visual_.blurEnabled = (it->second == "true");
        if (auto it = kv.find("wallpaperBlurMode"); it != kv.end())
            visual_.wallpaperBlurMode = (it->second == "true");
        if (auto it = kv.find("blurRadius"); it != kv.end())
        {
            try
            {
                visual_.blurRadius = std::clamp(std::stoi(it->second), 0, 40);
            }
            catch (...)
            {
            }
        }
        if (auto it = kv.find("frostedGrainPct"); it != kv.end())
        {
            try
            {
                visual_.frostedGrainPct = std::clamp(std::stoi(it->second), 0, 100);
            }
            catch (...)
            {
            }
        }
        if (auto it = kv.find("glassTitleBar"); it != kv.end())
            visual_.glassTitleBar = (it->second == "true");
        if (auto it = kv.find("glassSidebar"); it != kv.end())
            visual_.glassSidebar = (it->second == "true");
        if (auto it = kv.find("glassEditor"); it != kv.end())
            visual_.glassEditor = (it->second == "true");
        if (auto it = kv.find("glassTerminal"); it != kv.end())
            visual_.glassTerminal = (it->second == "true");
        if (auto it = kv.find("glassInspector"); it != kv.end())
            visual_.glassInspector = (it->second == "true");
        if (auto it = kv.find("glassAI"); it != kv.end())
            visual_.glassAI = (it->second == "true");
        if (auto it = kv.find("petEnabled"); it != kv.end())
            visual_.petEnabled = (it->second == "true");
        if (auto it = kv.find("petCat"); it != kv.end())
            visual_.petCat = (it->second == "true");
        if (auto it = kv.find("petFox"); it != kv.end())
            visual_.petFox = (it->second == "true");
        if (auto it = kv.find("petOwl"); it != kv.end())
            visual_.petOwl = (it->second == "true");
        if (auto it = kv.find("jellyUiEnabled"); it != kv.end())
            visual_.jellyUiEnabled = (it->second == "true");
        if (auto it = kv.find("jellyTextEnabled"); it != kv.end())
            visual_.jellyTextEnabled = (it->second == "true");
        if (auto it = kv.find("jellyWobblinessPct"); it != kv.end())
        {
            try { visual_.jellyWobblinessPct = std::clamp(std::stoi(it->second), 25, 200); } catch (...) {}
        }
        if (auto it = kv.find("jellyMouseSensitivityPct"); it != kv.end())
        {
            try { visual_.jellyMouseSensitivityPct = std::clamp(std::stoi(it->second), 10, 200); } catch (...) {}
        }
        if (auto it = kv.find("petAwarenessRadiusPx"); it != kv.end())
        {
            try { visual_.petAwarenessRadiusPx = std::clamp(std::stoi(it->second), 30, 800); } catch (...) {}
        }
        if (auto it = kv.find("petQuiet"); it != kv.end())
            visual_.petQuiet = (it->second == "true");
        if (auto it = kv.find("petHeadLookInnerPx"); it != kv.end())
        {
            try { visual_.petHeadLookInnerPx = std::clamp(std::stoi(it->second), 0, 400); } catch (...) {}
        }
    }

    bool ThemeManager::saveSettings()
    {
        if (!settings_paths::ensureUserDirs())
            return false;
        std::string activeId = (activeIdx_ >= 0 && activeIdx_ < static_cast<int>(themes_.size()))
                                   ? themes_[activeIdx_].theme.id
                                   : "midnight-glass";
        std::ofstream f(settings_paths::getSettingsFilePath());
        if (!f.is_open())
            return false;
        f << "{\n"
          << "  \"activeThemeId\": \"" << escapeJson(activeId) << "\",\n"
          << "  \"editorFontSize\": " << visual_.editorFontSize << ",\n"
          << "  \"uiFontScale\": " << visual_.uiFontScale << ",\n"
          << "  \"glassOpacityPct\": " << visual_.glassOpacityPct << ",\n"
          << "  \"blurEnabled\": " << (visual_.blurEnabled ? "true" : "false") << ",\n"
          << "  \"wallpaperBlurMode\": " << (visual_.wallpaperBlurMode ? "true" : "false") << ",\n"
          << "  \"blurRadius\": " << visual_.blurRadius << ",\n"
          << "  \"frostedGrainPct\": " << visual_.frostedGrainPct << ",\n"
          << "  \"glassTitleBar\": " << (visual_.glassTitleBar ? "true" : "false") << ",\n"
          << "  \"glassSidebar\": " << (visual_.glassSidebar ? "true" : "false") << ",\n"
          << "  \"glassEditor\": " << (visual_.glassEditor ? "true" : "false") << ",\n"
          << "  \"glassTerminal\": " << (visual_.glassTerminal ? "true" : "false") << ",\n"
          << "  \"glassInspector\": " << (visual_.glassInspector ? "true" : "false") << ",\n"
          << "  \"glassAI\": " << (visual_.glassAI ? "true" : "false") << ",\n"
          << "  \"petEnabled\": " << (visual_.petEnabled ? "true" : "false") << ",\n"
          << "  \"petCat\": " << (visual_.petCat ? "true" : "false") << ",\n"
          << "  \"petFox\": " << (visual_.petFox ? "true" : "false") << ",\n"
          << "  \"petOwl\": " << (visual_.petOwl ? "true" : "false") << ",\n"
          << "  \"jellyUiEnabled\": " << (visual_.jellyUiEnabled ? "true" : "false") << ",\n"
          << "  \"jellyTextEnabled\": " << (visual_.jellyTextEnabled ? "true" : "false") << ",\n"
          << "  \"jellyWobblinessPct\": " << visual_.jellyWobblinessPct << ",\n"
          << "  \"jellyMouseSensitivityPct\": " << visual_.jellyMouseSensitivityPct << ",\n"
          << "  \"petAwarenessRadiusPx\": " << visual_.petAwarenessRadiusPx << ",\n"
          << "  \"petQuiet\": " << (visual_.petQuiet ? "true" : "false") << ",\n"
          << "  \"petHeadLookInnerPx\": " << visual_.petHeadLookInnerPx << "\n"
          << "}\n";
        return f.good();
    }

    ThemeEntry *ThemeManager::activeEntry()
    {
        if (activeIdx_ < 0 || activeIdx_ >= static_cast<int>(themes_.size()))
            return nullptr;
        return &themes_[activeIdx_];
    }

    const ThemeEntry *ThemeManager::activeEntry() const
    {
        if (activeIdx_ < 0 || activeIdx_ >= static_cast<int>(themes_.size()))
            return nullptr;
        return &themes_[activeIdx_];
    }

    bool ThemeManager::selectTheme(const std::string &id)
    {
        for (size_t i = 0; i < themes_.size(); ++i)
        {
            if (themes_[i].theme.id == id)
            {
                activeIdx_ = static_cast<int>(i);
                visual_ = themes_[i].visual;
                applyLive(themes_[i].theme, visual_, true);
                return true;
            }
        }
        return false;
    }

    bool ThemeManager::cycleTheme()
    {
        if (themes_.empty())
            return false;
        activeIdx_ = (activeIdx_ + 1) % static_cast<int>(themes_.size());
        visual_ = themes_[activeIdx_].visual;
        applyLive(themes_[activeIdx_].theme, visual_, true);
        return true;
    }

    bool ThemeManager::saveTheme(ThemeEntry &entry)
    {
        if (!settings_paths::ensureUserDirs())
            return false;

        std::string slug = slugify(entry.theme.id.empty() ? entry.theme.displayName : entry.theme.id);
        entry.theme.id = slug;
        if (entry.filePath.empty() || entry.builtIn)
        {
            entry.filePath = (fs::path(settings_paths::getUserThemesDir()) / (slug + ".xell-theme.json")).string();
            entry.builtIn = false;
        }

        std::ofstream f(entry.filePath);
        if (!f.is_open())
            return false;

        const UITheme &t = entry.theme;
        const VisualSettings &v = entry.visual;
        f << "{\n"
          << "  \"id\": \"" << escapeJson(t.id) << "\",\n"
          << "  \"displayName\": \"" << escapeJson(t.displayName) << "\",\n"
          << "  \"isDark\": " << (t.isDark ? "true" : "false") << ",\n"
          << "  \"visual\": {\n"
          << "    \"editorFontSize\": " << v.editorFontSize << ",\n"
          << "    \"uiFontScale\": " << v.uiFontScale << ",\n"
          << "    \"glassOpacityPct\": " << v.glassOpacityPct << ",\n"
          << "    \"blurEnabled\": " << (v.blurEnabled ? "true" : "false") << ",\n"
          << "    \"wallpaperBlurMode\": " << (v.wallpaperBlurMode ? "true" : "false") << ",\n"
          << "    \"blurRadius\": " << v.blurRadius << ",\n"
          << "    \"frostedGrainPct\": " << v.frostedGrainPct << ",\n"
          << "    \"glassTitleBar\": " << (v.glassTitleBar ? "true" : "false") << ",\n"
          << "    \"glassSidebar\": " << (v.glassSidebar ? "true" : "false") << ",\n"
          << "    \"glassEditor\": " << (v.glassEditor ? "true" : "false") << ",\n"
          << "    \"glassTerminal\": " << (v.glassTerminal ? "true" : "false") << ",\n"
          << "    \"glassInspector\": " << (v.glassInspector ? "true" : "false") << ",\n"
          << "    \"glassAI\": " << (v.glassAI ? "true" : "false") << "\n"
          << "  },\n"
          << "  \"metrics\": {\n"
          << "    \"topBarHeight\": " << t.metrics.topBarHeight << ",\n"
          << "    \"statusBarHeight\": " << t.metrics.statusBarHeight << ",\n"
          << "    \"activityBarWidth\": " << t.metrics.activityBarWidth << ",\n"
          << "    \"tabBarHeight\": " << t.metrics.tabBarHeight << ",\n"
          << "    \"panelHeaderHeight\": " << t.metrics.panelHeaderHeight << ",\n"
          << "    \"treeRowHeight\": " << t.metrics.treeRowHeight << ",\n"
          << "    \"treeIndent\": " << t.metrics.treeIndent << ",\n"
          << "    \"windowRadius\": " << t.metrics.windowRadius << ",\n"
          << "    \"cardRadius\": " << t.metrics.cardRadius << "\n"
          << "  },\n"
          << "  \"opacities\": {\n"
          << "    \"titleBar\": " << t.opacities.titleBar << ",\n"
          << "    \"statusBar\": " << t.opacities.statusBar << ",\n"
          << "    \"activityBar\": " << t.opacities.activityBar << ",\n"
          << "    \"sidebar\": " << t.opacities.sidebar << ",\n"
          << "    \"editor\": " << t.opacities.editor << ",\n"
          << "    \"terminal\": " << t.opacities.terminal << ",\n"
          << "    \"inspector\": " << t.opacities.inspector << ",\n"
          << "    \"aiPanel\": " << t.opacities.aiPanel << "\n"
          << "  },\n"
          << "  \"surfaces\": {\n"
          << "    \"windowBackdrop\": \"" << colorToHexRGBA(t.surfaces.windowBackdrop) << "\",\n"
          << "    \"titleBarBg\": \"" << colorToHexRGBA(t.surfaces.titleBarBg) << "\",\n"
          << "    \"activityBarBg\": \"" << colorToHexRGBA(t.surfaces.activityBarBg) << "\",\n"
          << "    \"sidebarBg\": \"" << colorToHexRGBA(t.surfaces.sidebarBg) << "\",\n"
          << "    \"editorBg\": \"" << colorToHexRGBA(t.surfaces.editorBg) << "\",\n"
          << "    \"terminalBg\": \"" << colorToHexRGBA(t.surfaces.terminalBg) << "\",\n"
          << "    \"inspectorBg\": \"" << colorToHexRGBA(t.surfaces.inspectorBg) << "\",\n"
          << "    \"aiPanelBg\": \"" << colorToHexRGBA(t.surfaces.aiPanelBg) << "\",\n"
          << "    \"statusBarBg\": \"" << colorToHexRGBA(t.surfaces.statusBarBg) << "\",\n"
          << "    \"elevatedBg\": \"" << colorToHexRGBA(t.surfaces.elevatedBg) << "\",\n"
          << "    \"borderSubtle\": \"" << colorToHexRGBA(t.surfaces.borderSubtle) << "\",\n"
          << "    \"borderStrong\": \"" << colorToHexRGBA(t.surfaces.borderStrong) << "\",\n"
          << "    \"borderFocus\": \"" << colorToHexRGBA(t.surfaces.borderFocus) << "\"\n"
          << "  },\n"
          << "  \"text\": {\n"
          << "    \"primary\": \"" << colorToHexRGBA(t.text.primary) << "\",\n"
          << "    \"secondary\": \"" << colorToHexRGBA(t.text.secondary) << "\",\n"
          << "    \"muted\": \"" << colorToHexRGBA(t.text.muted) << "\",\n"
          << "    \"disabled\": \"" << colorToHexRGBA(t.text.disabled) << "\",\n"
          << "    \"accent\": \"" << colorToHexRGBA(t.text.accent) << "\",\n"
          << "    \"onAccent\": \"" << colorToHexRGBA(t.text.onAccent) << "\"\n"
          << "  },\n"
          << "  \"controls\": {\n"
          << "    \"itemHover\": \"" << colorToHexRGBA(t.controls.itemHover) << "\",\n"
          << "    \"itemActive\": \"" << colorToHexRGBA(t.controls.itemActive) << "\",\n"
          << "    \"itemSelected\": \"" << colorToHexRGBA(t.controls.itemSelected) << "\",\n"
          << "    \"tabActiveBg\": \"" << colorToHexRGBA(t.controls.tabActiveBg) << "\",\n"
          << "    \"tabInactiveBg\": \"" << colorToHexRGBA(t.controls.tabInactiveBg) << "\",\n"
          << "    \"tabActiveIndicator\": \"" << colorToHexRGBA(t.controls.tabActiveIndicator) << "\",\n"
          << "    \"scrollbarThumb\": \"" << colorToHexRGBA(t.controls.scrollbarThumb) << "\",\n"
          << "    \"scrollbarThumbHover\": \"" << colorToHexRGBA(t.controls.scrollbarThumbHover) << "\",\n"
          << "    \"buttonBg\": \"" << colorToHexRGBA(t.controls.buttonBg) << "\",\n"
          << "    \"buttonHover\": \"" << colorToHexRGBA(t.controls.buttonHover) << "\",\n"
          << "    \"inputBg\": \"" << colorToHexRGBA(t.controls.inputBg) << "\",\n"
          << "    \"inputBorder\": \"" << colorToHexRGBA(t.controls.inputBorder) << "\",\n"
          << "    \"inputFocusBorder\": \"" << colorToHexRGBA(t.controls.inputFocusBorder) << "\",\n"
          << "    \"windowClose\": \"" << colorToHexRGBA(t.controls.windowClose) << "\",\n"
          << "    \"windowMinimize\": \"" << colorToHexRGBA(t.controls.windowMinimize) << "\",\n"
          << "    \"windowMaximize\": \"" << colorToHexRGBA(t.controls.windowMaximize) << "\"\n"
          << "  },\n"
          << "  \"syntax\": {\n"
          << "    \"keyword\": \"" << colorToHexRGBA(t.syntax.keyword) << "\",\n"
          << "    \"preprocessor\": \"" << colorToHexRGBA(t.syntax.preprocessor) << "\",\n"
          << "    \"type\": \"" << colorToHexRGBA(t.syntax.type) << "\",\n"
          << "    \"function\": \"" << colorToHexRGBA(t.syntax.function) << "\",\n"
          << "    \"variable\": \"" << colorToHexRGBA(t.syntax.variable) << "\",\n"
          << "    \"member\": \"" << colorToHexRGBA(t.syntax.member) << "\",\n"
          << "    \"string\": \"" << colorToHexRGBA(t.syntax.string) << "\",\n"
          << "    \"number\": \"" << colorToHexRGBA(t.syntax.number) << "\",\n"
          << "    \"comment\": \"" << colorToHexRGBA(t.syntax.comment) << "\",\n"
          << "    \"operatorToken\": \"" << colorToHexRGBA(t.syntax.operatorToken) << "\",\n"
          << "    \"punctuation\": \"" << colorToHexRGBA(t.syntax.punctuation) << "\",\n"
          << "    \"constant\": \"" << colorToHexRGBA(t.syntax.constant) << "\",\n"
          << "    \"errorUnderline\": \"" << colorToHexRGBA(t.syntax.errorUnderline) << "\",\n"
          << "    \"warningUnderline\": \"" << colorToHexRGBA(t.syntax.warningUnderline) << "\"\n"
          << "  },\n"
          << "  \"editor\": {\n"
          << "    \"gutterBg\": \"" << colorToHexRGBA(t.editor.gutterBg) << "\",\n"
          << "    \"gutterText\": \"" << colorToHexRGBA(t.editor.gutterText) << "\",\n"
          << "    \"gutterActiveText\": \"" << colorToHexRGBA(t.editor.gutterActiveText) << "\",\n"
          << "    \"activeLineBg\": \"" << colorToHexRGBA(t.editor.activeLineBg) << "\",\n"
          << "    \"selectionBg\": \"" << colorToHexRGBA(t.editor.selectionBg) << "\",\n"
          << "    \"cursor\": \"" << colorToHexRGBA(t.editor.cursor) << "\",\n"
          << "    \"indentGuide\": \"" << colorToHexRGBA(t.editor.indentGuide) << "\",\n"
          << "    \"indentGuideActive\": \"" << colorToHexRGBA(t.editor.indentGuideActive) << "\"\n"
          << "  },\n"
          << "  \"terminal\": {\n"
          << "    \"bg\": \"" << colorToHexRGBA(t.terminal.bg) << "\",\n"
          << "    \"fg\": \"" << colorToHexRGBA(t.terminal.fg) << "\",\n"
          << "    \"cursor\": \"" << colorToHexRGBA(t.terminal.cursor) << "\",\n"
          << "    \"selection\": \"" << colorToHexRGBA(t.terminal.selection) << "\"\n"
          << "  },\n"
          << "  \"status\": {\n"
          << "    \"info\": \"" << colorToHexRGBA(t.status.info) << "\",\n"
          << "    \"success\": \"" << colorToHexRGBA(t.status.success) << "\",\n"
          << "    \"warning\": \"" << colorToHexRGBA(t.status.warning) << "\",\n"
          << "    \"error\": \"" << colorToHexRGBA(t.status.error) << "\",\n"
          << "    \"gitAdded\": \"" << colorToHexRGBA(t.status.gitAdded) << "\",\n"
          << "    \"gitModified\": \"" << colorToHexRGBA(t.status.gitModified) << "\",\n"
          << "    \"gitDeleted\": \"" << colorToHexRGBA(t.status.gitDeleted) << "\"\n"
          << "  }\n"
          << "}\n";
        return f.good();
    }

    ThemeEntry *ThemeManager::createNewTheme(const std::string &displayName, const ThemeEntry *base)
    {
        const ThemeEntry *src = base ? base : activeEntry();
        ThemeEntry next = src ? *src : ThemeEntry{};
        if (!src)
            next.theme = makeMidnightGlassTheme();

        std::string baseSlug = slugify(displayName);
        std::string uniqueSlug = baseSlug;
        int suffix = 2;
        auto existsId = [&](const std::string &id)
        {
            for (const auto &e : themes_)
                if (e.theme.id == id)
                    return true;
            return false;
        };
        while (existsId(uniqueSlug))
            uniqueSlug = baseSlug + "-" + std::to_string(suffix++);

        next.theme.id = uniqueSlug;
        next.theme.displayName = displayName.empty() ? "Custom Theme" : displayName;
        next.builtIn = false;
        next.filePath.clear();
        next.visual = visual_;

        saveTheme(next);
        themes_.push_back(next);
        activeIdx_ = static_cast<int>(themes_.size()) - 1;
        applyLive(themes_[activeIdx_].theme, themes_[activeIdx_].visual, true);
        return &themes_[activeIdx_];
    }

    bool ThemeManager::deleteTheme(const std::string &id)
    {
        for (size_t i = 0; i < themes_.size(); ++i)
        {
            if (themes_[i].theme.id == id)
            {
                if (themes_[i].builtIn)
                    return false;
                if (!themes_[i].filePath.empty())
                {
                    std::error_code ec;
                    fs::remove(themes_[i].filePath, ec);
                }
                themes_.erase(themes_.begin() + static_cast<ptrdiff_t>(i));
                if (activeIdx_ >= static_cast<int>(themes_.size()))
                    activeIdx_ = std::max(0, static_cast<int>(themes_.size()) - 1);
                if (auto *cur = activeEntry())
                    applyLive(cur->theme, cur->visual, true);
                return true;
            }
        }
        return false;
    }

    void ThemeManager::applyGlassOpacity(UITheme &t, const VisualSettings &v)
    {
        auto computeAlpha = [&](bool glassOn, int secPct) -> uint8_t
        {
            if (!glassOn)
                return 255;
            float master = static_cast<float>(std::clamp(v.glassOpacityPct, 0, 100)) / 100.0f;
            float sec = static_cast<float>(std::clamp(secPct, 0, 100)) / 100.0f;
            float eff = master * sec;
            float curved = v.wallpaperBlurMode
                               ? eff
                               : ((eff <= 0.0f) ? 0.0f : std::pow(eff, 0.55f));
            int a = static_cast<int>(std::lround(curved * 255.0f));
            return static_cast<uint8_t>(std::clamp(a, 0, 255));
        };

        t.surfaces.titleBarBg.a = computeAlpha(v.glassTitleBar, t.opacities.titleBar);
        t.surfaces.statusBarBg.a = computeAlpha(v.glassTitleBar, t.opacities.statusBar);
        t.surfaces.activityBarBg.a = computeAlpha(v.glassSidebar, t.opacities.activityBar);
        t.surfaces.sidebarBg.a = computeAlpha(v.glassSidebar, t.opacities.sidebar);
        t.surfaces.editorBg.a = computeAlpha(v.glassEditor, t.opacities.editor);
        t.surfaces.windowBackdrop.a = computeAlpha(v.glassEditor, t.opacities.editor);
        uint8_t termA = computeAlpha(v.glassTerminal, t.opacities.terminal);
        t.surfaces.terminalBg.a = termA;
        t.terminal.bg.a = termA;
        t.surfaces.inspectorBg.a = computeAlpha(v.glassInspector, t.opacities.inspector);
        uint8_t aiA = computeAlpha(v.glassAI, t.opacities.aiPanel);
        t.surfaces.aiPanelBg.a = aiA;
        t.ai.bg.a = aiA;
        t.ai.composerBg.a = v.glassAI ? static_cast<uint8_t>(std::clamp((aiA * 72) / 100, 0, 220)) : 255;
        t.ai.sendButtonBg.a = v.glassAI ? static_cast<uint8_t>(std::clamp((aiA * 85) / 100, 0, 235)) : 255;
    }

    void ThemeManager::applyLive(const UITheme &theme, const VisualSettings &visual, bool persistSettings)
    {
        visual_ = visual;
        UITheme effective = theme;
        applyGlassOpacity(effective, visual_);
        ThemeRegistry::instance().registerTheme(effective);
        ThemeRegistry::instance().setActive(effective.id);
        if (persistSettings)
            saveSettings();
        if (onLiveThemeApply)
            onLiveThemeApply(effective, visual_);
    }
} // namespace xterm
