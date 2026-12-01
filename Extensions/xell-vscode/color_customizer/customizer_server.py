#!/usr/bin/env python3
"""
Xell Color Customizer — Backend Server
Serves the color customizer HTML and handles save requests.

Two save modes (auto-detected):
  DEV MODE  — extension.ts found nearby → write rules there + rebuild
  USER MODE — system install            → write to VS Code settings.json

Flags:
  --port N          Listen on port N (default 7890)
"""

import os
import sys
import re
import json
import subprocess
import platform
import shutil
from http.server import HTTPServer, SimpleHTTPRequestHandler
from socketserver import ThreadingMixIn
from urllib.parse import urlparse, parse_qs
import webbrowser
import threading


class ThreadingHTTPServer(ThreadingMixIn, HTTPServer):
    daemon_threads = True

SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
REPO_ROOT = os.path.abspath(os.path.join(SCRIPT_DIR, "..", "..", ".."))

TERMINAL_THEME_LOCAL = os.path.join(os.path.expanduser("~"), ".config", "xell", "terminal_colors.json")
TERMINAL_THEME_CANDIDATES = [
    os.path.join(SCRIPT_DIR, "terminal_colors.json"),
    TERMINAL_THEME_LOCAL,
    os.path.join(REPO_ROOT, "xell-terminal", "build", "assets", "terminal_colors.json"),
    os.path.join(REPO_ROOT, "xell-terminal", "build_release", "assets", "terminal_colors.json"),
    os.path.join(REPO_ROOT, "xell-terminal", "assets", "terminal_colors.json"),
    os.path.join(os.path.expanduser("~"), ".local", "share", "xell", "terminal_colors.json"),
    os.path.join(os.path.expanduser("~"), ".local", "share", "xell-terminal", "terminal_colors.json"),
    "/usr/local/share/xell/terminal_colors.json",
    "/usr/local/share/xell-terminal/terminal_colors.json",
    "/usr/share/xell-terminal/terminal_colors.json",
]

# ── Find extension.ts (dev tree) ──
def _find_extension_ts():
    """Locate the extension directory and extension.ts."""
    d = os.path.dirname(SCRIPT_DIR)
    for _ in range(4):
        candidate = os.path.join(d, "src", "client", "extension.ts")
        if os.path.exists(candidate):
            return d, candidate
        d = os.path.dirname(d)
    return None, None

EXT_DIR, EXTENSION_TS = _find_extension_ts()
DEV_MODE = EXTENSION_TS is not None

# ── VS Code user settings.json (cross-platform) ──
def _find_vscode_settings():
    home = os.path.expanduser("~")
    system = platform.system()
    if system == "Linux":
        return os.path.join(home, ".config", "Code", "User", "settings.json")
    elif system == "Darwin":
        return os.path.join(home, "Library", "Application Support", "Code", "User", "settings.json")
    elif system == "Windows":
        appdata = os.environ.get("APPDATA", os.path.join(home, "AppData", "Roaming"))
        return os.path.join(appdata, "Code", "User", "settings.json")
    return None

VSCODE_SETTINGS = _find_vscode_settings()

PORT = 7890


