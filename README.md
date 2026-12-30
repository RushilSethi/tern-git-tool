# Tern

A small, native Git client (C++20, Qt 6 Widgets). It runs your installed `git`,
so your configuration, hooks and credentials all apply.

Website, downloads and guide: https://rushilsethi.github.io/tern-git-tool/

![The Timeline in Tern](site/img/timeline.webp)

## Build

macOS: `brew install qtbase cmake ninja`
Debian/Ubuntu (and Linux on a Chromebook): `sudo apt install build-essential cmake ninja-build qt6-base-dev git`

    cmake -S . -B build -G Ninja      # macOS: add -DCMAKE_PREFIX_PATH=/opt/homebrew
    cmake --build build
    ctest --test-dir build -j 4

Run `build/Tern.app/Contents/MacOS/Tern` (macOS) or `build/Tern` (Linux), with a
repository path if you like. Otherwise it reopens the last one.

## The Timeline

While Tern is open it saves your project by itself: when files change and then
settle, that moment is added to the Timeline. Pick any moment to see what
changed since, then go back to it, or bring back one file. Going back can always
be undone. "Save point" marks a moment yourself, and those are kept until you
delete them; automatic ones go after 14 days or beyond the newest 300.

Moments are commits under `refs/worktree/tern/`, beside your branch. They do not
touch the branch or what is staged, and Tern never pushes them. `git log` does
not show them, but `git log --all` does.

Not saved: files Git ignores (such as `.env` or build output), and changes made
while Tern is closed. Automatic saving pauses while a changed file is over 20 MB.

Tern saves open editors before any Git action, so Git sees your latest text.

## Keys (Cmd instead of Ctrl on macOS)

| Key | Does |
| --- | --- |
| F1 | Help |
| Ctrl+Shift+S | Make a save point |
| Ctrl+P / Ctrl+Shift+P | Go to file / all commands and branches |
| Ctrl+1 to Ctrl+4 | Files, Changes, History, Timeline |
| F7 / Shift+F7 | Next / previous change |
| Ctrl+Enter | Commit |
| Enter | Stage or unstage the selected diff lines |
| Ctrl+Shift+F | Search history |
| Ctrl+S, Ctrl+W, F5 | Save, close tab, refresh |

## Releasing

Set the version in `CMakeLists.txt`, commit, then push a matching tag such as
`v0.2.0`. GitHub builds and tests all the downloads and makes a draft release.
Try the files, then publish the draft; the website picks it up by itself.
The website is in `site/` and deploys when it changes on `main`.

## Updates

Help has "Check for updates" (`src/updater.cpp`). It reads the latest GitHub release,
checks the download against `SHA256SUMS.txt` and installs it over the running copy:
the `.deb` through apt, `Tern.app` by swapping it, and on Windows by replacing the
files that differ. Settings and save points are stored elsewhere, so they stay.
Keep the names of the release files as they are, or older copies cannot find them.

If Tern crashes, `last-run.log` in its data folder says where, and the next start
offers to copy it.

## Licence

Tern is free software under the [GNU GPL, version 3](LICENSE). Qt is used under
the GNU LGPL, version 3.
