# The one include a program needs, in its top CMakeLists.txt after project():
#
#   include("sdk/cmake/AstraSDK.cmake")
#   astra_add_program(MyProgram WINDOW TIER 1 SOURCES src/main.c)
#
# The build fails when the program imports anything outside its tier.
include_guard(GLOBAL)
get_filename_component(ASTRA_SDK_DIR "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
if(NOT ASTRA_TOOLCHAIN_PINNED)
    message(FATAL_ERROR "Astra SDK: configure with -DCMAKE_TOOLCHAIN_FILE=${ASTRA_SDK_DIR}/cmake/toolchain.cmake; system or MSVC compilers cannot build shipping targets")
endif()
enable_language(ASM)
enable_language(RC)
enable_language(CXX)
# Shipping C++ targets use AstraOSCxx (-nostdinc++), never llvm-mingw's bundled libc++.modules.json.
set(CMAKE_CXX_STDLIB_MODULES_JSON "")
set(CMAKE_CXX_COMPILER_IMPORT_STD "")
# CMake's default Windows libraries pull in DLLs no tier allows.
set(CMAKE_C_STANDARD_LIBRARIES "")
set(CMAKE_CXX_STANDARD_LIBRARIES "")
find_package(Python3 REQUIRED COMPONENTS Interpreter)

# Zero COFF TimeDateStamp in every compiled object (SDK, app, and source-built third-party libraries)
# so objects.json is reproducible across builds in different seconds.
add_compile_options($<$<OR:$<COMPILE_LANGUAGE:C>,$<COMPILE_LANGUAGE:CXX>,$<COMPILE_LANGUAGE:ASM>>:-mno-incremental-linker-compatible>)

set(_astra_objects_dir "${CMAKE_BINARY_DIR}/.objects")
set(_astra_objects_db "${CMAKE_BINARY_DIR}/objects.json")
set(_astra_rt_launch_arg "")
if(ASTRA_LLVM_RUNTIMES)
    set(_astra_rt_launch_arg " --runtimes-dir \"${ASTRA_LLVM_RUNTIMES}\"")
elseif(EXISTS "${ASTRA_SDK_DIR}/build/llvm-runtimes/libcxx/include")
    set(_astra_rt_launch_arg " --runtimes-dir \"${ASTRA_SDK_DIR}/build/llvm-runtimes\"")
endif()
set(_astra_launch_compile "\"${Python3_EXECUTABLE}\" -B \"${ASTRA_SDK_DIR}/tools/link_check.py\" compile --receipt-version 3 --objects-dir \"${_astra_objects_dir}\" --db \"${_astra_objects_db}\" --build-dir \"${CMAKE_BINARY_DIR}\" --source-dir \"${CMAKE_SOURCE_DIR}\" --sdk-dir \"${ASTRA_SDK_DIR}\"${_astra_rt_launch_arg} --")
set(_astra_launch_link "\"${Python3_EXECUTABLE}\" -B \"${ASTRA_SDK_DIR}/tools/link_check.py\" link --objects-dir \"${_astra_objects_dir}\" --db \"${_astra_objects_db}\" --build-dir \"${CMAKE_BINARY_DIR}\" --source-dir \"${CMAKE_SOURCE_DIR}\" --sdk-dir \"${ASTRA_SDK_DIR}\"${_astra_rt_launch_arg} --nm \"${ASTRA_PINNED_NM}\" --")

function(_astra_enforce_shipping_gates)
    get_property(_want_compile GLOBAL PROPERTY ASTRA_EXPECTED_LAUNCH_COMPILE)
    get_property(_want_link GLOBAL PROPERTY ASTRA_EXPECTED_LAUNCH_LINK)
    get_property(_glob_compile GLOBAL PROPERTY RULE_LAUNCH_COMPILE)
    get_property(_glob_link GLOBAL PROPERTY RULE_LAUNCH_LINK)
    if(NOT _glob_compile STREQUAL _want_compile)
        message(FATAL_ERROR "Astra SDK: global RULE_LAUNCH_COMPILE may not be overridden")
    endif()
    if(NOT _glob_link STREQUAL _want_link)
        message(FATAL_ERROR "Astra SDK: global RULE_LAUNCH_LINK may not be overridden")
    endif()
    get_property(_shipping GLOBAL PROPERTY ASTRA_SHIPPING_TARGETS)
    foreach(_tgt IN LISTS _shipping)
        get_target_property(_tgt_ll "${_tgt}" RULE_LAUNCH_LINK)
        if(_tgt_ll AND NOT _tgt_ll STREQUAL _want_link)
            message(FATAL_ERROR "${_tgt}: shipping targets may not override RULE_LAUNCH_LINK")
        endif()
        if(DEFINED _tgt_ll AND "${_tgt_ll}" STREQUAL "")
            message(FATAL_ERROR "${_tgt}: shipping targets may not clear RULE_LAUNCH_LINK")
        endif()
        get_target_property(_tgt_lc "${_tgt}" RULE_LAUNCH_COMPILE)
        if(_tgt_lc AND NOT _tgt_lc STREQUAL _want_compile)
            message(FATAL_ERROR "${_tgt}: shipping targets may not override RULE_LAUNCH_COMPILE")
        endif()
        if(DEFINED _tgt_lc AND "${_tgt_lc}" STREQUAL "")
            message(FATAL_ERROR "${_tgt}: shipping targets may not clear RULE_LAUNCH_COMPILE")
        endif()
        get_target_property(_tgt_dir "${_tgt}" SOURCE_DIR)
        get_property(_dir_ll DIRECTORY "${_tgt_dir}" PROPERTY RULE_LAUNCH_LINK SET)
        if(_dir_ll)
            get_property(_dir_ll_val DIRECTORY "${_tgt_dir}" PROPERTY RULE_LAUNCH_LINK)
            if(NOT _dir_ll_val STREQUAL _want_link)
                message(FATAL_ERROR "${_tgt}: directory ${_tgt_dir} may not override RULE_LAUNCH_LINK for shipping targets")
            endif()
        endif()
    endforeach()
endfunction()

get_property(_astra_in_try GLOBAL PROPERTY IN_TRY_COMPILE)
if(NOT _astra_in_try)
    set_property(GLOBAL PROPERTY ASTRA_EXPECTED_LAUNCH_COMPILE "${_astra_launch_compile}")
    set_property(GLOBAL PROPERTY ASTRA_EXPECTED_LAUNCH_LINK "${_astra_launch_link}")
    set_property(GLOBAL PROPERTY RULE_LAUNCH_COMPILE "${_astra_launch_compile}")
    set_property(GLOBAL PROPERTY RULE_LAUNCH_LINK "${_astra_launch_link}")
    cmake_language(DEFER DIRECTORY "${CMAKE_SOURCE_DIR}" CALL _astra_enforce_shipping_gates)
endif()

function(_astra_compile target)
    set_target_properties(${target} PROPERTIES C_STANDARD 23 C_STANDARD_REQUIRED ON C_EXTENSIONS ON)
    target_compile_definitions(${target} PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX WINVER=0x0A00 _WIN32_WINNT=0x0A00)
    target_compile_options(${target} PRIVATE $<$<COMPILE_LANGUAGE:C>:-ffreestanding -fno-stack-protector -ffunction-sections -fdata-sections -Wall -Wextra -Werror>
        "$<$<COMPILE_LANGUAGE:C>:-ffile-prefix-map=${CMAKE_SOURCE_DIR}=.>" "$<$<COMPILE_LANGUAGE:C>:-ffile-prefix-map=${ASTRA_SDK_DIR}=sdk>")
endfunction()

set(_astra_gen_dir "${CMAKE_BINARY_DIR}/generated")
set(_astra_private_h "${_astra_gen_dir}/astra_private.h")
set(_astra_win_lib "${_astra_gen_dir}/libastra_win.a")

if(NOT TARGET AstraOSWinImports)
    add_custom_command(
        OUTPUT "${_astra_private_h}" "${_astra_win_lib}"
        COMMAND Python3::Interpreter -B "${ASTRA_SDK_DIR}/tools/gen_imports.py"
            --tiers "${ASTRA_SDK_DIR}/abi/tiers.json"
            --header "${_astra_private_h}"
            --lib "${_astra_win_lib}"
            --dlltool "${ASTRA_PINNED_DLLTOOL}"
            --ar "${ASTRA_PINNED_AR}"
        COMMAND Python3::Interpreter -B "${ASTRA_SDK_DIR}/tools/link_check.py" record-generated
            --objects-dir "${_astra_objects_dir}"
            --db "${_astra_objects_db}"
            --build-dir "${CMAKE_BINARY_DIR}"
            --source-dir "${CMAKE_SOURCE_DIR}"
            --sdk-dir "${ASTRA_SDK_DIR}"
            --source "sdk/abi/tiers.json"
            --output "${_astra_win_lib}"
        DEPENDS
            "${ASTRA_SDK_DIR}/abi/tiers.json"
            "${ASTRA_SDK_DIR}/tools/gen_imports.py"
            "${ASTRA_SDK_DIR}/tools/tiers.py"
            "${ASTRA_SDK_DIR}/tools/link_check.py"
        COMMENT "Generating private Windows import library and header"
        VERBATIM
    )
    add_custom_target(AstraOSWinImportsGen DEPENDS "${_astra_private_h}" "${_astra_win_lib}")
    add_library(AstraOSWinImports STATIC IMPORTED GLOBAL)
    set_target_properties(AstraOSWinImports PROPERTIES IMPORTED_LOCATION "${_astra_win_lib}")
    add_dependencies(AstraOSWinImports AstraOSWinImportsGen)
endif()

if(NOT TARGET AstraSDK)
    set(_astra_sdk_win_sources
        "${ASTRA_SDK_DIR}/src/start.c"
        "${ASTRA_SDK_DIR}/src/console.c"
        "${ASTRA_SDK_DIR}/src/text.c"
        "${ASTRA_SDK_DIR}/src/file.c"
        "${ASTRA_SDK_DIR}/src/fonts.c"
        "${ASTRA_SDK_DIR}/src/window.c"
        "${ASTRA_SDK_DIR}/src/appearance.c"
        "${ASTRA_SDK_DIR}/src/pointer.c"
        "${ASTRA_SDK_DIR}/src/popup.c"
        "${ASTRA_SDK_DIR}/src/clipboard.c"
        "${ASTRA_SDK_DIR}/src/host.c"
        "${ASTRA_SDK_DIR}/src/thread.c")
    add_library(AstraSDK STATIC
        ${_astra_sdk_win_sources}
        "${ASTRA_SDK_DIR}/src/mem.c"
        "${ASTRA_SDK_DIR}/src/chkstk.S")
    target_include_directories(AstraSDK PUBLIC "${ASTRA_SDK_DIR}/include")
    target_include_directories(AstraSDK PRIVATE "${ASTRA_SDK_DIR}/ui")
    _astra_compile(AstraSDK)
    set_source_files_properties(${_astra_sdk_win_sources} PROPERTIES
        COMPILE_OPTIONS "-include;${_astra_private_h}"
        OBJECT_DEPENDS "${_astra_private_h}")
    add_dependencies(AstraSDK AstraOSWinImportsGen)
    target_link_libraries(AstraSDK PUBLIC AstraOSWinImports)
    # These functions are the library routines the compiler would otherwise call.
    set_source_files_properties("${ASTRA_SDK_DIR}/src/mem.c" PROPERTIES COMPILE_OPTIONS -fno-builtin)
    set_target_properties(AstraSDK PROPERTIES
        INTERFACE_ASTRA_PARTS "base"
        TRANSITIVE_LINK_PROPERTIES "ASTRA_PARTS")
endif()

if(NOT TARGET AstraOSParts)
    add_library(AstraOSParts STATIC EXCLUDE_FROM_ALL
        "${ASTRA_SDK_DIR}/parts/bmp/bmp.c"
        "${ASTRA_SDK_DIR}/parts/bmp/write.c"
        "${ASTRA_SDK_DIR}/parts/checksum/checksum.c"
        "${ASTRA_SDK_DIR}/parts/deflate/deflate.c"
        "${ASTRA_SDK_DIR}/parts/gif/gif.c"
        "${ASTRA_SDK_DIR}/parts/ico/read.c"
        "${ASTRA_SDK_DIR}/parts/ico/write.c"
        "${ASTRA_SDK_DIR}/parts/image/image.c"
        "${ASTRA_SDK_DIR}/parts/inflate/inflate.c"
        "${ASTRA_SDK_DIR}/parts/png/png.c"
        "${ASTRA_SDK_DIR}/parts/png/write.c"
        "${ASTRA_SDK_DIR}/parts/unicode/unicode.c"
        "${ASTRA_SDK_DIR}/parts/unicode/unicode_data.c")
    target_include_directories(AstraOSParts PUBLIC
        "${ASTRA_SDK_DIR}/parts/bmp"
        "${ASTRA_SDK_DIR}/parts/checksum"
        "${ASTRA_SDK_DIR}/parts/deflate"
        "${ASTRA_SDK_DIR}/parts/gif"
        "${ASTRA_SDK_DIR}/parts/ico"
        "${ASTRA_SDK_DIR}/parts/image"
        "${ASTRA_SDK_DIR}/parts/inflate"
        "${ASTRA_SDK_DIR}/parts/png"
        "${ASTRA_SDK_DIR}/parts/unicode")
    _astra_compile(AstraOSParts)
    # As Astra-OS compiles it: floating point does not build.
    target_compile_options(AstraOSParts PRIVATE -mno-mmx -mno-sse -mno-sse2 -mno-80387)
    set_target_properties(AstraOSParts PROPERTIES
        INTERFACE_ASTRA_PARTS "bmp;checksum;deflate;gif;ico;image;inflate;png;unicode"
        TRANSITIVE_LINK_PROPERTIES "ASTRA_PARTS")
endif()

if(NOT TARGET AstraOSCxxLibc)
    add_library(AstraOSCxxLibc STATIC EXCLUDE_FROM_ALL
        "${ASTRA_SDK_DIR}/parts/cxx/libc/alloc.c"
        "${ASTRA_SDK_DIR}/parts/cxx/libc/string.c"
        "${ASTRA_SDK_DIR}/parts/cxx/libc/math.c"
        "${ASTRA_SDK_DIR}/parts/cxx/libc/runtime.c")
    target_include_directories(AstraOSCxxLibc PUBLIC "${ASTRA_SDK_DIR}/include" "${ASTRA_SDK_DIR}/parts/cxx/libc")
    _astra_compile(AstraOSCxxLibc)
    target_compile_options(AstraOSCxxLibc PRIVATE -fno-builtin)
    set_target_properties(AstraOSCxxLibc PROPERTIES
        INTERFACE_ASTRA_PARTS "cxx"
        TRANSITIVE_LINK_PROPERTIES "ASTRA_PARTS")
endif()

if(NOT TARGET AstraOSCxxThreading)
    add_library(AstraOSCxxThreading STATIC EXCLUDE_FROM_ALL
        "${ASTRA_SDK_DIR}/parts/cxx/threading.c"
        "${ASTRA_SDK_DIR}/parts/cxx/tls.c"
        "${ASTRA_SDK_DIR}/parts/cxx/unwind.c"
        "${ASTRA_SDK_DIR}/parts/cxx/atexit.c")
    target_include_directories(AstraOSCxxThreading PUBLIC "${ASTRA_SDK_DIR}/include" "${ASTRA_SDK_DIR}/parts/cxx")
    _astra_compile(AstraOSCxxThreading)
    target_compile_options(AstraOSCxxThreading PRIVATE -fno-builtin)
    # The adapter reaches the system only through base's <astra-os/thread.h> (D07 T01 §17).
    target_link_libraries(AstraOSCxxThreading PUBLIC AstraSDK)
    set_target_properties(AstraOSCxxThreading PROPERTIES
        INTERFACE_ASTRA_PARTS "cxx"
        TRANSITIVE_LINK_PROPERTIES "ASTRA_PARTS")
endif()

if(NOT TARGET AstraOSCxx)
    set(_astra_rt "${ASTRA_LLVM_RUNTIMES}")
    if(NOT _astra_rt AND EXISTS "${ASTRA_SDK_DIR}/build/llvm-runtimes/libcxx/include")
        set(_astra_rt "${ASTRA_SDK_DIR}/build/llvm-runtimes")
    endif()
    if(_astra_rt AND EXISTS "${_astra_rt}/libcxx/include")
        set(_astra_rt_spec "${ASTRA_SDK_DIR}/parts/cxx/runtime_sources.json")
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_astra_rt_spec}")
        file(READ "${_astra_rt_spec}" _astra_rt_json)
        set(_astra_cxx_sources "")
        foreach(_comp IN ITEMS libcxx libcxxabi libunwind)
            string(JSON _comp_len LENGTH "${_astra_rt_json}" components "${_comp}")
            math(EXPR _last "${_comp_len} - 1")
            foreach(_idx RANGE 0 ${_last})
                string(JSON _rel GET "${_astra_rt_json}" components "${_comp}" ${_idx})
                list(APPEND _astra_cxx_sources "${_astra_rt}/${_rel}")
            endforeach()
        endforeach()
        string(JSON _sdk_len LENGTH "${_astra_rt_json}" sdk_sources)
        if(_sdk_len GREATER 0)
            math(EXPR _sdk_last "${_sdk_len} - 1")
            foreach(_idx RANGE 0 ${_sdk_last})
                string(JSON _rel GET "${_astra_rt_json}" sdk_sources ${_idx})
                list(APPEND _astra_cxx_sources "${ASTRA_SDK_DIR}/${_rel}")
            endforeach()
        endif()

        set(_astra_cxx_flags "")
        string(JSON _cxx_flags_len LENGTH "${_astra_rt_json}" common_cxx_flags)
        if(_cxx_flags_len GREATER 0)
            math(EXPR _cxx_flags_last "${_cxx_flags_len} - 1")
            foreach(_idx RANGE 0 ${_cxx_flags_last})
                string(JSON _fl GET "${_astra_rt_json}" common_cxx_flags ${_idx})
                list(APPEND _astra_cxx_flags "${_fl}")
            endforeach()
        endif()
        set(_astra_c_flags "")
        string(JSON _c_flags_len LENGTH "${_astra_rt_json}" common_c_flags)
        if(_c_flags_len GREATER 0)
            math(EXPR _c_flags_last "${_c_flags_len} - 1")
            foreach(_idx RANGE 0 ${_c_flags_last})
                string(JSON _fl GET "${_astra_rt_json}" common_c_flags ${_idx})
                list(APPEND _astra_c_flags "${_fl}")
            endforeach()
        endif()

        set(_astra_pub_cxx_flags "")
        string(JSON _pub_cxx_len LENGTH "${_astra_rt_json}" public_cxx_flags)
        if(_pub_cxx_len GREATER 0)
            math(EXPR _pub_cxx_last "${_pub_cxx_len} - 1")
            foreach(_idx RANGE 0 ${_pub_cxx_last})
                string(JSON _fl GET "${_astra_rt_json}" public_cxx_flags ${_idx})
                list(APPEND _astra_pub_cxx_flags "${_fl}")
            endforeach()
        endif()

        add_library(AstraOSCxx STATIC EXCLUDE_FROM_ALL ${_astra_cxx_sources})
        target_include_directories(AstraOSCxx PUBLIC
            "${ASTRA_SDK_DIR}/parts/cxx/include"
            "${ASTRA_SDK_DIR}/parts/cxx"
            "${_astra_rt}/libcxx/include")
        target_include_directories(AstraOSCxx PRIVATE
            "${_astra_rt}/libcxxabi/include"
            "${_astra_rt}/libunwind/include"
            "${_astra_rt}/libcxx/src"
            "${_astra_rt}/libcxxabi/src"
            "${_astra_rt}/libunwind/src")
        target_compile_options(AstraOSCxx PUBLIC
            "$<$<COMPILE_LANGUAGE:CXX>:${_astra_pub_cxx_flags}>")
        target_compile_options(AstraOSCxx PRIVATE
            "$<$<COMPILE_LANGUAGE:CXX>:${_astra_cxx_flags}>"
            "$<$<OR:$<COMPILE_LANGUAGE:C>,$<COMPILE_LANGUAGE:ASM>>:${_astra_c_flags}>")
        string(JSON _win_src_len LENGTH "${_astra_rt_json}" windows_sources)
        if(_win_src_len GREATER 0)
            math(EXPR _win_src_last "${_win_src_len} - 1")
            foreach(_idx RANGE 0 ${_win_src_last})
                string(JSON _rel GET "${_astra_rt_json}" windows_sources ${_idx})
                set_source_files_properties("${_astra_rt}/${_rel}" PROPERTIES
                    COMPILE_OPTIONS "-include;${_astra_private_h}"
                    OBJECT_DEPENDS "${_astra_private_h}")
            endforeach()
        endif()
        add_dependencies(AstraOSCxx AstraOSWinImportsGen)
        target_link_libraries(AstraOSCxx PUBLIC AstraOSCxxThreading AstraOSCxxLibc AstraSDK)
        set_target_properties(AstraOSCxx PROPERTIES
            INTERFACE_ASTRA_PARTS "cxx"
            TRANSITIVE_LINK_PROPERTIES "ASTRA_PARTS")
    endif()