class CustomizerHandler(SimpleHTTPRequestHandler):
    """Serves customize.html and handles /api/save, /api/status."""

    def __init__(self, *args, **kwargs):
        super().__init__(*args, directory=SCRIPT_DIR, **kwargs)

    def log_message(self, format, *args):
        pass

    # ── GET ──
    def do_GET(self):
        parsed = urlparse(self.path)
        if parsed.path in ("/", "/index.html", "/customize.html"):
            html = os.path.join(SCRIPT_DIR, "customize.html")
            if os.path.exists(html):
                with open(html, "r") as f:
                    content = f.read().encode("utf-8")
                self.send_response(200)
                self.send_header("Content-Type", "text/html; charset=utf-8")
                self.send_header("Cache-Control", "no-cache, no-store, must-revalidate")
                self.send_header("Content-Length", str(len(content)))
                self.end_headers()
                self.wfile.write(content)
            else:
                self.send_error(404, "customize.html not found")
        elif parsed.path == "/api/status":
            self._send_json({
                "dev_mode": DEV_MODE,
                "ext_dir": EXT_DIR or "",
                "settings_path": VSCODE_SETTINGS or "",
            })
        elif parsed.path == "/api/current-rules":
            self._handle_current_rules()
        elif parsed.path == "/api/token-data":
            self._handle_token_data()
        else:
            super().do_GET()

    def _handle_current_rules(self):
        """Read current token color rules. DEV MODE: from extension.ts. USER MODE: from VS Code settings.json."""
        # ── DEV MODE: read from extension.ts ──
        if EXTENSION_TS and os.path.exists(EXTENSION_TS):
            try:
                with open(EXTENSION_TS, "r") as f:
                    content = f.read()
                pattern = r"const XELL_TOKEN_RULES = \[(.*?)\];"
                match = re.search(pattern, content, re.DOTALL)
                if match:
                    block = match.group(1)
                    rules = []
                    entry_pattern = r"\{\s*scope:\s*'([^']+)',\s*settings:\s*\{([^}]+)\}\s*\}"
                    for m in re.finditer(entry_pattern, block):
                        scope = m.group(1)
                        settings_str = m.group(2)
                        fg_match = re.search(r"foreground:\s*'([^']+)'", settings_str)
                        fs_match = re.search(r"fontStyle:\s*'([^']+)'", settings_str)
                        rules.append({
                            "scope": scope,
                            "foreground": fg_match.group(1) if fg_match else "#ffffff",
                            "fontStyle": fs_match.group(1) if fs_match else "",
                        })
                    self._send_json({"rules": rules, "source": "extension.ts"})
                    return
            except Exception:
                pass

        # ── USER MODE: read .xell rules from VS Code settings.json ──
        if VSCODE_SETTINGS and os.path.exists(VSCODE_SETTINGS):
            try:
                with open(VSCODE_SETTINGS, "r") as f:
                    content = f.read()
                # Parse with relaxed JSON (VS Code allows trailing commas)
                import ast
                # Use regex to extract textMateRules entries
                rules = []
                # Find the textMateRules block
                tm_match = re.search(r'"textMateRules"\s*:\s*\[', content)
                if tm_match:
                    start = tm_match.end()
                    depth = 1
                    end = start
                    for i in range(start, len(content)):
                        if content[i] == '[': depth += 1
                        elif content[i] == ']':
                            depth -= 1
                            if depth == 0:
                                end = i
                                break
                    rules_block = content[start:end]
                    # Extract each rule: { "scope": "...", "settings": { "foreground": "...", ... } }
                    rule_pattern = r'"scope"\s*:\s*"([^"]+)"'
                    fg_pattern = r'"foreground"\s*:\s*"([^"]+)"'
                    fs_pattern = r'"fontStyle"\s*:\s*"([^"]+)"'
                    # Split by scope entries
                    scope_iter = re.finditer(rule_pattern, rules_block)
                    for scope_match in scope_iter:
                        scope = scope_match.group(1)
                        # Only load .xell rules, skip .scriptit and others
                        if not scope.endswith('.xell'):
                            continue
                        # Find settings block after this scope
                        rest = rules_block[scope_match.end():]
                        fg_m = re.search(fg_pattern, rest[:200])
                        fs_m = re.search(fs_pattern, rest[:200])
                        rules.append({
                            "scope": scope,
                            "foreground": fg_m.group(1) if fg_m else "#ffffff",
                            "fontStyle": fs_m.group(1) if fs_m else "",
                        })
                if rules:
                    self._send_json({"rules": rules, "source": "settings.json"})
                    return
            except Exception:
                pass

        self._send_json({"rules": [], "source": "none"})

    def _handle_token_data(self):
        """Serve token_data.json dynamically (regenerating via gen_xell_grammar.py if missing in dev mode)."""
        token_file = os.path.join(SCRIPT_DIR, "token_data.json")
        if not os.path.exists(token_file):
            gen_script = os.path.join(REPO_ROOT, "Extensions", "gen_xell_grammar.py")
            if os.path.exists(gen_script):
                try:
                    subprocess.run([sys.executable, gen_script], capture_output=True, timeout=15)
                except Exception:
                    pass
        if os.path.exists(token_file):
            try:
                with open(token_file, "r", encoding="utf-8") as f:
                    data = json.load(f)
                self._send_json(data)
            except Exception as e:
                self._send_json({"error": str(e)})
        else:
            self.send_error(404, "token_data.json not found")

    # ── OPTIONS (CORS) ──
    def do_OPTIONS(self):
        self.send_response(200)
        self.send_header("Access-Control-Allow-Origin", "*")
        self.send_header("Access-Control-Allow-Methods", "GET, POST, OPTIONS")
        self.send_header("Access-Control-Allow-Headers", "Content-Type")
        self.end_headers()

    # ── POST ──
    def do_POST(self):
        path = urlparse(self.path).path
        if path == "/api/save":
            self._handle_save(install=False)
        elif path == "/api/save-install":
            self._handle_save(install=True)
        elif path == "/api/save-install-stream":
            self._handle_save_stream()
        else:
            self.send_error(404, "Not found")

    # ── Save logic ──
    def _handle_save(self, install=False):
        try:
            length = int(self.headers.get("Content-Length", 0))
            body = self.rfile.read(length).decode("utf-8")
            data = json.loads(body)
            rules = data.get("rules", [])
            if not rules:
                self._send_json({"status": "error", "message": "No rules provided"})
                return
            flat_rules = []
            for r in rules:
                if "settings" in r and isinstance(r["settings"], dict):
                    flat_rules.append({
                        "scope": r["scope"],
                        "foreground": r["settings"].get("foreground", "#ffffff"),
                        "fontStyle": r["settings"].get("fontStyle", ""),
                    })
                else:
                    flat_rules.append(r)
            if DEV_MODE:
                result = self._save_to_extension_ts(flat_rules, install)
            else:
                result = self._save_to_vscode_settings(flat_rules)

            term_msg = self._sync_terminal_theme(flat_rules)
            if term_msg:
                result["message"] = result.get("message", "") + "\n" + term_msg

            self._send_json(result)
        except Exception as e:
            self._send_json({"status": "error", "message": str(e)})

    # ── Streaming Save & Install (SSE) ──
    def _handle_save_stream(self):
        try:
            length = int(self.headers.get("Content-Length", 0))
            body = self.rfile.read(length).decode("utf-8")
            data = json.loads(body)
            rules = data.get("rules", [])
            if not rules:
                self._send_sse_error("No rules provided")
                return
            flat_rules = []
            for r in rules:
                if "settings" in r and isinstance(r["settings"], dict):
                    flat_rules.append({
                        "scope": r["scope"],
                        "foreground": r["settings"].get("foreground", "#ffffff"),
                        "fontStyle": r["settings"].get("fontStyle", ""),
                    })
                else:
                    flat_rules.append(r)

            self.send_response(200)
            self.send_header("Content-Type", "text/event-stream")
            self.send_header("Cache-Control", "no-cache")
            self.send_header("Connection", "keep-alive")
            self.send_header("Access-Control-Allow-Origin", "*")
            self.end_headers()

            def send_event(event, data_str):
                self.wfile.write(f"event: {event}\ndata: {data_str}\n\n".encode("utf-8"))
                self.wfile.flush()

            if not DEV_MODE:
                result = self._save_to_vscode_settings(flat_rules)
                term_msg = self._sync_terminal_theme(flat_rules)
                if term_msg:
                    send_event("log", term_msg)
                    result["message"] = result.get("message", "") + "\n" + term_msg
                send_event("log", result.get("message", "Done"))
                send_event("done", json.dumps(result))
                return

            send_event("log", "📝 Saving colors to extension.ts...")
            if not EXTENSION_TS or not os.path.exists(EXTENSION_TS):
                send_event("error", "extension.ts not found")
                return

            with open(EXTENSION_TS, "r") as f:
                content = f.read()
            new_block = self._build_ts_rules_block(flat_rules)
            pattern = r"const XELL_TOKEN_RULES = \[.*?\];"
            match = re.search(pattern, content, re.DOTALL)
            if not match:
                send_event("error", "Could not find XELL_TOKEN_RULES in extension.ts")
                return
            new_content = content[:match.start()] + new_block + content[match.end():]
            with open(EXTENSION_TS, "w") as f:
                f.write(new_content)
            send_event("log", "✅ Colors saved to extension.ts")

            term_msg = self._sync_terminal_theme(flat_rules)
            if term_msg:
                send_event("log", term_msg)

            send_event("log", "🔄 Rebuild the extension to see changes")
            send_event("done", json.dumps({"status": "ok", "message": "Colors saved to extension.ts! Rebuild to apply."}))
        except Exception as e:
            try:
                self._send_sse_error(str(e))
            except:
                pass

    def _send_sse_error(self, message):
        self.send_response(200)
        self.send_header("Content-Type", "text/event-stream")
        self.send_header("Cache-Control", "no-cache")
        self.send_header("Access-Control-Allow-Origin", "*")
        self.end_headers()
        self.wfile.write(f"event: error\ndata: {message}\n\n".encode("utf-8"))
        self.wfile.flush()

    # ── DEV MODE: patch extension.ts ──
    def _save_to_extension_ts(self, rules, install):
        with open(EXTENSION_TS, "r") as f:
            content = f.read()
        new_block = self._build_ts_rules_block(rules)
        pattern = r"const XELL_TOKEN_RULES = \[.*?\];"
        match = re.search(pattern, content, re.DOTALL)
        if not match:
            return {"status": "error", "message": "Could not find XELL_TOKEN_RULES in extension.ts"}
        new_content = content[:match.start()] + new_block + content[match.end():]
        with open(EXTENSION_TS, "w") as f:
            f.write(new_content)
        return {"status": "ok", "message": "Colors saved to extension.ts! Rebuild to apply."}

    @staticmethod
    def _strip_jsonc(text):
        """Strip // line comments, /* */ block comments, and trailing commas outside JSON strings."""
        out = []
        i = 0
        n = len(text)
        in_str = False
        while i < n:
            ch = text[i]
            if in_str:
                out.append(ch)
                if ch == "\\" and i + 1 < n:
                    i += 1
                    out.append(text[i])
                elif ch == '"':
                    in_str = False
                i += 1
                continue
            if ch == '"':
                in_str = True
                out.append(ch)
                i += 1
            elif ch == "/" and i + 1 < n and text[i + 1] == "/":
                i += 2
                while i < n and text[i] not in ("\r", "\n"):
                    i += 1
            elif ch == "/" and i + 1 < n and text[i + 1] == "*":
                i += 2
                while i + 1 < n and not (text[i] == "*" and text[i + 1] == "/"):
                    i += 1
                i += 2
            else:
                out.append(ch)
                i += 1
        cleaned = "".join(out)
        # Remove trailing commas before } or ] outside strings
        return re.sub(r",(\s*[}\]])", r"\1", cleaned)

    # ── USER MODE: patch VS Code settings.json (JSONC-safe) ──
    def _save_to_vscode_settings(self, rules):
        if not VSCODE_SETTINGS:
            return {"status": "error", "message": "Could not locate VS Code settings.json on this OS."}
        tm_rules = []
        for r in rules:
            entry = {"scope": r["scope"], "settings": {"foreground": r.get("foreground", "#ffffff")}}
            fs = r.get("fontStyle", "")
            if fs:
                entry["settings"]["fontStyle"] = fs
            tm_rules.append(entry)

        data = {}
        if os.path.exists(VSCODE_SETTINGS):
            with open(VSCODE_SETTINGS, "r", encoding="utf-8") as f:
                raw = f.read().strip()
            if raw:
                try:
                    data = json.loads(self._strip_jsonc(raw))
                except Exception as e:
                    return {"status": "error", "message": f"settings.json appears malformed: {e}"}
                if not isinstance(data, dict):
                    return {"status": "error", "message": "settings.json root must be a JSON object"}

        tcc = data.get("editor.tokenColorCustomizations")
        if not isinstance(tcc, dict):
            tcc = {}
        tcc["textMateRules"] = tm_rules
        data["editor.tokenColorCustomizations"] = tcc

        os.makedirs(os.path.dirname(VSCODE_SETTINGS), exist_ok=True)
        with open(VSCODE_SETTINGS, "w", encoding="utf-8") as f:
            json.dump(data, f, indent=4)
            f.write("\n")
        return {"status": "ok",
                "message": f"Colors saved to VS Code settings!\n{VSCODE_SETTINGS}\nReload VS Code to see changes."}

    # ── Helpers ──
    def _build_ts_rules_block(self, rules):
        lines = ["const XELL_TOKEN_RULES = ["]
        for r in rules:
            parts = [f"foreground: '{r.get('foreground', '#ffffff')}'"]
            if r.get("fontStyle"):
                parts.append(f"fontStyle: '{r['fontStyle']}'")
            lines.append(f"    {{ scope: '{r['scope']}', settings: {{ {', '.join(parts)} }} }},")
        lines.append("];")
        return "\n".join(lines)

    def _sync_terminal_theme(self, rules):
        """
        Keep xell-terminal theme in sync with customizer rules.
        Always writes a user override at ~/.config/xell/terminal_colors.json,
        and mirrors to any writable installed theme file it can find.
        """
        scope_map = {}
        for r in rules:
            scope = r.get("scope", "")
            if not scope:
                continue
            scope_map[scope] = {
                "fg": r.get("foreground", "#ffffff"),
                "bold": "bold" in (r.get("fontStyle", "") or ""),
                "italic": "italic" in (r.get("fontStyle", "") or ""),
            }

        if not scope_map:
            return ""

        # Choose base theme JSON from first existing candidate.
        base_path = None
        for p in TERMINAL_THEME_CANDIDATES:
            if os.path.exists(p):
                base_path = p
                break
        if base_path is None:
            return "⚠ terminal_colors.json not found; terminal IDE theme not updated"

        try:
            with open(base_path, "r", encoding="utf-8") as f:
                theme = json.load(f)
        except Exception as e:
            return f"⚠ Failed reading terminal theme ({base_path}): {e}"

        token_colors = theme.get("token_colors", [])
        if not isinstance(token_colors, list):
            token_colors = []

        existing = {}
        for i, item in enumerate(token_colors):
            if isinstance(item, dict) and "scope" in item:
                existing[item["scope"]] = i

        # Update known scopes
        for scope, st in scope_map.items():
            if scope in existing:
                idx = existing[scope]
                token_colors[idx]["fg"] = st["fg"]
                token_colors[idx]["bold"] = st["bold"]
                token_colors[idx]["italic"] = st["italic"]
            else:
                token_colors.append({
                    "scope": scope,
                    "fg": st["fg"],
                    "bold": st["bold"],
                    "italic": st["italic"],
                })

        theme["token_colors"] = token_colors

        updated_paths = []

        # Always write local override path (works without sudo, highest user precedence).
        try:
            os.makedirs(os.path.dirname(TERMINAL_THEME_LOCAL), exist_ok=True)
            with open(TERMINAL_THEME_LOCAL, "w", encoding="utf-8") as f:
                json.dump(theme, f, indent=2)
                f.write("\n")
            updated_paths.append(TERMINAL_THEME_LOCAL)
        except Exception:
            pass

        # Mirror to any writable existing theme files.
        for p in TERMINAL_THEME_CANDIDATES:
            if p == TERMINAL_THEME_LOCAL:
                continue
            if not os.path.exists(p):
                continue
            if not os.access(p, os.W_OK):
                continue
            try:
                with open(p, "w", encoding="utf-8") as f:
                    json.dump(theme, f, indent=2)
                    f.write("\n")
                updated_paths.append(p)
            except Exception:
                pass

        if updated_paths:
            return "✅ Synced terminal IDE theme: " + ", ".join(updated_paths)
        return "⚠ Could not write terminal IDE theme files (permission/path issue)"

    def _send_json(self, data):
        body = json.dumps(data).encode("utf-8")
        self.send_response(200)
        self.send_header("Content-Type", "application/json")
        self.send_header("Access-Control-Allow-Origin", "*")
        self.send_header("Cache-Control", "no-cache, no-store, must-revalidate")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)


