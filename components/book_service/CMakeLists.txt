idf_component_register(
    SRCS "book_service.cpp" "book_storage.cpp"
    INCLUDE_DIRS "include"
    REQUIRES book_text
    PRIV_REQUIRES epub_engine storage_service task_config
)

target_compile_features(${COMPONENT_LIB} PUBLIC cxx_std_17)
