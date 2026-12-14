#pragma once

// =============================================================================
// terminal_manager.hpp — Multi-Session Terminal Manager & Recursive Split Tree
// =============================================================================

#include <algorithm>
#include <memory>
#include <string>
#include <utility>
#include <vector>
#include "../renderer/ui_renderer.hpp"
#include "../theme/theme.hpp"
#include "panel.hpp"
#include "terminal_view.hpp"
#include "terminal_wake.hpp"
#include "terminal_theme.hpp"
#include "../settings/terminal_settings.hpp"

namespace xterm
{

    enum class TermDropZone
    {
        None,
        Left,
        Right,
        Top,
        Bottom,
        Center
    };

    struct TermSplitNode
    {
        enum class SplitDir
        {
            None,
            Vertical,   // left | right
            Horizontal  // top / bottom
        };

        bool isLeaf = true;
        int sessionId = -1;
        SplitDir dir = SplitDir::None;
        float ratio = 0.5f;
        std::unique_ptr<TermSplitNode> first;
        std::unique_ptr<TermSplitNode> second;
        Rect cellRect{};
        PixelRect pxRect{};
    };

    struct TermTab
    {
        int id = 0;
        int groupId = 0;
        std::string baseName = "terminal";
        std::string customName;
        std::unique_ptr<TerminalView> term;
    };

    struct TerminalGroup
    {
        int groupId = 0;
        std::unique_ptr<TermSplitNode> root;
    };

    struct TermSidebarRow
    {
        int sessionId = -1;
        int groupId = -1;
        bool isGrouped = false;
        bool isFirstInGroup = false;
        bool isLastInGroup = false;
        bool isActive = false;
        std::string label;
    };

    class TerminalManager
    {
    public:
        void ensureDefault(int rows, int cols, bool startPty = true)
        {
            if (sessions_.empty())
                createSession(std::max(2, rows), std::max(4, cols), startPty);
        }

        int sessionCount() const { return static_cast<int>(sessions_.size()); }
        int activeSessionId() const { return activeSessionId_; }
        int activeGroupId() const { return activeGroupId_; }

        TermTab *findSession(int id)
        {
            for (auto &s : sessions_)
                if (s.id == id)
                    return &s;
            return nullptr;
        }

        const TermTab *findSession(int id) const
        {
            for (const auto &s : sessions_)
                if (s.id == id)
                    return &s;
            return nullptr;
        }

        TerminalView *terminalById(int id) const
        {
            const auto *s = findSession(id);
            return s ? s->term.get() : nullptr;
        }

        TerminalView *activeTerminal() const
        {
            return terminalById(activeSessionId_);
        }

        /// New tab in its own group. `cwd` empty = the workspace directory;
        /// `profileId` empty = the user's default profile (Settings).
        int createSession(int rows = 10, int cols = 60, bool startPty = true,
                          const std::string &cwd = "", const std::string &profileId = "")
        {
            int sid = nextSessionId_++;
            int gid = nextGroupId_++;
            TermTab s;
            s.id = sid;
            s.groupId = gid;
            s.term = makeTerminal(std::max(2, rows), std::max(4, cols), startPty, cwd, profileId);
            s.baseName = s.term->foregroundProcessName();

            auto leaf = std::make_unique<TermSplitNode>();
            leaf->isLeaf = true;
            leaf->sessionId = sid;

            TerminalGroup grp;
            grp.groupId = gid;
            grp.root = std::move(leaf);

            sessions_.push_back(std::move(s));
            groups_.push_back(std::move(grp));
            activeSessionId_ = sid;
            activeGroupId_ = gid;
            return sid;
        }

        int splitSession(int targetId, TermSplitNode::SplitDir dir, bool placeBefore = false, bool startPty = true)
        {
            if (dir == TermSplitNode::SplitDir::None)
                return -1;
            TermTab *target = findSession(targetId);
            if (!target)
                return createSession(10, 60, startPty);

            int targetGroupId = target->groupId;
            TerminalGroup *grp = findGroup(targetGroupId);
            if (!grp || !grp->root)
                return -1;

            int rows = target->term ? std::max(2, target->term->rows()) : 10;
            int cols = target->term ? std::max(4, target->term->cols()) : 60;
            if (dir == TermSplitNode::SplitDir::Vertical)
                cols = std::max(4, cols / 2);
            else
                rows = std::max(2, rows / 2);

            int sid = nextSessionId_++;
            TermTab s;
            s.id = sid;
            s.groupId = targetGroupId;
            s.term = makeTerminal(rows, cols, startPty, "", target->term ? target->term->session().profile().id : "");
            s.baseName = s.term->foregroundProcessName();
            sessions_.push_back(std::move(s));

            splitLeafNode(grp->root, targetId, sid, dir, placeBefore);
            activeSessionId_ = sid;
            activeGroupId_ = targetGroupId;
            return sid;
        }

