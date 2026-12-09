#include "ai_panel.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace xterm
{
    AIPanel::AIPanel()
    {
        clearChat();
    }

    void AIPanel::clearChat()
    {
        messages_.clear();
        messages_.push_back({false,
                             "Ready for **Xell workspace** context & code help.\n\n"
                             "Ask a question or paste code below (`Enter` to send, `Shift+Enter` for newline).",
                             false});
        scrollY_ = 0;
        stickToBottom_ = true;
    }

    bool AIPanel::wantsIBeamCursor(int mx, int my) const
    {
        return composerRect_.contains(mx, my) && !sendBtnRect_.contains(mx, my);
    }

    bool AIPanel::wantsPointerCursor(int mx, int my) const
    {
        if (sendBtnRect_.contains(mx, my) || clearBtnRect_.contains(mx, my) || vScrollRect_.contains(mx, my))
            return true;
        for (const auto &hit : copyHits_)
        {
            if (hit.rect.contains(mx, my))
                return true;
        }
        return false;
    }

    int AIPanel::computeComposerHeight(UIRenderer &ui, int availW) const
    {
        int lh = ui.lineHeight(UIFontRole::UIRegular);
        int textW = std::max(40, availW - 48);
        auto lines = wrapComposerLines(ui, textW);
        int visLines = std::clamp(static_cast<int>(lines.size()), 1, 5);
        return std::max(54, visLines * (lh + 3) + 24);
    }

    std::vector<std::string> AIPanel::wrapComposerLines(UIRenderer &ui, int textW,
                                                        std::vector<size_t> *lineStartsOut) const
    {
        std::vector<std::string> out;
        if (lineStartsOut)
            lineStartsOut->clear();

        if (draft_.empty())
        {
            out.push_back("");
            if (lineStartsOut)
                lineStartsOut->push_back(0);
            return out;
        }

        size_t i = 0;
        while (i <= draft_.size())
        {
            size_t nl = draft_.find('\n', i);
            size_t segEnd = (nl == std::string::npos) ? draft_.size() : nl;
            std::string seg = draft_.substr(i, segEnd - i);

            if (seg.empty())
            {
                out.push_back("");
                if (lineStartsOut)
                    lineStartsOut->push_back(i);
            }
            else
            {
                size_t pos = 0;
                while (pos < seg.size())
                {
                    size_t len = seg.size() - pos;
                    while (len > 1 && ui.measureText(seg.substr(pos, len), UIFontRole::UIRegular).first > textW)
                    {
                        --len;
                    }
                    // Try word boundary if splitting mid-line
                    if (pos + len < seg.size())
                    {
                        size_t sp = seg.rfind(' ', pos + len);
                        if (sp != std::string::npos && sp > pos)
                            len = sp - pos + 1;
                    }
                    out.push_back(seg.substr(pos, len));
                    if (lineStartsOut)
                        lineStartsOut->push_back(i + pos);
                    pos += len;
                }
            }

            if (nl == std::string::npos)
                break;
            i = nl + 1;
        }
        return out;
    }

    void AIPanel::appendAssistantStub(const std::string &prompt)
    {
        std::string reply =
            "Offline assistant preview for: `" + prompt.substr(0, std::min<size_t>(prompt.size(), 64)) + "`\n\n"
            "Connect `AIPanel::setOnSendPrompt(...)` to stream live model responses. "
            "Here is a sample Xell snippet:\n\n"
            "```xell\n"
            "fn greet(name):\n"
            "    print(\"Hello, \" + name)\n"
            ";\n"
            "greet(\"Xell\")\n"
            "```";
        messages_.push_back({false, std::move(reply), false});
        stickToBottom_ = true;
    }

    void AIPanel::submitPrompt()
    {
        // Trim whitespace-only prompts
        bool hasNonSpace = false;
        for (char c : draft_)
        {
            if (c != ' ' && c != '\t' && c != '\n' && c != '\r')
            {
                hasNonSpace = true;
                break;
            }
        }
        if (!hasNonSpace)
            return;

        std::string prompt = draft_;
        draft_.clear();
        caretPos_ = 0;
        messages_.push_back({true, prompt, false});
        stickToBottom_ = true;

        if (onSendPrompt_)
        {
            size_t replyIdx = messages_.size();
            messages_.push_back({false, "", true});
            onSendPrompt_(prompt, [this, replyIdx](const std::string &chunk, bool done)
                          {
                              if (replyIdx < messages_.size())
                              {
                                  messages_[replyIdx].text += chunk;
                                  messages_[replyIdx].streaming = !done;
                                  stickToBottom_ = true;
                              }
                          });
        }
        else
        {
            appendAssistantStub(prompt);
        }
    }

    void AIPanel::clearHover()
    {
        hoverX_ = -1;
        hoverY_ = -1;
        scrollbarHovered_ = false;
    }

    void AIPanel::addFileContext(const std::string &filePath, const std::string &displayName)
    {
        if (filePath.empty())
            return;
        std::string name = displayName.empty()
                               ? std::filesystem::path(filePath).filename().string()
                               : displayName;

        std::string snippet;
        std::ifstream in(filePath, std::ios::binary);
        if (in)
        {
            std::string buf(8192, '\0');
            in.read(buf.data(), static_cast<std::streamsize>(buf.size()));
            buf.resize(static_cast<size_t>(in.gcount()));
            if (!buf.empty())
                snippet = "\n```\n" + buf + (in.eof() ? "\n```\n" : "\n... (truncated)\n```\n");
        }

        std::string addition = "@" + name + " (" + filePath + ")" + snippet;
        if (!draft_.empty() && draft_.back() != '\n')
            draft_ += "\n";
        draft_ += addition;
        caretPos_ = draft_.size();
        focusComposer();
    }

    bool AIPanel::handleEvent(const SDL_Event &ev, const PixelRect &bounds)
    {
        bounds_ = bounds;
        if (bounds.empty())
            return false;

        if (ev.type == SDL_EVENT_MOUSE_MOTION)
        {
            auto findCopyHover = [&](int x, int y) -> int
            {
                for (size_t i = 0; i < copyHits_.size(); ++i)
                {
                    if (copyHits_[i].rect.contains(x, y))
                        return static_cast<int>(i);
                }
                return -1;
            };

            const bool prevSendHov = sendBtnRect_.contains(hoverX_, hoverY_);
            const bool prevClearHov = clearBtnRect_.contains(hoverX_, hoverY_);
            const bool prevScrollHov = scrollbarHovered_;
            const int prevCopyIdx = findCopyHover(hoverX_, hoverY_);

            hoverX_ = static_cast<int>(ev.motion.x);
            hoverY_ = static_cast<int>(ev.motion.y);
            scrollbarHovered_ = !vScrollRect_.empty() && vScrollRect_.contains(hoverX_, hoverY_);

            if (draggingScrollbar_ && (ev.motion.state & SDL_BUTTON_LMASK) && !vScrollRect_.empty())
            {
                float ratio = std::clamp(static_cast<float>(hoverY_ - vScrollRect_.y) /
                                             static_cast<float>(std::max(1, vScrollRect_.h)),
                                         0.0f, 1.0f);
                scrollY_ = std::clamp(static_cast<int>(std::lround(ratio * static_cast<float>(maxScrollY_))),
                                      0, maxScrollY_);
                stickToBottom_ = (scrollY_ >= maxScrollY_ - 4);
                return true;
            }

            const bool curSendHov = sendBtnRect_.contains(hoverX_, hoverY_);
            const bool curClearHov = clearBtnRect_.contains(hoverX_, hoverY_);
            const int curCopyIdx = findCopyHover(hoverX_, hoverY_);
            return (curSendHov != prevSendHov || curClearHov != prevClearHov ||
                    scrollbarHovered_ != prevScrollHov || curCopyIdx != prevCopyIdx);
        }

        if (ev.type == SDL_EVENT_MOUSE_BUTTON_UP && ev.button.button == SDL_BUTTON_LEFT)
        {
            if (draggingScrollbar_)
            {
                draggingScrollbar_ = false;
                return true;
            }
            return false;
        }

        if (ev.type == SDL_EVENT_MOUSE_WHEEL)
        {
            int wx = static_cast<int>(ev.wheel.mouse_x);
            int wy = static_cast<int>(ev.wheel.mouse_y);
            if (wx == 0 && wy == 0)
            {
                float fmx = -1.0f, fmy = -1.0f;
                SDL_GetMouseState(&fmx, &fmy);
                wx = static_cast<int>(fmx);
                wy = static_cast<int>(fmy);
            }
            if (bounds.contains(wx, wy))
            {
                int dy = static_cast<int>(std::lround(ev.wheel.y * 36.0f));
                scrollY_ = std::clamp(scrollY_ - dy, 0, maxScrollY_);
                stickToBottom_ = (scrollY_ >= maxScrollY_ - 4);
                return true;
            }
            return false;
        }

        if (ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN && ev.button.button == SDL_BUTTON_LEFT)
        {
            int mx = static_cast<int>(ev.button.x);
            int my = static_cast<int>(ev.button.y);
            if (!bounds.contains(mx, my))
            {
                composerFocused_ = false;
                return false;
            }

            caretResetMs_ = SDL_GetTicks();

            if (!vScrollRect_.empty() && vScrollRect_.contains(mx, my))
            {
                draggingScrollbar_ = true;
                float ratio = std::clamp(static_cast<float>(my - vScrollRect_.y) /
                                             static_cast<float>(std::max(1, vScrollRect_.h)),
                                         0.0f, 1.0f);
                scrollY_ = std::clamp(static_cast<int>(std::lround(ratio * static_cast<float>(maxScrollY_))),
                                      0, maxScrollY_);
                stickToBottom_ = (scrollY_ >= maxScrollY_ - 4);
                return true;
            }

            if (clearBtnRect_.contains(mx, my))
            {
                clearChat();
                return true;
            }

            if (sendBtnRect_.contains(mx, my))
            {
                composerFocused_ = true;
                submitPrompt();
                return true;
            }

            for (const auto &hit : copyHits_)
            {
                if (hit.rect.contains(mx, my))
                {
                    SDL_SetClipboardText(hit.code.c_str());
                    copiedBlockIdx_ = hit.blockIndex;
                    copiedUntilMs_ = SDL_GetTicks() + 1400;
                    return true;
                }
            }

            if (composerRect_.contains(mx, my))
            {
                composerFocused_ = true;
                caretPos_ = draft_.size();
                return true;
            }

            composerFocused_ = false;
            return true;
        }

        if (!composerFocused_)
            return false;

        if (ev.type == SDL_EVENT_TEXT_INPUT)
        {
            caretResetMs_ = SDL_GetTicks();
            std::string txt = ev.text.text;
            caretPos_ = std::min(caretPos_, draft_.size());
            draft_.insert(caretPos_, txt);
            caretPos_ += txt.size();
            return true;
        }

        if (ev.type == SDL_EVENT_KEY_DOWN)
        {
            const auto &key = ev.key;
            caretResetMs_ = SDL_GetTicks();
            bool ctrl = (key.mod & SDL_KMOD_CTRL) != 0;
            bool shift = (key.mod & SDL_KMOD_SHIFT) != 0;
            caretPos_ = std::min(caretPos_, draft_.size());

            if (key.key == SDLK_ESCAPE)
            {
                composerFocused_ = false;
                return true;
            }
            if (key.key == SDLK_RETURN || key.key == SDLK_KP_ENTER)
            {
                if (shift)
                {
                    draft_.insert(caretPos_, 1, '\n');
                    ++caretPos_;
                }
                else
                {
                    submitPrompt();
                }
                return true;
            }
            if (ctrl && key.key == SDLK_V)
            {
                char *clip = SDL_GetClipboardText();
                if (clip)
                {
                    std::string s(clip);
                    SDL_free(clip);
                    draft_.insert(caretPos_, s);
                    caretPos_ += s.size();
                }
                return true;
            }
            if (key.key == SDLK_BACKSPACE)
            {
                if (caretPos_ > 0 && !draft_.empty())
                {
                    draft_.erase(caretPos_ - 1, 1);
                    --caretPos_;
                }
                return true;
            }
            if (key.key == SDLK_DELETE)
            {
                if (caretPos_ < draft_.size())
                    draft_.erase(caretPos_, 1);
                return true;
            }
            if (key.key == SDLK_LEFT)
            {
                if (caretPos_ > 0)
                    --caretPos_;
                return true;
            }
            if (key.key == SDLK_RIGHT)
            {
                if (caretPos_ < draft_.size())
                    ++caretPos_;
                return true;
            }
            if (key.key == SDLK_HOME)
            {
                caretPos_ = 0;
                return true;
            }
            if (key.key == SDLK_END)
            {
                caretPos_ = draft_.size();
                return true;
            }
            return true;
        }

        return false;
    }

    void AIPanel::render(UIRenderer &ui, const PixelRect &ap, const UITheme &theme)
    {
        bounds_ = ap;
        if (ap.empty())
            return;

        if (copiedBlockIdx_ >= 0 && SDL_GetTicks() > copiedUntilMs_)
            copiedBlockIdx_ = -1;

        ui.pushClip(ap);
        ui.fillSurface(ap, theme.ai.bg);
        ui.drawHairlineV(ap.x, ap.y, ap.h, theme.surfaces.borderSubtle);

        // Header
        const int hdrH = theme.metrics.panelHeaderHeight;
        const int pad = theme.metrics.panelPadding;
        const int smallH = ui.lineHeight(UIFontRole::UISmall);
        const int regH = ui.lineHeight(UIFontRole::UIRegular);
        ui.drawText(ap.x + pad, ap.y + (hdrH - smallH) / 2, "AI ASSISTANT", UIFontRole::UISmall, theme.text.secondary);

        clearBtnRect_ = {ap.x + ap.w - 48, ap.y + (hdrH - 20) / 2, 38, 20};
        bool clearHov = clearBtnRect_.contains(hoverX_, hoverY_);
        if (clearHov)
            ui.fillRoundedRect(clearBtnRect_, 4.0f, theme.controls.itemHover);
        int cw = ui.measureText("New", UIFontRole::UISmall).first;
        ui.drawText(clearBtnRect_.x + (clearBtnRect_.w - cw) / 2, clearBtnRect_.y + (clearBtnRect_.h - smallH) / 2,
                    "New", UIFontRole::UISmall, clearHov ? theme.text.primary : theme.text.muted);
        ui.drawHairlineH(ap.x, ap.y + hdrH - 1, ap.w, theme.surfaces.borderSubtle);

        // Bottom composer layout
        const int compH = computeComposerHeight(ui, ap.w - pad * 2);
        composerRect_ = {ap.x + pad, ap.y + ap.h - compH - pad, std::max(60, ap.w - pad * 2), compH};
        sendBtnRect_ = {composerRect_.x + composerRect_.w - 32, composerRect_.y + composerRect_.h - 32, 24, 24};

        // Feed area
        feedRect_ = {ap.x, ap.y + hdrH, ap.w, std::max(0, composerRect_.y - (ap.y + hdrH) - 8)};
        copyHits_.clear();

        if (!feedRect_.empty())
        {
            const int msgPadX = pad;
            const int textW = std::max(40, feedRect_.w - msgPadX * 2 - 34);
            const int userMaxW = std::max(60, feedRect_.w - msgPadX * 2 - 24);

            // First pass: measure total content height
            int totalH = pad;
            for (const auto &m : messages_)
            {
                if (m.isUser)
                {
                    int h = MarkdownView::measureHeight(ui, m.text, userMaxW - 20);
                    totalH += std::max(regH, h) + 16 + 10;
                }
                else
                {
                    int h = MarkdownView::measureHeight(ui, m.text, textW);
                    totalH += std::max(24, h) + 14;
                }
            }
            totalH += 8;

            maxScrollY_ = std::max(0, totalH - feedRect_.h);
            if (stickToBottom_)
                scrollY_ = maxScrollY_;
            scrollY_ = std::clamp(scrollY_, 0, maxScrollY_);

            ui.pushClip(feedRect_);
            int y = feedRect_.y + pad - scrollY_;
            for (const auto &m : messages_)
            {
                if (m.isUser)
                {
                    int h = std::max(regH, MarkdownView::measureHeight(ui, m.text, userMaxW - 20));
                    int bH = h + 14;
                    // Measure single-line compact bubble width when short
                    int singleW = ui.measureText(m.text, UIFontRole::UIRegular).first + 22;
                    int bW = (m.text.find('\n') == std::string::npos && singleW < userMaxW)
                                 ? std::max(48, singleW)
                                 : userMaxW;
                    PixelRect bubble{feedRect_.x + feedRect_.w - msgPadX - bW - 4, y, bW, bH};
                    if (bubble.y + bubble.h >= feedRect_.y && bubble.y <= feedRect_.y + feedRect_.h)
                    {
                        ui.fillRoundedRect(bubble, 8.0f, theme.ai.userBubbleBg);
                        ui.strokeRoundedRect(bubble, 8.0f, theme.ai.userBubbleBorder, 1.0f);
                        PixelRect inner{bubble.x + 10, bubble.y + 7, bubble.w - 20, bubble.h - 14};
                        std::vector<MarkdownCopyHit> dummy;
                        MarkdownView::render(ui, inner, 0, m.text, theme, dummy, -1, -1, -1, theme.ai.userText);
                    }
                    y += bH + 10;
                }
                else
                {
                    const float avCx = static_cast<float>(feedRect_.x + msgPadX + 11);
                    const float avCy = static_cast<float>(y + 11);
                    if (y + 24 >= feedRect_.y && y <= feedRect_.y + feedRect_.h)
                    {
                        ui.fillCircle(avCx, avCy, 11.0f, theme.controls.itemHover);
                        ui.strokeRoundedRect({static_cast<int>(avCx) - 11, static_cast<int>(avCy) - 11, 22, 22},
                                             11.0f, theme.surfaces.borderStrong, 1.0f);
                        ui.drawLineThick(avCx, avCy - 5.5f, avCx + 3.8f, avCy, 1.15f, theme.text.accent);
                        ui.drawLineThick(avCx + 3.8f, avCy, avCx, avCy + 5.5f, 1.15f, theme.text.accent);
                        ui.drawLineThick(avCx, avCy + 5.5f, avCx - 3.8f, avCy, 1.15f, theme.text.accent);
                        ui.drawLineThick(avCx - 3.8f, avCy, avCx, avCy - 5.5f, 1.15f, theme.text.accent);
                    }
                    int mdH = MarkdownView::measureHeight(ui, m.text, textW);
                    PixelRect mdArea{feedRect_.x + msgPadX + 30, y, textW, std::max(24, mdH)};
                    if (mdArea.y + mdArea.h >= feedRect_.y && mdArea.y <= feedRect_.y + feedRect_.h)
                    {
                        MarkdownView::render(ui, mdArea, 0, m.text, theme, copyHits_,
                                             hoverX_, hoverY_, copiedBlockIdx_, theme.ai.assistantText);
                    }
                    y += std::max(24, mdH) + 14;
                }
            }

            if (maxScrollY_ > 0)
            {
                vScrollRect_ = {feedRect_.x + feedRect_.w - 8, feedRect_.y + 2, 8, std::max(0, feedRect_.h - 4)};
                float visRatio = static_cast<float>(feedRect_.h) / static_cast<float>(totalH);
                float scrRatio = static_cast<float>(scrollY_) / static_cast<float>(maxScrollY_);
                ui.drawScrollbar(vScrollRect_, visRatio, scrRatio, theme, scrollbarHovered_ || draggingScrollbar_);
            }
            else
            {
                vScrollRect_ = {};
            }
            ui.popClip();
        }

        // Bottom composer dock
        Color borderCol = composerFocused_ ? theme.ai.composerFocusBorder : theme.ai.composerBorder;
        ui.fillRoundedRect(composerRect_, static_cast<float>(theme.metrics.inputRadius), theme.ai.composerBg);
        ui.strokeRoundedRect(composerRect_, static_cast<float>(theme.metrics.inputRadius), borderCol, 1.0f);

        const int compTextX = composerRect_.x + 12;
        const int compTextY = composerRect_.y + 10;
        const int compTextW = std::max(30, composerRect_.w - 48);

        if (draft_.empty())
        {
            ui.drawText(compTextX, compTextY, "Type a prompt...", UIFontRole::UIRegular,
                        theme.ai.placeholderText, compTextW);
            if (composerFocused_ && ((SDL_GetTicks() - caretResetMs_) / 530) % 2 == 0)
                ui.fillRect({compTextX, compTextY + 1, 2, std::max(8, regH - 2)}, theme.editor.cursor);
        }
        else
        {
            std::vector<size_t> lineStarts;
            auto lines = wrapComposerLines(ui, compTextW, &lineStarts);
            int maxVis = std::max(1, (composerRect_.h - 20) / (regH + 3));
            int startLine = std::max(0, static_cast<int>(lines.size()) - maxVis);
            for (int li = startLine; li < static_cast<int>(lines.size()); ++li)
            {
                int ly = compTextY + (li - startLine) * (regH + 3);
                ui.drawText(compTextX, ly, lines[li], UIFontRole::UIRegular, theme.text.primary, compTextW);

                if (composerFocused_ && ((SDL_GetTicks() - caretResetMs_) / 530) % 2 == 0)
                {
                    size_t ls = lineStarts[li];
                    size_t le = ls + lines[li].size();
                    bool onThisLine = (caretPos_ >= ls && (caretPos_ < le || (caretPos_ == le && li + 1 == static_cast<int>(lines.size()))));
                    if (onThisLine)
                    {
                        std::string sub = lines[li].substr(0, std::min(lines[li].size(), caretPos_ - ls));
                        int cx = compTextX + ui.measureText(sub, UIFontRole::UIRegular).first;
                        ui.fillRect({cx, ly + 1, 2, std::max(8, regH - 2)}, theme.editor.cursor);
                    }
                }
            }
        }

        // Send button
        bool sendHov = sendBtnRect_.contains(hoverX_, hoverY_);
        if (sendHov)
        {
            Color hovTop = Color::lerp(theme.surfaces.activityBarBg, theme.text.accent, 0.18f).withAlpha(215);
            Color hovBot = Color::lerp(theme.surfaces.activityBarBg, theme.text.accent, 0.07f).withAlpha(190);
            ui.fillRoundedRectGradient(sendBtnRect_, 7.0f, hovTop, hovBot);
            ui.strokeRoundedRect(sendBtnRect_, 7.0f, theme.text.accent.withAlpha(120), 1.0f);
        }
        else
        {
            ui.fillRoundedRect(sendBtnRect_, 7.0f, theme.ai.sendButtonBg);
            ui.strokeRoundedRect(sendBtnRect_, 7.0f, theme.surfaces.borderSubtle, 1.0f);
        }
        const float sx = static_cast<float>(sendBtnRect_.x + sendBtnRect_.w * 0.5f);
        const float sy = static_cast<float>(sendBtnRect_.y + sendBtnRect_.h * 0.5f);
        ui.fillTriangle({sx - 5.0f, sy - 4.5f}, {sx + 5.5f, sy}, {sx - 2.0f, sy}, theme.ai.sendIcon);
        ui.fillTriangle({sx - 5.0f, sy + 4.5f}, {sx + 5.5f, sy}, {sx - 2.0f, sy}, theme.ai.sendIcon);

        ui.popClip();
    }
} // namespace xterm