endif()

if(NOT TARGET AstraOSUI)
    file(GLOB _ui CONFIGURE_DEPENDS "${ASTRA_SDK_DIR}/ui/*.c")
    add_library(AstraOSUI STATIC EXCLUDE_FROM_ALL ${_ui})
    target_include_directories(AstraOSUI PUBLIC "${ASTRA_SDK_DIR}/include" "${ASTRA_SDK_DIR}/ui")
    target_link_libraries(AstraOSUI PUBLIC AstraOSParts)
    _astra_compile(AstraOSUI)
    # As Astra-OS compiles it: floating point does not build.
    target_compile_options(AstraOSUI PRIVATE -mno-mmx -mno-sse -mno-sse2 -mno-80387)
    set_target_properties(AstraOSUI PROPERTIES
        INTERFACE_ASTRA_PARTS "ui"
        TRANSITIVE_LINK_PROPERTIES "ASTRA_PARTS")
    # src/fonts.c in AstraSDK calls astra_fontset_* from AstraOSUI; propagate link dependency
    # privately so consumers linking AstraSDK alone resolve <astra-os/fonts.h> cleanly.
    target_link_libraries(AstraSDK PRIVATE AstraOSUI)
endif()

if(NOT TARGET AstraOSUISimd)
    add_library(AstraOSUISimd STATIC EXCLUDE_FROM_ALL "${ASTRA_SDK_DIR}/ui/simd/draw_sse2.c")
    target_include_directories(AstraOSUISimd PUBLIC "${ASTRA_SDK_DIR}/include" "${ASTRA_SDK_DIR}/ui")
    target_link_libraries(AstraOSUISimd PUBLIC AstraOSUI)
    _astra_compile(AstraOSUISimd)
    target_compile_options(AstraOSUISimd PRIVATE -msse2)
    set_target_properties(AstraOSUISimd PROPERTIES
        INTERFACE_ASTRA_PARTS "ui"
        TRANSITIVE_LINK_PROPERTIES "ASTRA_PARTS")
