#!/bin/env markdown

# UNICP (UNICP is not scp or in better name Remote Clipboard Utility)

> **Note:** This is a learning project, not intended for production environments.

`unicp` is a lightweight, portable C utility designed to copy files and directories' contents or absolute paths to the system clipboard. It works seamlessly in both local environments and remote sessions over SSH.

---

## Supporting Terminal Emulators (Remote/SSH)

For remote clipboard synchronization over SSH, capabilities depend on your terminal emulator's escape sequence support:

| Terminal Emulator | Text Clipboard (OSC 52) | Image/Rich Clipboard (OSC 5522) |
| :--- | :---: | :---: |
| **Kitty** | ✔️ | ✔️ |
| **Ghostty** | ✔️ | ✔️ |
| **iTerm2** | ✔️ | ❌ (OSC 1337 is display-only) |
| **WezTerm** | ✔️ | ❌ |
| **Alacritty** | ✔️ | ❌ |
| **Windows Terminal** | ✔️ | ❌ |
| **GNOME Terminal** | ✔️ | ❌ |
| **Konsole** | ✔️ | ❌ |
| **tmux** | ✔️ (with passthrough enabled) | ❌ |

---

## Additional Features

- **Robust MIME-Type Detection**:
  - Detects file types by checking their **magic bytes** (headers) and falling back to extensions.
  - Tested formats include: PNG, JPEG, GIF, WebP, BMP, PDF, SVG, HTML, and JSON.
- **Feature Gating (Text-Only Build)**:
  - Can be compiled with or without image clipboard capabilities (using `SUPPORT_IMAGE` preprocessor flag) to reduce footprint and restrict binary executions.
- **Clean Escape Sequence Interaction**:
  - Automatically consumes terminal emulator responses to OSC 5522 write sequences (using a non-blocking `poll`-based timeout), preventing escape codes from leaking back into the shell prompt/input buffer.

---

## Requirements & Dependencies

`unicp` automatically detects and uses the appropriate system tool depending on your OS and session:

| Operating System | Session Type | Tool Used |
| :--- | :--- | :--- |
| **Linux (Wayland)** | Local | `wl-copy` |
| **Linux (X11)** | Local | `xclip` or `xsel` |
| **macOS** | Local | `osascript` (for images) / `pbcopy` |
| **Windows** | Local | PowerShell (for images) / `clip` |
| **Any OS** | Remote (SSH) | Terminal Escape Sequences (OSC 52 / OSC 5522) |

---

## Build

### Build with Image Support (Default)
```bash
make
```
This produces the executable under `bin/unicp`.

### Build Text-Only Version
```bash
gcc -Wall -Wextra -O2 -Iinclude src/main.c -o bin/unicp
```

### Testing
```bash
make test
```
The test suite performs in-memory testing for MIME type checks, Base64 encoding, and environment capability checks.

---

## Usage

```bash
unicp [option] [arguments]
```

### Options
* `-f <filename>`: Copy file contents or image data.
* `-p [target]`: Copy the absolute path of the target file/directory (defaults to `.`).
* `-h, --help`: Display the usage menu.
* `-v, --version`: Show version and compiled-in capabilities.

## Roadmap / TODO

Please see the [todo.list](todo.list) file for the current project roadmap and status of features.
