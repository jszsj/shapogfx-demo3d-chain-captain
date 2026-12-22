# main.cpp connects the application (../app/, every .cpp file there) to the
# board. Add ESP-IDF components the application's services need (esp_wifi,
# esp_http_client, ...) to PRIV_REQUIRES. A new source file is picked up by
# `idf.py reconfigure`, which build.sh and run.sh always run; plain
# `idf.py build` would silently leave it out.
idf_component_register(
    SRC_DIRS "." "../app"
    INCLUDE_DIRS "../app"
    PRIV_REQUIRES board shapo-gfx
)

# The code comes from flash through a cache of 32 KB that the two cores
# share: the scanline loop of the renderer goes to internal RAM.
idf_component_get_property(SHAPOGFX_LIB shapo-gfx COMPONENT_LIB)
target_compile_definitions(${SHAPOGFX_LIB} PRIVATE
    "SHAPOGFX3D_HOT_ATTR=__attribute__((section(\".iram1.gfx3d\")))")