        bool focusSession(int sessionId)
        {
            const TermTab *s = findSession(sessionId);
            if (!s)
                return false;
            activeSessionId_ = s->id;
            activeGroupId_ = s->groupId;
            return true;
        }

        bool dockSession(int dragSessionId, int targetSessionId, TermDropZone zone)
        {
            if (dragSessionId == targetSessionId || zone == TermDropZone::None)
                return false;
            TermTab *dragS = findSession(dragSessionId);
            TermTab *targetS = findSession(targetSessionId);
            if (!dragS || !targetS)
                return false;

            if (zone == TermDropZone::Center)
            {
                // Swap session IDs between their leaves
                int dragG = dragS->groupId;
                int targG = targetS->groupId;
                TerminalGroup *g1 = findGroup(dragG);
                TerminalGroup *g2 = findGroup(targG);
                if (!g1 || !g2)
                    return false;
                TermSplitNode *l1 = findLeaf(g1->root.get(), dragSessionId);
                TermSplitNode *l2 = findLeaf(g2->root.get(), targetSessionId);
                if (!l1 || !l2)
                    return false;
                l1->sessionId = targetSessionId;
                l2->sessionId = dragSessionId;
                dragS->groupId = targG;
                targetS->groupId = dragG;
                activeSessionId_ = dragSessionId;
                activeGroupId_ = targG;
                return true;
            }

            // Detach dragSessionId from its current group
            int oldGroupId = dragS->groupId;
            if (TerminalGroup *oldGrp = findGroup(oldGroupId))
            {
                removeLeaf(oldGrp->root, dragSessionId);
                if (!oldGrp->root)
                    eraseGroup(oldGroupId);
            }

            int newGroupId = targetS->groupId;
            TerminalGroup *newGrp = findGroup(newGroupId);
            if (!newGrp || !newGrp->root)
                return false;

            TermSplitNode::SplitDir dir = (zone == TermDropZone::Left || zone == TermDropZone::Right)
                                              ? TermSplitNode::SplitDir::Vertical
                                              : TermSplitNode::SplitDir::Horizontal;
            bool placeBefore = (zone == TermDropZone::Left || zone == TermDropZone::Top);
            splitLeafNode(newGrp->root, targetSessionId, dragSessionId, dir, placeBefore);
            dragS->groupId = newGroupId;
            activeSessionId_ = dragSessionId;
            activeGroupId_ = newGroupId;
            return true;
        }

        bool undockSession(int sessionId)
        {
            TermTab *s = findSession(sessionId);
            if (!s)
                return false;
            TerminalGroup *oldGrp = findGroup(s->groupId);
            if (!oldGrp || !oldGrp->root || oldGrp->root->isLeaf)
                return false; // already standalone

            removeLeaf(oldGrp->root, sessionId);
            if (!oldGrp->root)
                eraseGroup(s->groupId);

            int newGid = nextGroupId_++;
            auto leaf = std::make_unique<TermSplitNode>();
            leaf->isLeaf = true;
            leaf->sessionId = sessionId;

            TerminalGroup grp;
            grp.groupId = newGid;
            grp.root = std::move(leaf);
            groups_.push_back(std::move(grp));

            s->groupId = newGid;
            activeSessionId_ = sessionId;
            activeGroupId_ = newGid;
            return true;
        }

        void renameSession(int sessionId, const std::string &name)
        {
            if (TermTab *s = findSession(sessionId))
                s->customName = name;
        }

        std::string sessionName(int sessionId) const
        {
            const TermTab *s = findSession(sessionId);
            if (!s)
                return "xell";
            if (!s->customName.empty())
                return s->customName;
            if (s->term && s->term->isRunning())
                return s->term->foregroundProcessName();
            return s->baseName.empty() ? std::string("terminal") : s->baseName;
        }

        TermSplitNode *hitTestDivider(int localPxX, int localPxY, TermSplitNode::SplitDir &outDir)
        {
            outDir = TermSplitNode::SplitDir::None;
            TerminalGroup *grp = findGroup(activeGroupId_);
            if (!grp || !grp->root)
                return nullptr;
            return hitTestDividerNode(grp->root.get(), localPxX, localPxY, outDir);
        }