endif()

if(NOT TARGET AstraOSGpu)
    add_library(AstraOSGpu STATIC EXCLUDE_FROM_ALL
        "${ASTRA_SDK_DIR}/parts/gpu/gpu.c"
        "${ASTRA_SDK_DIR}/src/gpu/gpu_win.c")
    target_include_directories(AstraOSGpu PUBLIC "${ASTRA_SDK_DIR}/include")
    _astra_compile(AstraOSGpu)
    set_source_files_properties("${ASTRA_SDK_DIR}/parts/gpu/gpu.c" PROPERTIES
        COMPILE_OPTIONS "-mno-mmx;-mno-sse;-mno-sse2;-mno-80387")
    set_source_files_properties("${ASTRA_SDK_DIR}/src/gpu/gpu_win.c" PROPERTIES
        COMPILE_OPTIONS "-include;${_astra_private_h}"
        OBJECT_DEPENDS "${_astra_private_h}")
    add_dependencies(AstraOSGpu AstraOSWinImportsGen)
    target_link_libraries(AstraOSGpu PUBLIC AstraSDK)
    set_target_properties(AstraOSGpu PROPERTIES
        INTERFACE_ASTRA_PARTS "gpu"
        TRANSITIVE_LINK_PROPERTIES "ASTRA_PARTS")
