// =============================================================================
// test_editor.cpp — Compile-and-smoke test for the Xell IDE components
// =============================================================================
// Tests: TextBuffer, EditorView, EditorInput, EditorWidget, FileTree, Layout
// Run: cd xell-terminal && g++ -std=c++17 -Isrc -I../src test_ide.cpp ../src/lexer/lexer.cpp -o /tmp/test_ide && /tmp/test_ide
// =============================================================================

#include <cassert>
#include <iostream>
#include <fstream>
#include <thread>

// Pull in all components
#include "src/terminal/screen_buffer.hpp"
#include "src/editor/text_buffer.hpp"
#include "src/editor/editor_view.hpp"
#include "src/editor/editor_input.hpp"
#include "src/editor/editor_widget.hpp"
#include "src/ui/panel.hpp"
#include "src/ui/file_tree.hpp"
#include "src/ui/layout_manager.hpp"
#include "src/ui/autocomplete.hpp"
#include "src/ui/diagnostics.hpp"
#include "src/ui/find_replace.hpp"
#include "src/ui/repl_panel.hpp"
#include "src/ui/git_panel.hpp"
#include "src/ui/visual_effects.hpp"
#include "src/ui/config_manager.hpp"

using namespace xterm;

void testTextBuffer()
{
    std::cout << "  TextBuffer..." << std::flush;

    TextBuffer buf;

    // Initial state: one empty line
    assert(buf.lineCount() == 1);
    assert(buf.getLine(0) == "");

    // Insert characters
    BufferPos pos = {0, 0};
    buf.insertChar(pos, 'h');
    buf.insertChar({0, 1}, 'i');
    assert(buf.getLine(0) == "hi");

    // Insert text
    buf.insertText({0, 2}, " world");
    assert(buf.getLine(0) == "hi world");

    // Insert newline
    buf.insertNewline({0, 2});
    assert(buf.lineCount() == 2);
    assert(buf.getLine(0) == "hi");
    assert(buf.getLine(1) == " world");

    // Delete char
    buf.deleteCharBefore({1, 0}); // merge lines
    assert(buf.lineCount() == 1);
    assert(buf.getLine(0) == "hi world");

    // Undo
    assert(buf.canUndo());
    buf.undo();
    assert(buf.lineCount() == 2);

    // Redo
    assert(buf.canRedo());
    buf.redo();
    assert(buf.lineCount() == 1);

    // File save/load
    buf.insertText({0, 8}, "\nsecond line\nthird");
    std::string tmpFile = "/tmp/test_xell_editor.txt";
    assert(buf.saveToFile(tmpFile));

    TextBuffer buf2;
    assert(buf2.loadFromFile(tmpFile));
    assert(buf2.lineCount() == 3);
    assert(buf2.getLine(2) == "third");

    std::remove(tmpFile.c_str());

    std::cout << " OK" << std::endl;
}

void testEditorView()
{
    std::cout << "  EditorView..." << std::flush;

    TextBuffer buf;
    buf.insertText({0, 0}, "let x = 42\nlet y = 'hello'\nfn add(a, b):\n    ret a + b");

    ThemeData theme = loadDefaultTheme();
    EditorView view(buf, theme);
    view.setRect({0, 0, 80, 24});

    // Cursor starts at 0,0
    assert(view.cursor().row == 0);
    assert(view.cursor().col == 0);

    // Move cursor
    view.moveCursorDown();
    assert(view.cursor().row == 1);

    view.moveCursorEnd();
    assert(view.cursor().col == (int)buf.getLine(1).size());

    view.moveCursorHome();
    // Smart home goes to first non-whitespace (which is col 0 for this line)
    assert(view.cursor().col == 0);

    // Render produces output
    auto out = view.render();
    assert(!out.cells.empty());
    assert((int)out.cells.size() == 24);
    assert((int)out.cells[0].size() == 80);

    // Selection
    view.setCursor({0, 0});
    view.moveCursorRight(true); // select
    view.moveCursorRight(true);
    view.moveCursorRight(true);
    assert(view.selection().active);
    assert(view.getSelectedText() == "let");

    std::cout << " OK" << std::endl;
}

void testEditorViewEditing()
{
    std::cout << "  EditorView editing..." << std::flush;

    TextBuffer buf;
    ThemeData theme = loadDefaultTheme();
    EditorView view(buf, theme);
    view.setRect({0, 0, 80, 24});

    // Type some text
    view.insertChar('a');
    view.insertChar('b');
    view.insertChar('c');
    assert(buf.getLine(0) == "abc");
    assert(view.cursor().col == 3);

    // Backspace
    view.backspace();
    assert(buf.getLine(0) == "ab");

    // Newline with auto-indent
    buf.insertText({0, 0}, "");
    view.setCursor({0, 2});
    view.insertNewline();
    assert(buf.lineCount() == 2);

    // Undo
    view.undo();
    assert(buf.lineCount() == 1);

    std::cout << " OK" << std::endl;
}

