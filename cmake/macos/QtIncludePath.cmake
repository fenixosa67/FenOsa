# Qt 6.12 exports -idirafter via SHELL without quoting the SDK directory.
# Keep paths containing spaces together when CMake parses that option.
if(APPLE AND TARGET Qt6::Platform)
    get_target_property(_options Qt6::Platform INTERFACE_COMPILE_OPTIONS)
    if(_options)
        list(TRANSFORM _options REPLACE [[^SHELL:-idirafter (/.* .*/include)$]] [[SHELL:-idirafter "\1"]])
        set_property(TARGET Qt6::Platform PROPERTY INTERFACE_COMPILE_OPTIONS "${_options}")
    endif()
    unset(_options)
endif()