endif()

if(NOT TARGET AstraOSGpuTest)
    file(REAL_PATH "${CMAKE_SOURCE_DIR}" _astra_gpu_src_real)
    file(REAL_PATH "${ASTRA_SDK_DIR}" _astra_gpu_sdk_real)
    if(CMAKE_HOST_WIN32)
        string(TOLOWER "${_astra_gpu_src_real}" _astra_gpu_src_real)
        string(TOLOWER "${_astra_gpu_sdk_real}" _astra_gpu_sdk_real)
    endif()
    if(_astra_gpu_src_real STREQUAL _astra_gpu_sdk_real)
        add_library(AstraOSGpuTest STATIC EXCLUDE_FROM_ALL
            "${ASTRA_SDK_DIR}/parts/gpu/gpu.c"
            "${ASTRA_SDK_DIR}/src/gpu/gpu_win.c"
            "${ASTRA_SDK_DIR}/src/test_marker.c")
        target_include_directories(AstraOSGpuTest PUBLIC "${ASTRA_SDK_DIR}/include")
        target_compile_definitions(AstraOSGpuTest PRIVATE ASTRA_GPU_TEST_HOOKS=1)
        _astra_compile(AstraOSGpuTest)
        set_source_files_properties("${ASTRA_SDK_DIR}/parts/gpu/gpu.c" PROPERTIES
            COMPILE_OPTIONS "-mno-mmx;-mno-sse;-mno-sse2;-mno-80387")
        set_source_files_properties("${ASTRA_SDK_DIR}/src/gpu/gpu_win.c" PROPERTIES
            COMPILE_OPTIONS "-include;${_astra_private_h}"
            OBJECT_DEPENDS "${_astra_private_h}")
        add_dependencies(AstraOSGpuTest AstraOSWinImportsGen)
        target_link_libraries(AstraOSGpuTest PUBLIC AstraSDK)
        set_target_properties(AstraOSGpuTest PROPERTIES
            INTERFACE_ASTRA_PARTS "gpu"
            TRANSITIVE_LINK_PROPERTIES "ASTRA_PARTS")
    endif()