void testEditorWidget()
{
    std::cout << "  EditorWidget..." << std::flush;

    ThemeData theme = loadDefaultTheme();
    EditorWidget widget(theme);

    // Starts with 0 tabs; newFile() creates one untitled tab
    assert(widget.tabCount() == 0);
    widget.newFile();
    assert(widget.tabCount() == 1);

    // Resize
    widget.resize(120, 40);

    // Render
    auto out = widget.render();
    assert((int)out.cells.size() == 40);
    assert((int)out.cells[0].size() == 120);

    // Status info
    auto info = widget.getStatusInfo();
    assert(info.filename == "Untitled");
    assert(info.cursorRow == 1);
    assert(info.cursorCol == 1);
    assert(info.language == "Xell");

    // Create a temp file, open it
    std::string tmpFile = "/tmp/test_xell_widget.xel";
    {
        std::ofstream f(tmpFile);
        f << "let greeting = 'Hello Xell!'\nprint(greeting)\n";
    }

    widget.openFile(tmpFile);
    assert(widget.tabCount() == 2);

    info = widget.getStatusInfo();
    assert(info.filename == "test_xell_widget.xel");
    assert(info.totalLines >= 2); // 2 lines of content (+ possible trailing empty)

    // Close tab
    widget.closeTab();
    assert(widget.tabCount() == 1);

    std::remove(tmpFile.c_str());

    std::cout << " OK" << std::endl;
}

void testFileTree()
{
    std::cout << "  FileTree..." << std::flush;

    ThemeData theme = loadDefaultTheme();
    FileTreePanel tree(theme);

    tree.setRoot("/home/DATA/CODE/code/Xell");
    tree.setRect({0, 0, 30, 20});

    auto grid = tree.render();
    assert((int)grid.size() == 20);
    assert((int)grid[0].size() == 30);

    std::cout << " OK" << std::endl;
}

void testLayoutManager()
{
    std::cout << "  LayoutManager..." << std::flush;

    ThemeData theme = loadDefaultTheme();
    LayoutManager layout(theme);

    layout.resize(120, 40);
    layout.setProjectRoot("/home/DATA/CODE/code/Xell");

    auto out = layout.render();
    assert((int)out.cells.size() == 40);
    assert((int)out.cells[0].size() == 120);

    // Toggle sidebar
    assert(layout.sidebarVisible());
    layout.toggleSidebar();
    assert(!layout.sidebarVisible());
    layout.toggleSidebar();
    assert(layout.sidebarVisible());

    // Toggle bottom panel & focus cycling
    assert(layout.bottomPanelVisible());
    layout.toggleBottomPanel();
    assert(!layout.bottomPanelVisible());
    layout.toggleBottomPanel();
    assert(layout.bottomPanelVisible());

    assert(layout.focus() == FocusRegion::Editor);
    layout.cycleFocus();
    assert(layout.focus() == FocusRegion::Dashboard);
    layout.cycleFocus();
    assert(layout.focus() == FocusRegion::BottomPanel);
    layout.cycleFocus();
    assert(layout.focus() == FocusRegion::Sidebar);

    std::cout << " OK" << std::endl;
}

void testAutocomplete()
{
    std::cout << "  Autocomplete..." << std::flush;

    CompletionDB db;
    if (!db.loadFromJSON("assets/language_data.json") &&
        !db.loadFromJSON("build/assets/language_data.json"))
    {
        db.addUserSymbol("fn", CompletionKind::Keyword, "keyword");
        db.addUserSymbol("print", CompletionKind::Builtin, "builtin");
        db.addUserSymbol("property", CompletionKind::Keyword, "keyword");
    }
    db.addUserSymbol("len", CompletionKind::Builtin, "builtin");

    // Test keyword matching
    auto results = db.match("fn");
    assert(!results.empty());
    assert(results[0].label == "fn");

    // Test builtin matching
    results = db.match("len");
    assert(!results.empty());
    bool foundLen = false;
    for (auto &r : results)
        if (r.label == "len")
            foundLen = true;
    assert(foundLen);

    // Test fuzzy matching
    results = db.match("pr");
    assert(!results.empty()); // should match "print", "property"

    // Test user symbols
    std::vector<std::string> code = {"fn greet(name):", "    print(name)", ";",
                                     "let x = 42", "class Animal:"};
    db.scanBuffer(code);
    results = db.match("gre");
    bool foundGreet = false;
    for (auto &r : results)
        if (r.label == "greet")
            foundGreet = true;
    assert(foundGreet);

    // Test popup rendering
    ThemeData theme = loadDefaultTheme();
    AutocompletePopup popup(theme);
    popup.show(5, 10, "fn", db);
    assert(popup.isVisible());

    auto render = popup.render();
    assert(render.h > 0);
    assert(render.w > 0);

    popup.hide();
    assert(!popup.isVisible());

    std::cout << " OK" << std::endl;
}

void testDiagnostics()
{
    std::cout << "  Diagnostics..." << std::flush;

    ThemeData theme = loadDefaultTheme();
    DiagnosticEngine engine(theme);

    // Manually add diagnostics
    engine.addDiagnostic({3, 0, -1, "undefined variable 'x'", "analyzer", DiagnosticSeverity::Error});
    engine.addDiagnostic({7, 0, -1, "unused variable 'y'", "analyzer", DiagnosticSeverity::Warning});

    assert(engine.errorCount() == 1);
    assert(engine.warningCount() == 1);
    assert(engine.diagnostics().size() == 2);

    assert(engine.gutterMarker(3) == 'E');
    assert(engine.gutterMarker(7) == 'W');
    assert(engine.gutterMarker(0) == ' ');

    auto forLine3 = engine.diagnosticsForLine(3);
    assert(forLine3.size() == 1);
    assert(forLine3[0]->message == "undefined variable 'x'");

    // Render diagnostic list
    auto list = engine.renderList(80, 10);
    assert((int)list.cells.size() == 10);
    assert((int)list.cells[0].size() == 80);

    // Clear
    engine.clear();
    assert(engine.diagnostics().empty());

    std::cout << " OK" << std::endl;
}

