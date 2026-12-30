#!/usr/bin/env bash
# Builds check_book on a PC and runs it on the given EPUB files. Needs g++ and zlib.
#   components/epub_engine/test/run.sh book.epub [more.epub ...]
set -euo pipefail
components="$(cd "$(dirname "$0")/../.." && pwd)"
out="${BUILD_DIR:-$(mktemp -d)}"
engine="$components/epub_engine"
ui="$components/epaper_ui"
flags=(-std=c++20 -O2 -g -Wall -Wextra -fsanitize=address,undefined -fno-sanitize-recover=all
       -I"$engine/include" -I"$components/book_text/include" -I"$ui/include" -I"$ui"
       -I"$components/design_tokens/include" -I"$components/project_assets/include"
       -I"$components/project_assets")
objects=()
for source in "$engine"/{book,chapter,layout,markup,reading_session,zip_archive}.cpp "$engine"/test/*.cpp \
              "$components"/book_text/*.cpp \
              "$ui"/{reader_page,render_utils,font_renderer,bitmap_font,generated_epaper_fonts}.cpp; do
    object="$out/$(basename "$source" .cpp).o"
    objects+=("$object")
    [[ "$object" -nt "$source" ]] || g++ "${flags[@]}" -c "$source" -o "$object" &
done
wait
g++ "${flags[@]}" "${objects[@]}" -lz -o "$out/check_book"
result=0
for book in "$@"; do
    "$out/check_book" "$book" || result=1
done
exit $result
