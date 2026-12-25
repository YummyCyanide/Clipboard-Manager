# Clipboard Manager

A lightweight native Windows clipboard manager written in C++ with the Win32 API. It keeps a history of the text, images and files you copy, saved on your PC, so you can use them again.
**Author** (Made by) "Sherlock Holmes"
**Version:** 2.3.8

## Screenshots

| Main window | Filter |
| --- | --- |
| ![Main Window](Screenshots/main-window.png) | ![Filter Dropdown](Screenshots/filter.png) |

| Settings | About |
| --- | --- |
| ![Settings](Screenshots/settings.png) | ![About Window](Screenshots/about.png) |

| System Resource Uses | Dark Mode |
| --- | --- |
| ![System Resource Uses](Screenshots/system-resources.png) | ![Dark Mode](Screenshots/dark-mode.png) |

## Download from here

Go to [Release page](https://github.com/YummyCyanide/Clipboard-Manager/releases), and download from there. Put it on startup folder or any folder in your system drive.

## Features

- **History** of text, rich text, images and copied files, with search
- **Filters:** All, Text, Image, Files, Code, Link and Pinned
- **Preview** window, or hold <kbd>Space</kbd> to peek when preview is off
- **Multi-select** to work with several clips at once
- **Pin** the clips you want to keep
- **Quick paste:** step through older or newer clips with a shortcut
- **Sensitive clips:** delete private text automatically after 30 minutes
- **Save to file:** text as RTF or TXT, images as PNG or JPG
- **Simple Win + V window** as an optional replacement for the Windows clipboard history
- **Auto delete** old clips or images
- **Backup:** export and import your history
- **Themes:** Light, Dark or System
- Customizable shortcuts, history limits and start with Windows

## Default shortcuts

| Action | Shortcut |
| --- | --- |
| Open the history window | <kbd>Win</kbd> + <kbd>V</kbd>, or click the tray icon |
| Quick paste older / newer | <kbd>Ctrl</kbd> + <kbd>Shift</kbd> + <kbd>↑</kbd> / <kbd>↓</kbd> (release to paste, <kbd>Esc</kbd> cancels) |
| Change the filter | <kbd>Tab</kbd> / <kbd>Shift</kbd> + <kbd>Tab</kbd> |
| Paste | <kbd>Enter</kbd> or double-click |
| Paste as plain text | <kbd>Shift</kbd> + <kbd>Enter</kbd> |
| Copy only | <kbd>Ctrl</kbd> + <kbd>C</kbd> or middle-click |
| Select several | <kbd>Ctrl</kbd> + click, <kbd>Shift</kbd> + click or <kbd>Ctrl</kbd> + <kbd>A</kbd> |
| Pin / Unpin | <kbd>Ctrl</kbd> + <kbd>B</kbd> |
| Delete | <kbd>Del</kbd> |
| More actions | Right-click |

The open and Quick paste shortcuts can be changed in **Settings**.

## Build from source (by yourself)

You can build the app with [w64devkit](https://github.com/skeeto/w64devkit), a portable GCC toolkit that needs no installation.

### 1. Get w64devkit

1. Open the [w64devkit releases page](https://github.com/skeeto/w64devkit/releases).
2. Download `w64devkit-x64-<version>.7z.exe`.
3. Run it and extract it anywhere, for example `C:\w64devkit`.

### 2. Get the source

Clone or download this repository and extract it.

### 3. Build

**Option A: w64devkit console**

Run `C:\w64devkit\w64devkit.exe`, then go to the project folder and run the build script. Change the path to match yours:

```sh
cd "C:/path/to/project"
cmd /c build.bat
```

**Option B: Command Prompt**

Open Command Prompt in the project folder and run:

```bat
set PATH=C:\w64devkit\bin;%PATH%
build.bat
```

When it shows `Build OK`, start `Clipboard Manager.exe`. It runs in the system tray. To rebuild, close the running app from its tray menu first.

## Data and privacy

- History and settings are stored locally in `%APPDATA%\Clipboard Manager`.
- The stored history is **not encrypted**. Anyone with access to your Windows account can read it.
- Content that another app marks as excluded from clipboard history is not saved.
- **Sensitive** removes a clip after 30 minutes, but it is stored like any other clip until then.

## Project structure

| File | Purpose |
| --- | --- |
| `main.cpp` | Entry point, clipboard capture, tray menu, About window |
| `ui.h` | History window, preview and keyboard handling |
| `mini.h` | Simple Win + V window |
| `set.h` | Settings, themes and backup |
| `store.h` | History storage |
| `export.h` | Saving clips to files and dialogs |
| `surf.h` | Quick paste |
| `sens.h` | Sensitive clips |
| `kind.h` | Text, code and link detection |
| `app.rc`, `app.manifest`, `app.ico` | Windows resources |