void testFindReplace()
{
    std::cout << "  FindReplace..." << std::flush;

    ThemeData theme = loadDefaultTheme();
    FindReplace finder(theme);

    // Create a buffer with some content
    TextBuffer buf;
    buf.insertText({0, 0}, "let x = 42\nlet y = x + 1\nlet z = x * y\nprint(x)");

    // Find all occurrences of "x"
    finder.setFindText("x");
    finder.findAll(buf);
    assert(finder.matchCount() == 4); // x appears 4 times

    // Navigate
    auto *match = finder.currentMatchResult();
    assert(match != nullptr);
    assert(match->row == 0);
    assert(match->colStart == 4); // "let x = 42" -> x at col 4

    finder.nextMatch();
    match = finder.currentMatchResult();
    assert(match->row == 1);

    // Case sensitivity
    buf.insertText({0, 0}, ""); // no change
    finder.setFindText("LET");
    finder.findAll(buf);
    assert(finder.matchCount() == 3); // case-insensitive by default
    finder.toggleCaseSensitive();
    finder.findAll(buf);
    assert(finder.matchCount() == 0); // "LET" not found case-sensitive
    finder.toggleCaseSensitive();     // back to insensitive

    // Replace
    finder.setFindText("x");
    finder.setReplaceText("val");
    finder.findAll(buf);
    int replaced = finder.replaceAll(buf);
    assert(replaced == 4);
    // Verify replacements
    assert(buf.getLine(0).find("val") != std::string::npos);

    // Render
    finder.show(true);
    auto render = finder.render(80);
    assert(render.height == 2); // find + replace rows
    assert((int)render.cells[0].size() == 80);

    finder.hide();
    assert(!finder.isVisible());

    std::cout << " OK" << std::endl;
}

void testREPLPanel()
{
    std::cout << "  REPLPanel..." << std::flush;

    ThemeData theme = loadDefaultTheme();
    REPLPanel panel(theme);

    // Initial state
    assert(panel.activeTab() == BottomTab::TERMINAL);
    assert(panel.outputLog().empty());
    assert(panel.variables().empty());

    // Tab cycling
    panel.cycleTab();
    assert(panel.activeTab() == BottomTab::OUTPUT);
    panel.cycleTab();
    assert(panel.activeTab() == BottomTab::DIAGNOSTICS);
    panel.cycleTab();
    assert(panel.activeTab() == BottomTab::VARIABLES);
    panel.cycleTab();
    assert(panel.activeTab() == BottomTab::OBJECTS);
    panel.cycleTab();
    assert(panel.activeTab() == BottomTab::LIFECYCLE);
    panel.cycleTab();
    assert(panel.activeTab() == BottomTab::TIMELINE);
    panel.cycleTab();
    assert(panel.activeTab() == BottomTab::CALLSTACK);
    panel.cycleTab();
    assert(panel.activeTab() == BottomTab::HELP);
    panel.cycleTab();
    assert(panel.activeTab() == BottomTab::TERMINAL);

    // Ghost text
    panel.setGhostText(5, "  # → 84");
    assert(panel.ghostText().line == 5);
    assert(panel.ghostText().text == "  # → 84");
    panel.clearGhostText();
    assert(panel.ghostText().line == -1);

    // Diagnostics integration
    std::vector<std::string> diagLines = {"Error on line 3: undefined 'x'", "Warning: unused var"};
    panel.setDiagnosticLines(diagLines);

    // Render
    panel.setRect({0, 0, 80, 15});
    auto cells = panel.render();
    assert((int)cells.size() == 15);
    assert((int)cells[0].size() == 80);

    std::cout << " OK" << std::endl;
}

void testGitEngine()
{
    std::cout << "  GitEngine..." << std::flush;

    GitEngine engine;
    engine.setWorkDir("/home/DATA/CODE/code/Xell");

    // Should detect git repo
    assert(engine.isGitRepo());

    // Should have a branch
    std::string branch = engine.currentBranch();
    assert(!branch.empty());

    // Should have a short hash
    std::string hash = engine.shortHash();
    assert(!hash.empty());

    // Gutter diff should work (may return empty if no changes)
    auto markers = engine.getGutterDiff("/home/DATA/CODE/code/Xell/README.md");
    // Just testing it doesn't crash

    // Status should work
    auto status = engine.getStatus();
    // Just testing it doesn't crash

    // Log should work
    auto log = engine.getLog(5);
    assert(!log.empty()); // repo should have commits

    std::cout << " OK" << std::endl;
}

void testGitPanel()
{
    std::cout << "  GitPanel..." << std::flush;

    ThemeData theme = loadDefaultTheme();
    GitPanel panel(theme);

    GitEngine engine;
    engine.setWorkDir("/home/DATA/CODE/code/Xell");
    panel.setEngine(&engine);

    panel.refresh();
    panel.setRect({0, 0, 80, 15});

    auto cells = panel.render();
    assert((int)cells.size() == 15);
    assert((int)cells[0].size() == 80);

    // Branch should appear in status bar
    std::string branch = panel.branchForStatusBar();
    assert(!branch.empty());

    std::cout << " OK" << std::endl;
}