        bool resizeDivider(TermSplitNode *node, int localPxX, int localPxY)
        {
            if (!node || node->isLeaf || node->pxRect.empty())
                return false;
            if (node->dir == TermSplitNode::SplitDir::Vertical)
            {
                float r = static_cast<float>(localPxX - node->pxRect.x) / static_cast<float>(std::max(1, node->pxRect.w));
                node->ratio = std::clamp(r, 0.15f, 0.85f);
                return true;
            }
            if (node->dir == TermSplitNode::SplitDir::Horizontal)
            {
                float r = static_cast<float>(localPxY - node->pxRect.y) / static_cast<float>(std::max(1, node->pxRect.h));
                node->ratio = std::clamp(r, 0.15f, 0.85f);
                return true;
            }
            return false;
        }

        bool killSession(int sessionId)
        {
            auto it = std::find_if(sessions_.begin(), sessions_.end(),
                                   [sessionId](const TermTab &s) { return s.id == sessionId; });
            if (it == sessions_.end())
                return false;

            int gid = it->groupId;
            if (it->term)
                it->term->stop();
            sessions_.erase(it);

            if (TerminalGroup *grp = findGroup(gid))
            {
                removeLeaf(grp->root, sessionId);
                if (!grp->root)
                    eraseGroup(gid);
            }

            if (sessions_.empty())
            {
                activeSessionId_ = -1;
                activeGroupId_ = -1;
                return true;
            }

            if (activeSessionId_ == sessionId || !findSession(activeSessionId_))
            {
                // Prefer another session in the same group if still alive
                int fallbackId = -1;
                for (const auto &s : sessions_)
                {
                    if (s.groupId == gid)
                    {
                        fallbackId = s.id;
                        break;
                    }
                }
                if (fallbackId < 0)
                    fallbackId = sessions_.back().id;
                focusSession(fallbackId);
            }
            return true;
        }

        void killAll()
        {
            for (auto &s : sessions_)
            {
                if (s.term)
                    s.term->stop();
            }
            sessions_.clear();
            groups_.clear();
            activeSessionId_ = -1;
            activeGroupId_ = -1;
        }

        /// Directory new terminals start in (the IDE's project root). Running
        /// terminals are left alone: the terminal never types commands into
        /// a program on its own.
        void setDefaultCwd(const std::string &dir) { defaultCwd_ = dir; }
        const std::string &defaultCwd() const { return defaultCwd_; }

        void applyTheme(const UITheme &theme)
        {
            TerminalViewColors c = terminalColorsFromTheme(theme);
            for (auto &s : sessions_)
                if (s.term)
                    s.term->setColors(c);
        }

        /// Drain engine events (titles, exit, clipboard) of every tab.
        bool processEvents()
        {
            bool changed = false;
            for (auto &s : sessions_)
            {
                if (s.term && s.term->processEvents())
                    changed = true;
                if (s.term && s.term->needsRedraw())
                    changed = true;
            }
            return changed;
        }

        void layout(const Rect &viewportCells, const PixelRect &viewportPx, int cellW = 0, int cellH = 0)
        {
            TerminalGroup *grp = findGroup(activeGroupId_);
            if (!grp || !grp->root)
                return;
            layoutNode(grp->root.get(), viewportCells, viewportPx, cellW, cellH);
        }

        void renderCells(std::vector<std::vector<Cell>> &cells, Color defaultBg) const
        {
            const TerminalGroup *grp = findGroup(activeGroupId_);
            if (!grp || !grp->root)
                return;
            renderNodeCells(grp->root.get(), cells, defaultBg);
        }

        void renderPixelDividers(UIRenderer &ui, const PixelRect &origin, const UITheme &theme) const
        {
            const TerminalGroup *grp = findGroup(activeGroupId_);
            if (!grp || !grp->root)
                return;
            renderNodeDividers(grp->root.get(), ui, origin, theme);
        }

        int hitTestSessionPx(int localPxX, int localPxY) const
        {
            const TerminalGroup *grp = findGroup(activeGroupId_);
            if (!grp || !grp->root)
                return -1;
            return hitTestNodePx(grp->root.get(), localPxX, localPxY);
        }

