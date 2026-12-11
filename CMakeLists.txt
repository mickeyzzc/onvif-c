# onvif-c — ESP-IDF component
#
# Vendored-component friendly (no idf_component.yml needed): drop this
# tree into components/onvif-c and add "onvif-c" to main's REQUIRES.
#
# NOTE: mdns is intentionally NOT in REQUIRES — since IDF v5.x/6.x it is
# a managed component (espressif/mdns), not a built-in. When the hosting
# project declares it, the header is found and mDNS support compiles in;
# otherwise it compiles out (WS-Discovery still works).

# Performance-first feature selection (issue #31): each optional service
# can be compiled out entirely (no code, no strings, no RAM). Runtime gates
# still apply when a feature is built in. See README "Performance and
# footprint" and tools/check_size.sh.
option(ONVIF_C_ENABLE_EVENTS "Build the Pull-Point events service" ON)
option(ONVIF_C_ENABLE_WSSE "Build WS-Security UsernameToken authentication" ON)
option(ONVIF_C_ENABLE_MEDIA2 "Build the Media2 (ver20) minimal face" ON)
option(ONVIF_C_ENABLE_DISCOVERY "Build the WS-Discovery responder (+ optional mDNS)" ON)

idf_component_register(
    SRCS
        "core/onvif_xml.c"
        "core/onvif_time.c"
        "core/onvif_wsse.c"
        "core/onvif_probe.c"
        "core/onvif_events_ring.c"
        "esp_idf/onvif_c_service.c"
        "esp_idf/onvif_c_events.c"
        "esp_idf/onvif_c_discovery.c"
    INCLUDE_DIRS
        "include"
        "core"
        "esp_idf"
    REQUIRES
        esp_http_server
        lwip
        esp_hw_support    # esp_heap_caps (explicit include, PIT lesson)
    PRIV_REQUIRES
        esp_netif
)

# Optional: picked up only when the hosting project provides espressif/mdns
# (managed component since IDF v5.x/6.x); otherwise mDNS compiles out.
idf_component_optional_requires(PRIVATE mdns)

# Public so the hosting app sees the same ONVIF_C_ENABLE_* values as the
# library (the header defaults are overridden only when a feature is off).
set(ONVIF_C_FEATURE_DEFS "")
foreach(feature EVENTS WSSE MEDIA2 DISCOVERY)
    if(NOT ONVIF_C_ENABLE_${feature})
        list(APPEND ONVIF_C_FEATURE_DEFS ONVIF_C_ENABLE_${feature}=0)
    endif()
endforeach()
if(ONVIF_C_FEATURE_DEFS)
    target_compile_definitions(${COMPONENT_LIB} PUBLIC ${ONVIF_C_FEATURE_DEFS})
endif()

# Host-side golden tests compile core/*.c directly with the system cc —
# no ESP-IDF involved. Run: tests/run.sh