void testVisualEffects()
{
    std::cout << "  VisualEffects..." << std::flush;

    // Cursor renderer
    CursorRenderer cursor;
    CursorConfig cfg;
    cfg.shape = CursorShape::BLOCK;
    cfg.blink = true;
    cursor.setConfig(cfg);

    cursor.tick(600); // past blink rate
    Cell cell;
    cell.ch = U'A';
    cell.fg = {255, 255, 255};
    cell.bg = {0, 0, 0};
    cursor.renderCursor(cell, {255, 255, 255}, {0, 0, 0});
    // Cursor should modify the cell
    assert(cell.dirty);

    // Smooth scroll
    SmoothScroll scroll;
    scroll.setEnabled(true);
    scroll.scrollTo(10);
    scroll.tick(16);              // one frame
    assert(scroll.isAnimating()); // should be moving toward target
    for (int i = 0; i < 100; i++)
        scroll.tick(16);
    assert(!scroll.isAnimating()); // should have reached target
    assert(scroll.currentScrollInt() == 10);

    // Bracket matcher
    BracketMatcher matcher;
    TextBuffer buf;
    buf.insertText({0, 0}, "fn add(a, b):\n    give a + b\n;");

    auto pair = matcher.findMatch(buf, 0, 12); // `:` at end of first line
    assert(pair.openLine == 0);
    assert(pair.closeLine == 2);
    assert(pair.closeCol == 0);

    // Reverse match
    auto pair2 = matcher.findMatch(buf, 2, 0); // `;`
    assert(pair2.openLine == 0);
    assert(pair2.openCol == 12);

    // Rainbow colors
    Color c1 = matcher.rainbowColor(0);
    Color c2 = matcher.rainbowColor(1);
    assert(c1.r != c2.r || c1.g != c2.g || c1.b != c2.b);

    // Indent guides
    IndentGuides guides;
    guides.setTabSize(4);
    auto info = guides.getGuides("        hello", 2);
    assert(!info.guideColumns.empty());
    assert(info.guideColumns[0] == 4);

    // Code folding
    CodeFolding folding;
    folding.scanRegions(buf);
    assert(!folding.regions().empty());
    assert(folding.regions()[0].startLine == 0);
    assert(folding.regions()[0].endLine == 2);

    // Toggle fold
    folding.toggleFold(0);
    assert(folding.isLineHidden(1));  // line inside fold should be hidden
    assert(!folding.isLineHidden(0)); // start line still visible
    assert(folding.isLineHidden(2));  // end line is also hidden (only start line + "..." shown)

    folding.unfoldAll();
    assert(!folding.isLineHidden(1));

    // Fold indicator
    auto ind = folding.getIndicator(0);
    assert(ind == CodeFolding::FoldIndicator::FOLD_START_OPEN);

    // Animation
    Animation anim;
    anim.start(200.0f);
    assert(anim.isActive());
    anim.tick(100);
    assert(anim.progress() > 0.0f && anim.progress() < 1.0f);
    anim.tick(150);
    assert(anim.isComplete());
    assert(anim.progress() >= 1.0f);

    // Aggregated effects
    VisualEffects effects;
    effects.tick(16);
    assert(!effects.needsRedraw()); // nothing animating

    std::cout << " OK" << std::endl;
}

void testConfigManager()
{
    std::cout << "  ConfigManager..." << std::flush;

    ConfigManager manager;

    // Default config
    auto &cfg = manager.config();
    assert(cfg.editor.tabSize == 4);
    assert(cfg.editor.lineNumbers == true);
    assert(cfg.editor.bracketMatching == true);
    assert(cfg.editor.cursorStyle == "block");
    assert(cfg.panels.fileExplorerWidth == 30);
    assert(cfg.repl.historySize == 1000);
    assert(cfg.themePath == "terminal_colors.json");

    // Apply to effects
    VisualEffects effects;
    manager.applyToEffects(effects);
    assert(effects.cursor.config().shape == CursorShape::BLOCK);
    assert(effects.smoothScroll.enabled());
    assert(effects.bracketMatcher.enabled());
    assert(effects.indentGuides.enabled());
    assert(effects.codeFolding.enabled());

    // Change cursor style
    cfg.editor.cursorStyle = "bar";
    manager.applyToEffects(effects);
    assert(effects.cursor.config().shape == CursorShape::BAR);

    // Minimap
    Minimap minimap;
    TextBuffer buf;
    buf.insertText({0, 0}, "line1\nline2\nline3\nline4\nline5");
    auto minimapCells = minimap.render(buf, 0, 3, 5, {24, 24, 24}, {128, 128, 128}, {40, 40, 60});
    assert((int)minimapCells.size() == 5);

    // Recent files
    manager.addRecentFile("/tmp/a.xel");
    manager.addRecentFile("/tmp/b.xel");
    assert(cfg.recentFiles.size() == 2);
    assert(cfg.recentFiles[0] == "/tmp/b.xel"); // most recent first

    // Plugin manager
    PluginManager plugins;
    plugins.scanPlugins(); // won't crash even if dir doesn't exist

    std::cout << " OK" << std::endl;
}

