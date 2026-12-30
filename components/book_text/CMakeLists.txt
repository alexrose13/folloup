idf_component_register(
    SRCS "book_text.cpp" "generated_book_fonts.cpp"
    INCLUDE_DIRS "include"
)

target_compile_features(${COMPONENT_LIB} PUBLIC cxx_std_17)

# Glyph lookup runs for every character of a chapter during pagination; the project builds at -Og.
set_source_files_properties("book_text.cpp" PROPERTIES COMPILE_OPTIONS "-O2")