        std::pair<int, TermDropZone> hitTestDropZone(int localPxX, int localPxY, PixelRect &previewOut) const
        {
            previewOut = {};
            const TerminalGroup *grp = findGroup(activeGroupId_);
            if (!grp || !grp->root)
                return {-1, TermDropZone::None};

            const TermSplitNode *leaf = findLeafAtPx(grp->root.get(), localPxX, localPxY);
            if (!leaf || leaf->pxRect.empty())
                return {-1, TermDropZone::None};

            const PixelRect &r = leaf->pxRect;
            float rx = static_cast<float>(localPxX - r.x) / static_cast<float>(std::max(1, r.w));
            float ry = static_cast<float>(localPxY - r.y) / static_cast<float>(std::max(1, r.h));

            TermDropZone zone = TermDropZone::Center;
            if (rx < 0.28f)
                zone = TermDropZone::Left;
            else if (rx > 0.72f)
                zone = TermDropZone::Right;
            else if (ry < 0.28f)
                zone = TermDropZone::Top;
            else if (ry > 0.72f)
                zone = TermDropZone::Bottom;

            switch (zone)
            {
            case TermDropZone::Left:
                previewOut = {r.x, r.y, std::max(12, r.w / 2), r.h};
                break;
            case TermDropZone::Right:
                previewOut = {r.x + r.w / 2, r.y, std::max(12, r.w - r.w / 2), r.h};
                break;
            case TermDropZone::Top:
                previewOut = {r.x, r.y, r.w, std::max(12, r.h / 2)};
                break;
            case TermDropZone::Bottom:
                previewOut = {r.x, r.y + r.h / 2, r.w, std::max(12, r.h - r.h / 2)};
                break;
            case TermDropZone::Center:
            default:
                previewOut = r;
                break;
            }
            return {leaf->sessionId, zone};
        }

        std::vector<TermSidebarRow> sidebarRows() const
        {
            std::vector<TermSidebarRow> rows;
            for (const auto &grp : groups_)
            {
                std::vector<int> ids;
                collectLeafIds(grp.root.get(), ids);
                bool grouped = ids.size() > 1;
                for (size_t i = 0; i < ids.size(); ++i)
                {
                    int sid = ids[i];
                    std::string label = sessionName(sid);
                    rows.push_back({sid,
                                    grp.groupId,
                                    grouped,
                                    i == 0,
                                    i + 1 == ids.size(),
                                    sid == activeSessionId_,
                                    std::move(label)});
                }
            }
            return rows;
        }

        Rect activeCellRect() const
        {
            const TerminalGroup *grp = findGroup(activeGroupId_);
            if (!grp || !grp->root)
                return {};
            const TermSplitNode *leaf = findLeafConst(grp->root.get(), activeSessionId_);
            return leaf ? leaf->cellRect : Rect{};
        }

        PixelRect activePxRect() const
        {
            const TerminalGroup *grp = findGroup(activeGroupId_);
            if (!grp || !grp->root)
                return {};
            const TermSplitNode *leaf = findLeafConst(grp->root.get(), activeSessionId_);
            return leaf ? leaf->pxRect : PixelRect{};
        }

    private:
        std::unique_ptr<TerminalView> makeTerminal(int rows, int cols, bool startPty,
                                                   const std::string &cwd, const std::string &profileId) const
        {
            auto t = std::make_unique<TerminalView>(rows, cols);
            t->setWakeCallback([] { pushTerminalWake(); });
            if (const auto *theme = &ThemeRegistry::instance().active())
                t->setColors(terminalColorsFromTheme(*theme));
            if (startPty)
            {
                auto &ts = TerminalSettings::instance();
                term::Profile p = profileId.empty() ? ts.defaultProfile() : ts.profileById(profileId);
                p.spawn.cwd = cwd.empty() ? defaultCwd_ : cwd;
                t->start(p);
            }
            return t;
        }

        std::string defaultCwd_;
        std::vector<TermTab> sessions_;
        std::vector<TerminalGroup> groups_;
        int activeSessionId_ = -1;
        int activeGroupId_ = -1;
        int nextSessionId_ = 1;
        int nextGroupId_ = 1;

        TerminalGroup *findGroup(int gid)
        {
            for (auto &g : groups_)
                if (g.groupId == gid)
                    return &g;
            return nullptr;
        }

        const TerminalGroup *findGroup(int gid) const
        {
            for (const auto &g : groups_)
                if (g.groupId == gid)
                    return &g;
            return nullptr;
        }

        void eraseGroup(int gid)
        {
            groups_.erase(std::remove_if(groups_.begin(), groups_.end(),
                                         [gid](const TerminalGroup &g) { return g.groupId == gid; }),
                          groups_.end());
        }