void testLayoutWithNewPanels()
{
    std::cout << "  Layout+NewPanels..." << std::flush;

    ThemeData theme = loadDefaultTheme();
    LayoutManager layout(theme);

    layout.resize(120, 40);
    layout.setProjectRoot("/home/DATA/CODE/code/Xell");

    // Bottom panel is visible by default — toggle off and back on
    assert(layout.bottomPanelVisible());
    layout.toggleBottomPanel();
    assert(!layout.bottomPanelVisible());
    layout.toggleBottomPanel();
    assert(layout.bottomPanelVisible());

    auto out = layout.render();
    assert((int)out.cells.size() == 40);

    // Access REPL panel
    auto &repl = layout.replPanel();
    assert(repl.activeTab() == BottomTab::TERMINAL);

    // Access git engine
    auto &git = layout.gitEngine();
    assert(git.isGitRepo());

    // Access config
    auto &cfg = layout.configManager().config();
    assert(cfg.editor.tabSize == 4);

    // Access visual effects
    auto &effects = layout.effects();
    effects.tick(16);

    std::cout << " OK" << std::endl;
}

void testUTF8AndScrollbar()
{
    std::cout << "  UTF8+Scrollbar..." << std::flush;

    ThemeData theme = loadDefaultTheme();

    // 1. UTF-8 rendering, cursor movement, and backspace
    TextBuffer buf;
    buf.insertText({0, 0}, "aé😀b");
    EditorView view(buf, theme);
    view.setRect({0, 0, 40, 10});

    assert(view.cursor().col == 0);
    view.moveCursorRight(); // past 'a' (1 byte)
    assert(view.cursor().col == 1);
    view.moveCursorRight(); // past 'é' (2 bytes)
    assert(view.cursor().col == 3);
    view.moveCursorRight(); // past '😀' (4 bytes)
    assert(view.cursor().col == 7);
    view.moveCursorRight(); // past 'b' (1 byte)
    assert(view.cursor().col == 8);

    auto out = view.render();
    assert((int)out.cells.size() == 10);
    // Find 'é' and '😀' on row 0
    bool foundEAcute = false, foundEmoji = false;
    for (const auto &cell : out.cells[0])
    {
        if (cell.ch == U'é')
            foundEAcute = true;
        if (cell.ch == U'😀')
            foundEmoji = true;
    }
    assert(foundEAcute && foundEmoji);

    // Backspace deletes whole UTF-8 codepoint ('b' then '😀')
    view.backspace();
    assert(buf.getLine(0) == "aé😀");
    view.backspace();
    assert(buf.getLine(0) == "aé");
    assert(view.cursor().col == 3);

    // 2. Scroll-beyond-last-line padding & dedicated horizontal scrollbar row
    TextBuffer longBuf;
    longBuf.insertText({0, 0}, std::string(100, 'x') + "\nline2\nline3");
    EditorView view2(longBuf, theme);
    view2.setRect({0, 0, 30, 8});
    auto out2 = view2.render();
    assert((int)out2.cells.size() == 8);
    assert((int)out2.cells[7].size() == 30);

    // Scroll down near last line — should still render cleanly without OOB
    view2.scrollBy(10);
    auto out3 = view2.render();
    assert((int)out3.cells.size() == 8);

    std::cout << " OK" << std::endl;
}

void testModifiedAndTabs()
{
    std::cout << "  Modified+Tabs..." << std::flush;

    // 1. TextBuffer loadFromFile() / pushUndo() modified tracking
    TextBuffer buf;
    assert(!buf.isModified());
    buf.insertText({0, 0}, "hello");
    assert(buf.isModified());

    std::string tmpFile = "/tmp/test_xell_mod_track.xel";
    assert(buf.saveToFile(tmpFile));

    TextBuffer buf2;
    assert(buf2.loadFromFile(tmpFile));
    assert(!buf2.isModified());

    buf2.insertChar({0, 5}, '!');
    assert(buf2.isModified());
    buf2.undo();
    assert(!buf2.isModified());
    std::remove(tmpFile.c_str());

    // 2. EditorWidget::closeTabByIndex() before active tab & saveAs()
    ThemeData theme = loadDefaultTheme();
    EditorWidget widget(theme);
    widget.resize(80, 24);
    widget.newFile(); // tab 0
    widget.newFile(); // tab 1
    widget.newFile(); // tab 2 (active)
    assert(widget.tabCount() == 3);
    assert(widget.activeTabIndex() == 2);

    widget.closeTabByIndex(0);
    assert(widget.tabCount() == 2);
    assert(widget.activeTabIndex() == 1);

    std::string savePath = "/tmp/test_xell_saveas.xel";
    assert(widget.saveAs(savePath));
    assert(widget.getCurrentFilePath() == savePath);
    assert(!widget.hasUnsavedChanges());
    std::remove(savePath.c_str());

    std::cout << " OK" << std::endl;
}

void testPopupShrinkAndNarrowPanels()
{
    std::cout << "  PopupShrink+NarrowPanels..." << std::flush;

    ThemeData theme = loadDefaultTheme();

    // 1. AutocompletePopup filter shrink (no OOB when scrollOffset_ > items_.size())
    CompletionDB db;
    for (int i = 0; i < 15; ++i)
        db.addUserSymbol("item_" + std::to_string(i), CompletionKind::Variable, "var");

    AutocompletePopup popup(theme);
    popup.show(5, 10, "item_", db);
    for (int i = 0; i < 12; ++i)
        popup.moveDown();
    popup.show(5, 10, "item_14", db);
    auto r = popup.render();
    assert(r.h >= 1);

    // 2. GitPanel & FindReplace narrow-width safety (2x2 rect doesn't crash)
    GitPanel gitPanel(theme);
    gitPanel.setRect({0, 0, 2, 2});
    auto gpCells = gitPanel.render();
    assert((int)gpCells.size() == 2);
    assert((int)gpCells[0].size() == 2);

    FindReplace fr(theme);
    auto frRender = fr.render(2);
    assert((int)frRender.cells[0].size() == 2);

    std::cout << " OK" << std::endl;
}

