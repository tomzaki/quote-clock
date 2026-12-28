import os
from pathlib import Path

# --- Configuration ---
SOURCE_DIR = Path("..")  # Folder to scan (change to Path("src") etc. if desired)
OUTPUT_FILE = Path("project_bundle.txt")

# File extensions to include
INCLUDE_EXTS = {
    ".c",
    ".h",
    ".cpp",
    ".hpp",
    ".cmake",
    ".txt",
    ".js",
    ".css",
    ".html",
    ".py",
}

# Exact filenames to always include (even without a matching extension)
INCLUDE_FILENAMES = {"CMakeLists.txt", "Makefile"}

# Folders to skip completely
EXCLUDE_DIRS = {
    "archive",
    "build",
    "scripts",
    "generated_headers",
    "lib",
    ".git",
    ".vscode",
    "node_modules",
    "__pycache__",
    "dist",
    "out",
}

# Specific files to skip (e.g., the script itself, output file, or huge generated arrays)
EXCLUDE_FILES = {
    OUTPUT_FILE.name,
    Path(__file__).name,
    "battery_icon.js",  
    "font_creep2.js",   
    "notes.h",  
    "song_mardy_bum.h",  
    "song_oot_theme.h",  
    "song_song2.h",  
    "song_wnstl.h",  
    "song_mardy_bum.h",  
    "pico_sdk_import.cmake",
    "stdio_usb_descriptors.c",
}

# Skip any single file larger than this (in KB) to avoid giant bitmap/song/quote dumps
MAX_FILE_SIZE_KB = 150


def collect_files(root: Path) -> list[Path]:
    matched = []
    for dirpath, dirnames, filenames in os.walk(root):
        # Prune excluded directories in-place so os.walk doesn't descend into them
        dirnames[:] = sorted(d for d in dirnames if d not in EXCLUDE_DIRS)

        for filename in sorted(filenames):
            if filename in EXCLUDE_FILES:
                continue

            filepath = Path(dirpath) / filename
            if (
                filepath.suffix.lower() not in INCLUDE_EXTS
                and filename not in INCLUDE_FILENAMES
            ):
                continue

            size_kb = filepath.stat().st_size / 1024
            if size_kb > MAX_FILE_SIZE_KB:
                print(
                    f"Skipping (>{MAX_FILE_SIZE_KB} KB): {filepath} ({size_kb:.1f} KB)"
                )
                continue

            matched.append(filepath)

    return matched


def build_bundle(root: Path, output: Path) -> None:
    files = collect_files(root)
    if not files:
        print("No matching files found.")
        return

    with output.open("w", encoding="utf-8", errors="replace") as out:
        # Header & file manifest for fast indexing
        out.write("# PROJECT BUNDLE\n")
        out.write(f"# Root: {root.resolve().name}\n")
        out.write(f"# Files included ({len(files)}):\n")
        for f in files:
            rel = f.relative_to(root).as_posix()
            out.write(f"#   - {rel}\n")
        out.write("\n" + "=" * 60 + "\n\n")

        # File contents
        for f in files:
            rel = f.relative_to(root).as_posix()
            content = f.read_text(encoding="utf-8", errors="replace")
            out.write(f"=== FILE: {rel} ===\n")
            out.write(content)
            if not content.endswith("\n"):
                out.write("\n")
            out.write(f"=== END FILE: {rel} ===\n\n")

    total_kb = output.stat().st_size / 1024
    print(f"Done! Bundled {len(files)} files into {output} ({total_kb:.1f} KB)")


if __name__ == "__main__":
    build_bundle(SOURCE_DIR, OUTPUT_FILE)