        static TermSplitNode *findLeaf(TermSplitNode *node, int sid)
        {
            if (!node)
                return nullptr;
            if (node->isLeaf)
                return (node->sessionId == sid) ? node : nullptr;
            if (auto *l = findLeaf(node->first.get(), sid))
                return l;
            return findLeaf(node->second.get(), sid);
        }

        static const TermSplitNode *findLeafConst(const TermSplitNode *node, int sid)
        {
            if (!node)
                return nullptr;
            if (node->isLeaf)
                return (node->sessionId == sid) ? node : nullptr;
            if (const auto *l = findLeafConst(node->first.get(), sid))
                return l;
            return findLeafConst(node->second.get(), sid);
        }

        static bool splitLeafNode(std::unique_ptr<TermSplitNode> &node, int targetSid, int newSid,
                                  TermSplitNode::SplitDir dir, bool placeBefore)
        {
            if (!node)
                return false;
            if (node->isLeaf)
            {
                if (node->sessionId != targetSid)
                    return false;
                auto existingLeaf = std::make_unique<TermSplitNode>();
                existingLeaf->isLeaf = true;
                existingLeaf->sessionId = targetSid;

                auto newLeaf = std::make_unique<TermSplitNode>();
                newLeaf->isLeaf = true;
                newLeaf->sessionId = newSid;

                auto parent = std::make_unique<TermSplitNode>();
                parent->isLeaf = false;
                parent->dir = dir;
                parent->ratio = 0.5f;
                if (placeBefore)
                {
                    parent->first = std::move(newLeaf);
                    parent->second = std::move(existingLeaf);
                }
                else
                {
                    parent->first = std::move(existingLeaf);
                    parent->second = std::move(newLeaf);
                }
                node = std::move(parent);
                return true;
            }
            return splitLeafNode(node->first, targetSid, newSid, dir, placeBefore) ||
                   splitLeafNode(node->second, targetSid, newSid, dir, placeBefore);
        }

        static bool removeLeaf(std::unique_ptr<TermSplitNode> &node, int targetSid)
        {
            if (!node)
                return false;
            if (node->isLeaf)
            {
                if (node->sessionId == targetSid)
                {
                    node.reset();
                    return true;
                }
                return false;
            }

            if (removeLeaf(node->first, targetSid))
            {
                if (!node->first)
                    node = std::move(node->second);
                return true;
            }
            if (removeLeaf(node->second, targetSid))
            {
                if (!node->second)
                    node = std::move(node->first);
                return true;
            }
            return false;
        }

        static void collectLeafIds(const TermSplitNode *node, std::vector<int> &out)
        {
            if (!node)
                return;
            if (node->isLeaf)
            {
                if (node->sessionId >= 0)
                    out.push_back(node->sessionId);
                return;
            }
            collectLeafIds(node->first.get(), out);
            collectLeafIds(node->second.get(), out);
        }

        void layoutNode(TermSplitNode *node, const Rect &cr, const PixelRect &pr, int cellW, int cellH)
        {
            if (!node)
                return;
            node->cellRect = cr;
            node->pxRect = pr;
            if (node->isLeaf)
            {
                if (auto *t = terminalById(node->sessionId))
                {
                    int rows = std::max(2, cr.h);
                    int cols = std::max(4, cr.w);
                    if (rows != t->rows() || cols != t->cols())
                        t->resize(rows, cols);
                }
                return;
            }

            if (node->dir == TermSplitNode::SplitDir::Vertical)
            {
                int w1 = std::max(4, static_cast<int>(cr.w * node->ratio));
                int w2 = std::max(4, cr.w - w1);
                int pxW1 = (cellW > 0)
                               ? std::clamp(w1 * cellW, 20, std::max(20, pr.w - 20))
                               : std::max(20, static_cast<int>(pr.w * node->ratio));
                int pxW2 = std::max(20, pr.w - pxW1);
                layoutNode(node->first.get(), {cr.x, cr.y, w1, cr.h}, {pr.x, pr.y, pxW1, pr.h}, cellW, cellH);
                layoutNode(node->second.get(), {cr.x + w1, cr.y, w2, cr.h}, {pr.x + pxW1, pr.y, pxW2, pr.h}, cellW, cellH);
            }
            else
            {
                int h1 = std::max(2, static_cast<int>(cr.h * node->ratio));
                int h2 = std::max(2, cr.h - h1);
                int pxH1 = (cellH > 0)
                               ? std::clamp(h1 * cellH, 16, std::max(16, pr.h - 16))
                               : std::max(16, static_cast<int>(pr.h * node->ratio));
                int pxH2 = std::max(16, pr.h - pxH1);
                layoutNode(node->first.get(), {cr.x, cr.y, cr.w, h1}, {pr.x, pr.y, pr.w, pxH1}, cellW, cellH);
                layoutNode(node->second.get(), {cr.x, cr.y + h1, cr.w, h2}, {pr.x, pr.y + pxH1, pr.w, pxH2}, cellW, cellH);
            }
        }

