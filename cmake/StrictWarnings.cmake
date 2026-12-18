function(obd2_strict_warnings target)
    set_target_properties(${target} PROPERTIES
        CXX_STANDARD 23
        CXX_STANDARD_REQUIRED YES
        CXX_EXTENSIONS NO
    )
    target_compile_options(${target} PRIVATE
        # IDF's common target adds gnu++26 and relaxes selected warnings.
        # Override those options explicitly for first-party components.
        $<$<COMPILE_LANGUAGE:CXX>:-std=c++23>
        -Wall -Wextra -Wpedantic -Werror
        -Werror=extra -Werror=unused-function -Werror=unused-variable
        -Werror=unused-but-set-variable -Werror=deprecated-declarations
        -Wunused-parameter -Wenum-conversion
        -Wconversion -Wsign-conversion -Wsign-compare
        -Wshadow -Wdouble-promotion -Wformat=2 -Wundef
        -Wcast-align -Wcast-qual -Wnull-dereference
        -Wswitch-enum -Wswitch-default -Wimplicit-fallthrough
        -Wmissing-declarations -Wredundant-decls -Wuninitialized
        -Wunused -Wvla -Wdate-time
        $<$<COMPILE_LANGUAGE:CXX>:-Wold-style-cast>
        $<$<COMPILE_LANGUAGE:CXX>:-Woverloaded-virtual>
        $<$<COMPILE_LANGUAGE:CXX>:-Wnon-virtual-dtor>
        $<$<COMPILE_LANGUAGE:CXX>:-Wzero-as-null-pointer-constant>
        $<$<COMPILE_LANGUAGE:CXX>:-Wextra-semi>
        $<$<AND:$<COMPILE_LANGUAGE:CXX>,$<CXX_COMPILER_ID:GNU>>:-Wuseless-cast>
        $<$<CXX_COMPILER_ID:GNU>:-Wduplicated-cond>
        $<$<CXX_COMPILER_ID:GNU>:-Wduplicated-branches>
        $<$<CXX_COMPILER_ID:GNU>:-Wlogical-op>
    )
endfunction()
