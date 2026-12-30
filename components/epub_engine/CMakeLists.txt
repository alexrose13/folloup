idf_component_register(
    SRCS "book.cpp" "chapter.cpp" "inflate_rom.cpp" "layout.cpp" "markup.cpp" "reading_session.cpp" "zip_archive.cpp"
    INCLUDE_DIRS "include"
    REQUIRES book_text
    PRIV_REQUIRES esp_rom
)

target_compile_features(${COMPONENT_LIB} PUBLIC cxx_std_17)

# These loops touch every byte of a chapter, and the project builds at -Og.
target_compile_options(${COMPONENT_LIB} PRIVATE -O2)