def main():
    port = PORT
    if "--port" in sys.argv:
        idx = sys.argv.index("--port")
        if idx + 1 < len(sys.argv):
            port = int(sys.argv[idx + 1])

    if DEV_MODE:
        mode_str = "DEV MODE  → saves to extension.ts"
        save_target = EXTENSION_TS
    else:
        mode_str = "USER MODE → saves to VS Code settings.json"
        save_target = VSCODE_SETTINGS or "(not found)"

    server = ThreadingHTTPServer(("127.0.0.1", port), CustomizerHandler)
    print(f"""
\033[1m\033[96m╔══════════════════════════════════════════════════╗
║  Xell Color Customizer                            ║
╚══════════════════════════════════════════════════╝\033[0m

  \033[96mURL:\033[0m      http://localhost:{port}
  \033[96mMode:\033[0m     {mode_str}
  \033[96mSaves to:\033[0m {save_target}
  \033[96mPress\033[0m     Ctrl+C to stop
""")

    def open_browser():
        import time; time.sleep(1)
        webbrowser.open(f"http://localhost:{port}")

    threading.Thread(target=open_browser, daemon=True).start()

    try:
        server.serve_forever()
    except KeyboardInterrupt:
        print("\n[Server] Shutting down...")
        server.shutdown()


if __name__ == "__main__":
    main()