void testScreenBufferResize()
{
    std::cout << "  ScreenBufferResize..." << std::flush;

    ScreenBuffer sb(6, 20);
    Cell style;
    for (int r = 0; r < 6; r++)
    {
        sb.move_cursor(r, 0);
        std::string line = "line" + std::to_string(r);
        for (char ch : line)
            sb.put_char((char32_t)ch, style);
    }
    sb.move_cursor(5, 2);

    // Shrink rows from 6 -> 4: top 2 lines go to scrollback, bottom 4 preserved, cursor shifts
    sb.resize(4, 20);
    assert(sb.get_rows() == 4);
    assert(sb.scrollback_size() == 2);
    assert(sb.get_cell(0, 4).ch == U'2');
    assert(sb.get_cell(3, 4).ch == U'5');
    assert(sb.cursor_row == 3);
    assert(sb.cursor_col == 2);

    // Grow rows from 4 -> 6: pulls 2 lines back from scrollback, cursor shifts back
    sb.resize(6, 20);
    assert(sb.get_rows() == 6);
    assert(sb.scrollback_size() == 0);
    assert(sb.get_cell(0, 4).ch == U'0');
    assert(sb.get_cell(5, 4).ch == U'5');
    assert(sb.cursor_row == 5);
    assert(sb.cursor_col == 2);

    std::cout << " OK" << std::endl;
}

void testGitPanelInteractions()
{
    std::cout << "  GitPanelInteractions..." << std::flush;

    std::string repoDir = "/tmp/test_xell_git_panel_repo";
    std::filesystem::remove_all(repoDir);
    std::filesystem::create_directories(repoDir);
    std::string initCmd = "cd \"" + repoDir + "\" && git init -q";
    assert(std::system(initCmd.c_str()) == 0);
    for (int i = 0; i < 8; i++)
    {
        std::ofstream f(repoDir + "/file" + std::to_string(i) + ".xel");
        f << "x = " << i << "\n";
    }

    ThemeData theme = loadDefaultTheme();
    GitEngine engine;
    engine.setWorkDir(repoDir);
    GitPanel gp(theme);
    gp.setEngine(&engine);
    gp.setRect({0, 0, 32, 7}); // small height so 8 files require scrolling
    gp.refresh();

    // Mouse wheel scroll down & up
    assert(gp.handleMouseWheel(-1));
    auto c1 = gp.render();
    assert((int)c1.size() == 7);
    assert(gp.handleMouseWheel(1));

    // Mouse click selection (row 1 = first file)
    assert(gp.handleMouseClick(1, 10, false));

    // Commit mode toggle: 'c' enters, Esc exits; 'c' enters, Ctrl+G exits
    SDL_Event ev{};
    ev.type = SDL_KEYDOWN;
    ev.key.keysym.sym = SDLK_c;
    ev.key.keysym.mod = KMOD_NONE;
    assert(gp.handleKeyDown(ev));

    // While in commit mode, plain letter 'm' is consumed
    ev.key.keysym.sym = SDLK_m;
    assert(gp.handleKeyDown(ev));

    // Esc exits commit mode
    ev.key.keysym.sym = SDLK_ESCAPE;
    assert(gp.handleKeyDown(ev));

    // Re-enter with 'c' and exit with Ctrl+G
    ev.key.keysym.sym = SDLK_c;
    ev.key.keysym.mod = KMOD_NONE;
    assert(gp.handleKeyDown(ev));
    ev.key.keysym.sym = SDLK_g;
    ev.key.keysym.mod = KMOD_CTRL;
    assert(gp.handleKeyDown(ev));

    std::filesystem::remove_all(repoDir);
    std::cout << " OK" << std::endl;
}

void testEditorWidgetTabScrollMoveDetach()
{
    std::cout << "  EditorWidgetTabs..." << std::flush;

    ThemeData theme = loadDefaultTheme();
    EditorWidget ew1(theme);
    EditorWidget ew2(theme);
    ew1.resize(32, 12);
    ew2.resize(32, 12);

    std::vector<std::string> paths;
    for (int i = 0; i < 5; i++)
    {
        std::string p = "/tmp/test_ew_tab_" + std::to_string(i) + ".xel";
        std::ofstream f(p);
        f << "x = " << i << "\n";
        paths.push_back(p);
        ew1.openFile(p);
    }
    assert(ew1.tabCount() == 5);
    assert(ew1.tabLabelAt(0) == "test_ew_tab_0.xel");

    // Horizontal tab bar scrolling & hit-testing
    ew1.scrollTabBar(-100);
    int idx0 = ew1.tabIndexAtCol(2);
    assert(idx0 == 0);
    ew1.scrollTabBar(12);
    bool isClose = false, isLeft = false, isRight = false;
    ew1.tabIndexAtCol(0, &isClose, &isLeft, &isRight);
    assert(isLeft);

    // Move tab 0 -> 2
    ew1.moveTab(0, 2);
    assert(ew1.tabLabelAt(2) == "test_ew_tab_0.xel");

    // Detach from ew1 and attach to ew2
    EditorTab detached = ew1.detachTab(2);
    assert(ew1.tabCount() == 4);
    ew2.attachTab(std::move(detached));
    assert(ew2.tabCount() == 1);
    assert(ew2.tabLabelAt(0) == "test_ew_tab_0.xel");

    for (const auto &p : paths)
        std::remove(p.c_str());

    std::cout << " OK" << std::endl;
}