endif()

function(_astra_collect_dir_executables dir out_var)
    get_directory_property(_targets DIRECTORY "${dir}" BUILDSYSTEM_TARGETS)
    set(_found "")
    foreach(_t IN LISTS _targets)
        get_target_property(_type ${_t} TYPE)
        if(_type STREQUAL "EXECUTABLE")
            list(APPEND _found "${_t}")
        endif()
    endforeach()
    get_directory_property(_subdirs DIRECTORY "${dir}" SUBDIRECTORIES)
    foreach(_sub IN LISTS _subdirs)
        _astra_collect_dir_executables("${_sub}" _sub_found)
        list(APPEND _found ${_sub_found})
    endforeach()
    set(${out_var} "${_found}" PARENT_SCOPE)
endfunction()

function(_astra_emit_all_target_parts)
    _astra_collect_dir_executables("${CMAKE_SOURCE_DIR}" _exes)
    list(REMOVE_DUPLICATES _exes)
    set(_verified "")
    set(_lines "# im-parts-v1\n")
    foreach(_t IN LISTS _exes)
        get_target_property(_is_v ${_t} ASTRA_LINK_VERIFIED)
        if(_is_v)
            list(APPEND _verified "${_t}")
        endif()
    endforeach()
    string(JOIN ";" _verified_str ${_verified})
    string(APPEND _lines "# verified:${_verified_str}\n")
    foreach(_t IN LISTS _exes)
        string(APPEND _lines "${_t}=$<REMOVE_DUPLICATES:$<TARGET_PROPERTY:${_t},ASTRA_PARTS>>\n")
    endforeach()
    string(APPEND _lines "# end\n")
    if(CMAKE_CONFIGURATION_TYPES)
        set(_parts_out "${CMAKE_BINARY_DIR}/.im-parts/targets-$<CONFIG>.txt")
    else()
        set(_parts_out "${CMAKE_BINARY_DIR}/.im-parts/targets.txt")
    endif()
    file(GENERATE OUTPUT "${_parts_out}" CONTENT "${_lines}")
endfunction()

