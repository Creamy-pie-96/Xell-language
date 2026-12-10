# IDE Workspace Configuration (`.xell-ide/`)

> **Previous:** [CLI & Tools](cli.md)  
> **Next:** [Debugging](debugging.md)

---

Xell Terminal IDE uses a 3-layer JSON configuration system so personal preferences live in your user config directory while project-specific build, run, and debug settings live inside `<projectRoot>/.xell-ide/` (committed to Git or kept local).

---

## Quick Reference

| File | Location | Purpose |
|------|----------|---------|
| `settings.json` | `~/.config/xell/` or `.xell-ide/` | Editor, theme, tab size, and format-on-save overrides |
| `tasks.json` | `<projectRoot>/.xell-ide/` | Shell commands for Build (`Ctrl+Shift+B`), Run (`Ctrl+R`), and Run With (`Ctrl+Alt+R`) |
| `launch.json` | `<projectRoot>/.xell-ide/` | Debugger (`F5`) launch profiles and `preLaunchTask` |
| `extensions.json` | `<projectRoot>/.xell-ide/` | Recommended LSPs, formatters, and debug adapters for the project |

---

## 3-Layer Precedence

Settings are merged recursively from lowest priority to highest priority:

1. **Built-in Defaults:** Bundled defaults inside `assets/`.
2. **Global User Config:** `~/.config/xell/settings.json` on Linux/macOS (`%APPDATA%\xell\settings.json` on Windows).
3. **Project Workspace Config:** `<projectRoot>/.xell-ide/settings.json`.

Later layers override earlier keys while inheriting everything else. Saving any `.xell-ide/*.json` file inside the IDE reloads it immediately.

---

## Variable Expansion

All `tasks.json` and `launch.json` fields (`command`, `cwd`, `program`, `args`) support these placeholders:

| Variable | Expands to |
|----------|------------|
| `${workspaceFolder}` / `${workspaceRoot}` | Active project root directory |
| `${file}` | Full path of the currently active file |
| `${fileBasename}` | File name with extension (e.g. `main.cpp`) |
| `${fileBasenameNoExtension}` / `${fileStem}` | File name without extension (e.g. `main`) |
| `${fileDirname}` / `${fileDir}` | Directory containing the active file |
| `${fileExtname}` | File extension including `.` (e.g. `.cpp`) |
| `${tempDir}` | OS temporary directory (e.g. `/tmp` or `%TEMP%`) |

---

## `settings.json`

Controls editor behavior and theme overrides for the workspace.

```json
{
  "uiThemeId": "midnight-glass",
  "editor": {
    "tabSize": 4,
    "fontSize": 14,
    "formatOnSave": false
  }
}
```

| Field | Type | Default | Description |
|-------|------|---------|-------------|
| `uiThemeId` | `string` | `"midnight-glass"` | Active UI/syntax theme ID |
| `editor.tabSize` | `integer` | `4` | Spaces per tab for the workspace |
| `editor.fontSize` | `integer` | `14` | Editor font size in pixels |
| `editor.formatOnSave` | `boolean` | `false` | Run configured formatter on save |

---

## `tasks.json`

Defines declarative shell tasks for **Build** (`Ctrl+Shift+B`), **Run** (`Ctrl+R`), and **Run With...** (`Ctrl+Alt+R`).

```json
{
  "version": "1.0",
  "tasks": [
    {
      "label": "Build xell-terminal",
      "type": "shell",
      "command": "cmake --build build -j$(nproc)",
      "cwd": "${workspaceFolder}/xell-terminal",
      "group": "build",
      "isDefault": true
    },
    {
      "label": "Run Tests",
      "type": "shell",
      "command": "ctest --output-on-failure",
      "cwd": "${workspaceFolder}/build",
      "group": "test"
    }
  ]
}
```

| Field | Type | Required | Description |
|-------|------|----------|-------------|
| `version` | `string` | Yes | Schema version (`"1.0"`) |
| `tasks` | `array` | Yes | List of task objects |
| `tasks[].label` | `string` | Yes | Display name in **Run With...** and `preLaunchTask` |
| `tasks[].type` | `string` | No | Task runner type (`"shell"`) |
| `tasks[].command` | `string` | Yes | Shell command to execute |
| `tasks[].cwd` | `string` | No | Working directory (defaults to `${workspaceFolder}`) |
| `tasks[].group` | `string` | No | `"build"`, `"run"`, or `"test"` |
| `tasks[].isDefault` | `boolean` | No | If `true`, `Ctrl+Shift+B` (`"build"`) or `Ctrl+R` (`"run"`) runs this task automatically |

- If no `"group": "run"` task has `isDefault: true`, `Ctrl+R` automatically routes by the active file's language (`xell`, `python3`, `g++`, `node`, `go run`, `rustc`, etc.).

---

## `launch.json`

Defines debugger launch profiles used when you press `F5`.

```json
{
  "version": "1.0",
  "configurations": [
    {
      "name": "Debug xell-terminal",
      "type": "cpp",
      "request": "launch",
      "program": "${workspaceFolder}/xell-terminal/build/xell-terminal",
      "args": ["--ide"],
      "cwd": "${workspaceFolder}",
      "preLaunchTask": "Build xell-terminal"
    }
  ]
}
```

| Field | Type | Required | Description |
|-------|------|----------|-------------|
| `version` | `string` | Yes | Schema version (`"1.0"`) |
| `configurations` | `array` | Yes | List of debug configurations |
| `configurations[].name` | `string` | Yes | Profile display name |
| `configurations[].type` | `string` | Yes | Language/adapter type (`"xell"`, `"cpp"`, `"c"`, `"python"`, `"rust"`, `"go"`, `"pwa-node"`) |
| `configurations[].request` | `string` | No | `"launch"` (default) or `"attach"` |
| `configurations[].program` | `string` | Yes | Executable or script path to debug |
| `configurations[].args` | `string[]` | No | Command-line arguments passed to the target |
| `configurations[].cwd` | `string` | No | Working directory for the debugged process |
| `configurations[].preLaunchTask` | `string` | No | `label` of a task in `tasks.json` to run before launching the debugger |

---

## `extensions.json`

Lists recommended language servers, formatters, and debug adapters for contributors opening the workspace.

```json
{
  "recommendations": ["clangd", "codelldb", "clang-format"]
}
```

| Field | Type | Description |
|-------|------|-------------|
| `recommendations` | `string[]` | Recommended CLI tools / LSPs / DAPs for this project |

---

## What NOT to Do

### 1. Don't put a Xell-only task as `"group": "run"` with `"isDefault": true` in a multi-language repo

```json
{
  "label": "Run Xell",
  "command": "xell \"${file}\"",
  "group": "run",
  "isDefault": true
}
```

Setting `isDefault: true` on a `"run"` task overrides `Ctrl+R` for **all** file types (including `.py` and `.cpp`). Leave `isDefault` unset (or omit `"group": "run"`) so `Ctrl+R` routes each file by its language.

### 2. Don't hardcode machine-specific paths

Use `${workspaceFolder}`, `${file}`, and `${tempDir}` instead of `/home/<user>/...` or `/tmp/...` so `.xell-ide/` works across machines and operating systems.
