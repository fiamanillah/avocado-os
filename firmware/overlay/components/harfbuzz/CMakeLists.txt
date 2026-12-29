idf_component_register(
    SRCS "src/harfbuzz.cc"
    INCLUDE_DIRS "src"
    REQUIRES espressif__freetype
)

# Keep FULL OpenType shaping for Bengali (bng2/beng), Arabic (arab), and Latin TrueType (.ttf) fonts.
# Only disable unused APIs/tables (subset, color, variable axes, draw/paint, meta, style, name, bitmap).
target_compile_definitions(${COMPONENT_LIB} PUBLIC
    HB_NO_MT
    HB_LEAN
    HB_NO_SUBSET
    HB_NO_VAR
    HB_NO_COLOR
    HB_NO_DRAW
    HB_NO_PAINT
    HB_NO_META
    HB_NO_STYLE
    HB_NO_NAME
    HB_NO_BITMAP
    HB_NO_LAYOUT_COLLECT_GLYPHS
    HB_NO_LAYOUT_RARELY_USED
    HB_NO_VERTICAL
    HB_NO_BUFFER_MESSAGE
    HB_NO_BUFFER_SERIALIZE
    HB_NO_BUFFER_VERIFY
    HB_NO_MATH
    HB_NO_METRICS
    HB_NO_OT_SHAPE_FALLBACK
    HB_NO_OT_SHAPER_MYANMAR_ZAWGYI
    HAVE_FREETYPE
    HB_HAVE_FREETYPE
)

target_compile_options(${COMPONENT_LIB} PRIVATE
    -Os
    -fno-exceptions
    -fno-rtti
    -Wno-format
    -Wno-unused-function
    -Wno-unused-variable
    -Wno-maybe-uninitialized
    -Wno-missing-field-initializers
)