get_property(_astra_parts_deferred GLOBAL PROPERTY ASTRA_PARTS_EMIT_SCHEDULED)
if(NOT _astra_parts_deferred)
    set_property(GLOBAL PROPERTY ASTRA_PARTS_EMIT_SCHEDULED TRUE)
    cmake_language(DEFER DIRECTORY "${CMAKE_SOURCE_DIR}" CALL _astra_emit_all_target_parts)
endif()

function(_astra_check_pinned_compiler target lang actual expected)
    if(NOT CMAKE_${lang}_COMPILER_ID STREQUAL "Clang")
        message(FATAL_ERROR "${target}: shipping targets require the pinned llvm-mingw Clang ${lang} compiler, got ${CMAKE_${lang}_COMPILER_ID}")
    endif()
    _astra_normalize_compiler_path("${actual}" _cmp_actual)
    _astra_normalize_compiler_path("${expected}" _cmp_expected)
    if(NOT _cmp_actual STREQUAL _cmp_expected)
        message(FATAL_ERROR "${target}: shipping targets require the pinned llvm-mingw ${lang} compiler (${expected}), got ${actual}")
    endif()
endfunction()

function(_astra_configure_program name is_test)
    cmake_parse_arguments(arg "WINDOW;CONSOLE;UNCHECKED;CXX;GPU" "TIER" "SOURCES" ${ARGN})
    if(arg_WINDOW)
        set(subsystem windows)
        list(APPEND arg_SOURCES "${ASTRA_SDK_DIR}/src/app.rc")
        set_source_files_properties("${ASTRA_SDK_DIR}/src/app.rc" PROPERTIES
            OBJECT_DEPENDS "${ASTRA_SDK_DIR}/src/app.manifest")
    elseif(arg_CONSOLE)
        set(subsystem console)
    else()
        message(FATAL_ERROR "${name}: say WINDOW or CONSOLE")
    endif()
    if(is_test)
        file(REAL_PATH "${CMAKE_SOURCE_DIR}" _src_real)
        file(REAL_PATH "${ASTRA_SDK_DIR}" _sdk_real)
        if(CMAKE_HOST_WIN32)
            string(TOLOWER "${_src_real}" _src_real)
            string(TOLOWER "${_sdk_real}" _sdk_real)
        endif()
        if(NOT _src_real STREQUAL _sdk_real)
            message(FATAL_ERROR "${name}: astra_add_test_program is reserved for internal SDK test fixtures")
        endif()
        list(APPEND arg_SOURCES "${ASTRA_SDK_DIR}/src/test_marker.c")
    elseif(arg_UNCHECKED)
        message(FATAL_ERROR "${name}: UNCHECKED is not allowed on astra_add_program; use astra_add_test_program for internal SDK test fixtures")
    endif()
    _astra_check_pinned_compiler(${name} C "${CMAKE_C_COMPILER}" "${ASTRA_PINNED_C_COMPILER}")
    set(_has_cxx FALSE)
    set(_regular_sources "")
    set(_cxx_module_sources "")
    set(_module_exts cppm ixx ccm cxxm c++m mpp)
    foreach(_src IN LISTS arg_SOURCES)
        get_source_file_property(_src_lang "${_src}" LANGUAGE)
        cmake_path(GET _src EXTENSION LAST_ONLY _ext)
        string(REGEX REPLACE "^\\." "" _ext_no_dot "${_ext}")
        if(_src_lang STREQUAL "CXX")
            set(_has_cxx TRUE)
        elseif(NOT _src_lang OR _src_lang STREQUAL "NOTFOUND")
            if(_ext_no_dot IN_LIST CMAKE_CXX_SOURCE_FILE_EXTENSIONS)
                set(_has_cxx TRUE)
            endif()
        endif()
        if(arg_CXX AND _ext_no_dot IN_LIST _module_exts)
            list(APPEND _cxx_module_sources "${_src}")
        else()
            list(APPEND _regular_sources "${_src}")
        endif()
    endforeach()
    if(_has_cxx AND NOT arg_CXX)
        message(FATAL_ERROR "${name}: C++ sources require the CXX keyword in astra_add_program")
    endif()
    add_executable(${name} ${_regular_sources})
    if(_cxx_module_sources)
        _astra_normalize_compiler_path("${CMAKE_CXX_COMPILER_CLANG_SCAN_DEPS}" _cmp_scan_actual)
        _astra_normalize_compiler_path("${ASTRA_PINNED_SCAN_DEPS}" _cmp_scan_expected)
        if(NOT _cmp_scan_actual STREQUAL _cmp_scan_expected)
            message(FATAL_ERROR "${name}: shipping C++ modules require the pinned clang-scan-deps (${ASTRA_PINNED_SCAN_DEPS}), got ${CMAKE_CXX_COMPILER_CLANG_SCAN_DEPS}")
        endif()
        set(_cxx_module_base_dirs "")
        set(_cxx_module_abs_sources "")
        foreach(_mod IN LISTS _cxx_module_sources)
            get_filename_component(_mod_abs "${_mod}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
            file(REAL_PATH "${_mod_abs}" _mod_abs)
            get_filename_component(_mod_dir "${_mod_abs}" DIRECTORY)
            list(APPEND _cxx_module_abs_sources "${_mod_abs}")
            list(APPEND _cxx_module_base_dirs "${_mod_dir}")
        endforeach()
        list(REMOVE_DUPLICATES _cxx_module_base_dirs)
        list(SORT _cxx_module_base_dirs)
        set(_pruned_base_dirs "")
        foreach(_cand IN LISTS _cxx_module_base_dirs)
            set(_covered FALSE)
            foreach(_kept IN LISTS _pruned_base_dirs)
                cmake_path(IS_PREFIX _kept "${_cand}" NORMALIZE _is_sub)
                if(_is_sub)
                    set(_covered TRUE)
                    break()
                endif()
            endforeach()
            if(NOT _covered)
                list(APPEND _pruned_base_dirs "${_cand}")
            endif()
        endforeach()
        target_sources(${name} PRIVATE FILE_SET CXX_MODULES BASE_DIRS ${_pruned_base_dirs} FILES ${_cxx_module_abs_sources})
    endif()
    _astra_compile(${name})
    target_link_options(${name} PRIVATE -nostdlib -Wl,--entry=astra_start -Wl,--subsystem,${subsystem}
        -Wl,--gc-sections -Wl,--no-insert-timestamp -Wl,--dynamicbase -Wl,--nxcompat -Wl,--high-entropy-va -s)
    if(is_test)
        set_target_properties(${name} PROPERTIES
            RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/test"
            RULE_LAUNCH_LINK "")
        target_link_options(${name} PRIVATE -Wl,--undefined=astra_test_build_marker)
        # Retire any unmarked legacy executable left at the build root by an earlier revision.
        # Use lstat/unlink via Python so unreadable files and broken links are removed or fail closed.
        set(_legacy_paths "${CMAKE_BINARY_DIR}/${name}.exe")
        if(CMAKE_EXECUTABLE_SUFFIX AND NOT CMAKE_EXECUTABLE_SUFFIX STREQUAL ".exe")
            list(APPEND _legacy_paths "${CMAKE_BINARY_DIR}/${name}${CMAKE_EXECUTABLE_SUFFIX}")
        endif()
        foreach(_legacy_exe IN LISTS _legacy_paths)
            execute_process(
                COMMAND "${Python3_EXECUTABLE}" -B -c "import os, sys; p = sys.argv[1]; os.unlink(p) if os.path.lexists(p) else None" "${_legacy_exe}"
                RESULT_VARIABLE _legacy_rm_rc
                OUTPUT_VARIABLE _legacy_rm_out
                ERROR_VARIABLE _legacy_rm_err
            )
            if(NOT _legacy_rm_rc EQUAL 0)
                string(STRIP "${_legacy_rm_err}" _legacy_rm_err)
                message(FATAL_ERROR "${name}: could not remove legacy unmarked executable ${_legacy_exe}: ${_legacy_rm_err}")
            endif()
        endforeach()
        add_custom_command(TARGET ${name} POST_BUILD VERBATIM
            COMMAND "${CMAKE_COMMAND}" -E rm -f "${CMAKE_BINARY_DIR}/${name}$<TARGET_FILE_SUFFIX:${name}>"
            COMMAND Python3::Interpreter -B "${ASTRA_SDK_DIR}/tools/link_check.py" publish
                --objects-dir "${_astra_objects_dir}"
                --db "${_astra_objects_db}"
                --build-dir "${CMAKE_BINARY_DIR}")
    else()
        set_property(GLOBAL APPEND PROPERTY ASTRA_SHIPPING_TARGETS "${name}")
        add_custom_command(TARGET ${name} PRE_LINK VERBATIM
            COMMAND Python3::Interpreter -B "${ASTRA_SDK_DIR}/tools/link_check.py" prepare-link
                --objects-dir "${_astra_objects_dir}"
                --build-dir "${CMAKE_BINARY_DIR}"
                --output "$<TARGET_FILE:${name}>"
                --target "${name}")
        add_custom_command(TARGET ${name} POST_BUILD VERBATIM
            COMMAND Python3::Interpreter -B "${ASTRA_SDK_DIR}/tools/link_check.py" verify-link
                --objects-dir "${_astra_objects_dir}"
                --build-dir "${CMAKE_BINARY_DIR}"
                --output "$<TARGET_FILE:${name}>")
        set_property(TARGET ${name} APPEND PROPERTY LINK_DEPENDS
            "${ASTRA_SDK_DIR}/tools/link_check.py"
            "${ASTRA_SDK_DIR}/parts.json"
            "${ASTRA_SDK_DIR}/parts/cxx/runtime_sources.json")
    endif()
    set(_astra_sys_libs "")
    if(is_test)
        set(_astra_sys_libs kernel32 user32 gdi32 shell32 winmm ws2_32 bcrypt crypt32 dwmapi)
    endif()
    set(_astra_gpu_lib "")
    if(arg_GPU)
        if(is_test)
            set(_astra_gpu_lib AstraOSGpuTest)
        else()
            set(_astra_gpu_lib AstraOSGpu)
        endif()
    endif()
    if(arg_CXX)
        _astra_check_pinned_compiler(${name} CXX "${CMAKE_CXX_COMPILER}" "${ASTRA_PINNED_CXX_COMPILER}")
        if(NOT TARGET AstraOSCxx)
            message(FATAL_ERROR "${name}: CXX requires AstraOSCxx (pass -DASTRA_LLVM_RUNTIMES=<path> or run tools/bootstrap.py)")
        endif()
        set_target_properties(${name} PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF)
        target_compile_options(${name} PRIVATE
            "$<$<COMPILE_LANGUAGE:CXX>:-ffile-prefix-map=${CMAKE_SOURCE_DIR}=.>"
            "$<$<COMPILE_LANGUAGE:CXX>:-ffile-prefix-map=${ASTRA_SDK_DIR}=sdk>")
        target_link_libraries(${name} PRIVATE ${_astra_gpu_lib} AstraOSCxx AstraOSParts AstraOSUI AstraSDK ${_astra_sys_libs})
    else()
        # Catch C++ sources added later via target_sources() or generator expressions.
        target_compile_options(${name} PRIVATE
            "$<$<COMPILE_LANGUAGE:CXX>:-include>"
            "$<$<COMPILE_LANGUAGE:CXX>:${ASTRA_SDK_DIR}/cmake/require_cxx_keyword.h>")
        target_link_libraries(${name} PRIVATE ${_astra_gpu_lib} AstraOSParts AstraOSUI AstraSDK ${_astra_sys_libs})
    endif()
    if(NOT arg_UNCHECKED)
        if(NOT DEFINED arg_TIER)
            message(FATAL_ERROR "${name}: say which TIER it needs")
        endif()
        set(_check_flags "")
        if(is_test)
            list(APPEND _check_flags --allow-test-build)
        else()
            set_target_properties(${name} PROPERTIES ASTRA_LINK_VERIFIED TRUE)
            list(APPEND _check_flags --objects-dir "${CMAKE_BINARY_DIR}/.objects" --build-dir "${CMAKE_BINARY_DIR}")
        endif()
        if(CMAKE_CONFIGURATION_TYPES)
            set(_astra_parts_file "${CMAKE_BINARY_DIR}/.im-parts/targets-$<CONFIG>.txt")
        else()
            set(_astra_parts_file "${CMAKE_BINARY_DIR}/.im-parts/targets.txt")
        endif()
        add_custom_command(TARGET ${name} POST_BUILD VERBATIM
            COMMAND Python3::Interpreter "${ASTRA_SDK_DIR}/tools/check_imports.py" "$<TARGET_FILE:${name}>" --tier ${arg_TIER}
                --parts-file "${_astra_parts_file}" --target "${name}"
                --parts-json "${ASTRA_SDK_DIR}/parts.json" ${_check_flags})
        set_property(TARGET ${name} APPEND PROPERTY LINK_DEPENDS
            "${ASTRA_SDK_DIR}/abi/tiers.json" "${ASTRA_SDK_DIR}/parts.json"
            "${_astra_parts_file}"
            "${ASTRA_SDK_DIR}/tools/check_imports.py" "${ASTRA_SDK_DIR}/tools/tiers.py")
    endif()
endfunction()

function(astra_add_program name)
    _astra_configure_program(${name} FALSE ${ARGN})
endfunction()

function(astra_add_test_program name)
    _astra_configure_program(${name} TRUE ${ARGN})
endfunction()

# Compile an HLSL shader at build time into a validated DXBC C byte array and
# attach the generated source to <target> so shipping builds record its object
# in build/objects.json.
function(astra_add_shader target)
    if(NOT TARGET "${target}")
        message(FATAL_ERROR "astra_add_shader: target '${target}' does not exist")
    endif()
    cmake_parse_arguments(PARSE_ARGV 1 arg "" "SOURCE;PROFILE;SYMBOL;ENTRY" "")
    if(arg_UNPARSED_ARGUMENTS)
        message(FATAL_ERROR "astra_add_shader(${target}): unexpected arguments: ${arg_UNPARSED_ARGUMENTS}")
    endif()
    if(arg_KEYWORDS_MISSING_VALUES)
        message(FATAL_ERROR "astra_add_shader(${target}): missing value for keyword(s): ${arg_KEYWORDS_MISSING_VALUES}")
    endif()
    if(NOT DEFINED arg_SOURCE OR "${arg_SOURCE}" STREQUAL ""
            OR NOT DEFINED arg_PROFILE OR "${arg_PROFILE}" STREQUAL ""
            OR NOT DEFINED arg_SYMBOL OR "${arg_SYMBOL}" STREQUAL "")
        message(FATAL_ERROR "astra_add_shader(${target}): SOURCE, PROFILE, and SYMBOL are required")
    endif()
    if(NOT DEFINED arg_ENTRY)
        set(arg_ENTRY "main")
    elseif("${arg_ENTRY}" STREQUAL "")
        message(FATAL_ERROR "astra_add_shader(${target}): ENTRY must not be empty")
    endif()
    if(NOT arg_SYMBOL MATCHES "^[A-Za-z_][A-Za-z0-9_]*$")
        message(FATAL_ERROR "astra_add_shader(${target}): invalid C identifier SYMBOL '${arg_SYMBOL}'")
    endif()
    if(IS_ABSOLUTE "${arg_SOURCE}")
        set(_src "${arg_SOURCE}")
    else()
        set(_src "${CMAKE_CURRENT_SOURCE_DIR}/${arg_SOURCE}")
    endif()
    set(_out_dir "${CMAKE_CURRENT_BINARY_DIR}/generated/shaders/${target}")
    set(_out_c "${_out_dir}/${arg_SYMBOL}.c")
    set(_depfile "${_out_c}.d")
    set(_always "${_out_dir}/${arg_SYMBOL}.always")
    set_source_files_properties("${_always}" PROPERTIES SYMBOLIC TRUE)
    add_custom_command(
        OUTPUT "${_always}"
        COMMAND "${CMAKE_COMMAND}" -E true
    )
    add_custom_command(
        OUTPUT "${_out_c}"
        COMMAND Python3::Interpreter -B "${ASTRA_SDK_DIR}/tools/shaders.py" compile
            --input "${_src}"
            --output "${_out_c}"
            --profile "${arg_PROFILE}"
            --symbol "${arg_SYMBOL}"
            --entry "${arg_ENTRY}"
            --depfile "${_depfile}"
            --tiers "${ASTRA_SDK_DIR}/abi/tiers.json"
        DEPFILE "${_depfile}"
        DEPENDS
            "${_always}"
            "${_src}"
            "${ASTRA_SDK_DIR}/tools/shaders.py"
            "${ASTRA_SDK_DIR}/tools/vkd3d_driver.c"
            "${ASTRA_SDK_DIR}/tools/tiers.py"
            "${ASTRA_SDK_DIR}/tools/bootstrap.py"
            "${ASTRA_SDK_DIR}/abi/tiers.json"
            "${ASTRA_SDK_DIR}/toolchain.json"
        COMMENT "Compiling HLSL shader ${arg_SYMBOL} (${arg_PROFILE}:${arg_ENTRY})"
        VERBATIM
    )
    target_sources(${target} PRIVATE "${_out_c}")
endfunction()