void testLayoutManager4PaneSplitAndCollapse()
{
    std::cout << "  LayoutManager4Pane..." << std::flush;

    ThemeData theme = loadDefaultTheme();
    LayoutManager lm(theme);
    lm.resize(120, 40);
    assert(lm.paneCount() == 1);

    // Split RIGHT -> 2 panes
    int p1 = lm.splitPane(0, DropZone::RIGHT);
    assert(p1 == 1);
    assert(lm.paneCount() == 2);
    assert(lm.splitGrid().size() == 1);
    assert(lm.splitGrid()[0].size() == 2);
    assert(lm.paneRect(0).x + lm.paneRect(0).w + 1 == lm.paneRect(1).x);

    // Split BOTTOM on pane 0 -> 3 panes
    int p2 = lm.splitPane(0, DropZone::BOTTOM);
    assert(p2 == 2);
    assert(lm.paneCount() == 3);
    assert(lm.splitGrid().size() == 2);

    // Split RIGHT on pane 2 -> 4 panes (2x2)
    int p3 = lm.splitPane(p2, DropZone::RIGHT);
    assert(p3 == 3);
    assert(lm.paneCount() == 4);
    assert(lm.splitGrid()[0].size() == 2);
    assert(lm.splitGrid()[1].size() == 2);

    // Cannot exceed 4 panes
    int pExtra = lm.splitPane(p3, DropZone::RIGHT);
    assert(pExtra == p3);
    assert(lm.paneCount() == 4);

    // Render 4-pane grid cleanly
    auto &out = lm.render();
    assert((int)out.cells.size() == 40);

    // Open a tab in pane 3 by clicking it, then close via Ctrl+W -> auto-collapses back to 3 panes
    Rect r3 = lm.paneRect(3);
    SDL_Event click{};
    click.type = SDL_MOUSEBUTTONDOWN;
    click.button.button = SDL_BUTTON_LEFT;
    click.button.x = (r3.x + 1) * lm.cellW();
    click.button.y = (r3.y + 1) * lm.cellH();
    lm.handleEvent(click);
    assert(lm.activePaneIndex() == 3);
    lm.activeEditor().newFile();
    assert(lm.activeEditor().tabCount() == 1);

    SDL_Event closeEv{};
    closeEv.type = SDL_KEYDOWN;
    closeEv.key.keysym.sym = SDLK_w;
    closeEv.key.keysym.mod = KMOD_CTRL;
    lm.handleEvent(closeEv);
    assert(lm.paneCount() == 3);

    std::cout << " OK" << std::endl;
}

void testFindXellBinarySmoothScrollAndTabDragPreview()
{
    std::cout << "  FindXellBinary/SmoothScroll/TabDragPreview..." << std::flush;

    // 1. findXellBinary() returns an absolute path when a build binary exists
    std::string xellBin = findXellBinary();
    assert(!xellBin.empty());
    assert(std::filesystem::path(xellBin).is_absolute());

    // 2. Smooth scroll interpolation in EditorView converges cleanly
    ThemeData theme = loadDefaultTheme();
    TextBuffer buf;
    std::string lines;
    for (int i = 0; i < 60; i++)
        lines += "line " + std::to_string(i) + "\n";
    buf.insertText({0, 0}, lines);
    EditorView view(buf, theme);
    view.setRect({0, 0, 80, 20});
    assert(view.scrollTopLine() == 0);
    view.scrollBySmooth(6.0f);
    assert(view.hasActiveAnimation());
    for (int i = 0; i < 120 && view.tickSmoothScroll(0.016f); i++)
    {
    }
    assert(!view.hasActiveAnimation());
    assert(view.scrollTopLine() == 6);

    // 3. Smooth scroll interpolation in REPLPanel (HELP tab) converges cleanly
    REPLPanel repl(theme);
    repl.setRect({0, 0, 80, 12});
    repl.setActiveTab(BottomTab::HELP);
    repl.handleMouseWheel(-3);
    assert(repl.hasActiveAnimation());
    for (int i = 0; i < 120 && repl.tickSmoothScroll(0.016f); i++)
    {
    }
    assert(!repl.hasActiveAnimation());

    // 4. EditorWidget::insertIndexAtCol, setTabDragPreview, clearTabDragPreview, tickAnimations
    EditorWidget ew(theme);
    ew.resize(80, 20);
    ew.newFile();
    ew.newFile();
    ew.newFile();
    assert(ew.tabCount() == 3);

    assert(ew.insertIndexAtCol(-10) == 0);
    int midIdx = ew.insertIndexAtCol(15);
    assert(midIdx >= 0 && midIdx <= ew.tabCount());
    assert(ew.insertIndexAtCol(9999) == ew.tabCount());

    ew.setTabDragPreview(0, 2, "preview.xel");
    for (int i = 0; i < 30; i++)
        ew.tickAnimations(0.016f);
    auto out = ew.render();
    assert((int)out.cells.size() == 20);

    ew.setTabDragPreview(-1, 1, "external.xel");
    ew.tickAnimations(0.016f);
    out = ew.render();
    assert((int)out.cells.size() == 20);

    ew.clearTabDragPreview();
    for (int i = 0; i < 60 && ew.tickAnimations(0.016f); i++)
    {
    }
    out = ew.render();
    assert((int)out.cells.size() == 20);

    std::cout << " OK" << std::endl;
}