        void renderNodeCells(const TermSplitNode *node, std::vector<std::vector<Cell>> &cells, Color defaultBg) const
        {
            if (!node)
                return;
            if (node->isLeaf)
            {
                if (auto *t = terminalById(node->sessionId))
                    t->renderInto(cells, node->cellRect.y, defaultBg, node->cellRect.x);
                return;
            }
            renderNodeCells(node->first.get(), cells, defaultBg);
            renderNodeCells(node->second.get(), cells, defaultBg);
        }

        void renderNodeDividers(const TermSplitNode *node, UIRenderer &ui,
                                const PixelRect &origin, const UITheme &theme) const
        {
            if (!node)
                return;
            if (node->isLeaf)
            {
                // Subtle top accent hairline on active split leaf when grouped
                const TerminalGroup *grp = findGroup(activeGroupId_);
                if (grp && grp->root && !grp->root->isLeaf && node->sessionId == activeSessionId_)
                {
                    ui.fillRect({origin.x + node->pxRect.x, origin.y + node->pxRect.y,
                                 node->pxRect.w, 2},
                                theme.text.accent.withAlpha(180));
                }
                return;
            }
            if (node->dir == TermSplitNode::SplitDir::Vertical && node->first)
            {
                int divX = origin.x + node->first->pxRect.x + node->first->pxRect.w;
                ui.drawHairlineV(divX, origin.y + node->pxRect.y, node->pxRect.h, theme.surfaces.borderSubtle);
            }
            else if (node->dir == TermSplitNode::SplitDir::Horizontal && node->first)
            {
                int divY = origin.y + node->first->pxRect.y + node->first->pxRect.h;
                ui.drawHairlineH(origin.x + node->pxRect.x, divY, node->pxRect.w, theme.surfaces.borderSubtle);
            }
            renderNodeDividers(node->first.get(), ui, origin, theme);
            renderNodeDividers(node->second.get(), ui, origin, theme);
        }

        static int hitTestNodePx(const TermSplitNode *node, int px, int py)
        {
            if (!node)
                return -1;
            if (node->isLeaf)
                return node->pxRect.contains(px, py) ? node->sessionId : -1;
            int r = hitTestNodePx(node->first.get(), px, py);
            if (r >= 0)
                return r;
            return hitTestNodePx(node->second.get(), px, py);
        }

        static TermSplitNode *hitTestDividerNode(TermSplitNode *node, int px, int py, TermSplitNode::SplitDir &outDir)
        {
            if (!node || node->isLeaf)
                return nullptr;
            if (node->dir == TermSplitNode::SplitDir::Vertical && node->first)
            {
                int divX = node->first->pxRect.x + node->first->pxRect.w;
                if (std::abs(px - divX) <= 4 && py >= node->pxRect.y && py < node->pxRect.y + node->pxRect.h)
                {
                    outDir = TermSplitNode::SplitDir::Vertical;
                    return node;
                }
            }
            else if (node->dir == TermSplitNode::SplitDir::Horizontal && node->first)
            {
                int divY = node->first->pxRect.y + node->first->pxRect.h;
                if (std::abs(py - divY) <= 4 && px >= node->pxRect.x && px < node->pxRect.x + node->pxRect.w)
                {
                    outDir = TermSplitNode::SplitDir::Horizontal;
                    return node;
                }
            }
            if (auto *hit = hitTestDividerNode(node->first.get(), px, py, outDir))
                return hit;
            return hitTestDividerNode(node->second.get(), px, py, outDir);
        }

        static const TermSplitNode *findLeafAtPx(const TermSplitNode *node, int px, int py)
        {
            if (!node)
                return nullptr;
            if (node->isLeaf)
                return node->pxRect.contains(px, py) ? node : nullptr;
            if (const auto *l = findLeafAtPx(node->first.get(), px, py))
                return l;
            return findLeafAtPx(node->second.get(), px, py);
        }
    };

} // namespace xterm