void testSumTreeAndPersistentUndo()
{
    std::cout << "  SumTree & O(1) Persistent Undo..." << std::flush;

    // 1. Multi-chunk (>512 byte) insert, delete, and line access
    TextBuffer buf;
    std::string big;
    for (int i = 0; i < 120; ++i)
        big += "line_" + std::to_string(i) + "_padding_text_for_chunk_splitting\n";
    buf.insertText({0, 0}, big);
    assert(buf.lineCount() == 121);
    assert(buf.getLine(0) == "line_0_padding_text_for_chunk_splitting");
    assert(buf.getLine(119) == "line_119_padding_text_for_chunk_splitting");
    assert(buf.getLine(120) == "");
    assert(buf.getText() == big);

    // 2. chunkAtByte streaming reconstructs exact text (TSInput contract)
    {
        TextSnapshot snap = buf.snapshot();
        std::string streamed;
        uint32_t idx = 0;
        while (true)
        {
            auto [ptr, len] = snap.chunkAtByte(idx);
            if (!ptr || len == 0)
                break;
            streamed.append(ptr, len);
            idx += len;
        }
        assert(streamed == big);
    }

    // 3. UTF-8 & 4-byte emoji UTF-16 coordinate conversion
    {
        TextBuffer ubuf;
        // "a😀b\nc" -> 'a' (1B, 1 u16), '😀' (4B, 2 u16), 'b' (1B, 1 u16)
        ubuf.insertText({0, 0}, "a\xF0\x9F\x98\x80" "b\nc");
        assert(ubuf.byteOffsetOf(0, 5) == 5); // before 'b'
        assert(ubuf.utf16ToByteOffset(0, 3) == 5); // 1 ('a') + 2 ('😀') = 3 u16 -> byte 5
        assert(ubuf.utf16ToByteOffset(1, 1) == 8); // line 1, col 1 -> byte 8
        auto [r1, c1] = ubuf.byteOffsetToUtf16(5);
        assert(r1 == 0 && c1 == 3);
    }

    // 4. O(1) Undo/Redo + BufferEditDelta + isModified()
    {
        TextBuffer ebuf;
        std::vector<BufferEditDelta> deltas;
        ebuf.addEditDeltaListener([&](const BufferEditDelta &d) { deltas.push_back(d); });

        ebuf.insertText({0, 0}, "hello world");
        assert(ebuf.isModified());
        ebuf.markSaved();
        assert(!ebuf.isModified());

        ebuf.insertText({0, 5}, " big");
        assert(ebuf.getText() == "hello big world");
        assert(ebuf.isModified());

        BufferPos uPos = ebuf.undo();
        assert(uPos == (BufferPos{0, 5}));
        assert(ebuf.getText() == "hello world");
        assert(!ebuf.isModified());
        assert(deltas.back().startByte == 5);
        assert(deltas.back().oldEndByte == 9);
        assert(deltas.back().newEndByte == 5);

        BufferPos rPos = ebuf.redo();
        assert(rPos == (BufferPos{0, 9}));
        assert(ebuf.getText() == "hello big world");
        assert(ebuf.isModified());
        assert(deltas.back().startByte == 5);
        assert(deltas.back().oldEndByte == 5);
        assert(deltas.back().newEndByte == 9);
    }

    // 5. Concurrent immutable TextSnapshot read while main thread mutates TextBuffer
    {
        TextSnapshot frozen = buf.snapshot();
        std::string expected = frozen.getText();
        std::thread worker([frozen, expected]() {
            assert(frozen.getText() == expected);
            assert(frozen.lineCount() == 121);
        });
        for (int i = 0; i < 50; ++i)
            buf.insertText({0, 0}, "x");
        worker.join();
        assert(frozen.getText() == expected);
    }

    std::cout << " OK" << std::endl;
}

int main()
{
    std::cout << "=== Xell IDE Tests ===" << std::endl;

    testTextBuffer();
    testSumTreeAndPersistentUndo();
    testEditorView();
    testEditorViewEditing();
    testEditorWidget();
    testFileTree();
    testLayoutManager();
    testAutocomplete();
    testDiagnostics();
    testFindReplace();
    testREPLPanel();
    testGitEngine();
    testGitPanel();
    testVisualEffects();
    testConfigManager();
    testLayoutWithNewPanels();
    testUTF8AndScrollbar();
    testModifiedAndTabs();
    testPopupShrinkAndNarrowPanels();
    testScreenBufferResize();
    testGitPanelInteractions();
    testEditorWidgetTabScrollMoveDetach();
    testLayoutManager4PaneSplitAndCollapse();
    testFindXellBinarySmoothScrollAndTabDragPreview();

    std::cout << "\nAll IDE tests passed! ✓" << std::endl;
    return 0;
}
