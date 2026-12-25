# ============================================================================
# 单元/集成测试注册（Boost.UT；从 src/CMakeLists.txt 迁入，2026-09-11）
# 由顶层 option(CLF_BUILD_TESTS) 控制是否 add_subdirectory 本目录。
# 约定：
#   - 一个测试 = 一个 target = 同名 .cpp（qa_XXX → qa_XXX.cpp）
#   - 产物输出沿用顶层设定：${CMAKE_SOURCE_DIR}/bin/$<CONFIG>/
#   - 测试专用 C++20（Boost.UT 要求）；子目录作用域，不影响 src/ 的 C++17
#   - WORKING_DIRECTORY 显式固定为 ${CMAKE_BINARY_DIR}/src——与迁移前
#     add_test 位于 src/CMakeLists.txt 时的默认值完全一致（消除行为差异）
# ============================================================================

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# 一行注册一个测试：clf_add_test(<target 名> <链接库...>)
function(clf_add_test name)
    add_executable(${name} ${name}.cpp)
    # 共享测试设施头（CLFTestTempDir.hpp 等，2026-09-22 引入）
    target_include_directories(${name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    # GCC/Clang：Debug 符号（根 CMAKE_CXX_FLAGS_DEBUG 为空——手动配置无 -g，
    # 段错误取证需要行号；2026-10-13）
    if(NOT MSVC)
        target_compile_options(${name} PRIVATE -g)
    endif()
    target_link_libraries(${name} PRIVATE ${ARGN})
    add_test(NAME ${name} COMMAND ${name})
    set_tests_properties(${name} PROPERTIES WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src")
endfunction()

# —— 仅 clf_types ——
clf_add_test(qa_CLFPeriodicTimer    clf_types)
clf_add_test(qa_CLFEvents           clf_types)
clf_add_test(qa_CLFEventBus         clf_types)
clf_add_test(qa_CLFImageInput       clf_types)
clf_add_test(qa_CLFPlatform         clf_types)
clf_add_test(qa_CLFProcessRunner    clf_types)
clf_add_test(qa_CLFSessionUsage     clf_types)
clf_add_test(qa_CLFTextUtil         clf_types)

# —— clf_view（UI 显示合同 V0；只依赖 clf_types）——
clf_add_test(qa_CLFViewContract     clf_view)
clf_add_test(qa_CLFViewText         clf_view)
clf_add_test(qa_CLFUiPolicy         clf_view clf_core)
clf_add_test(qa_CLFUiProjector      clf_view clf_tui)
clf_add_test(qa_CLFActivityHub      clf_view)
clf_add_test(qa_CLFActivityText     clf_view)
clf_add_test(qa_CLFActivityPanel    clf_view)

# —— CUA 独立底层（C-low 新 target；不触共享 core/tui）——
clf_add_test(qa_CLFCuaProtocol      clf_cua)
clf_add_test(qa_CLFCuaHelperCore    clf_cua_helper_core)
clf_add_test(qa_CLFCuaClient        clf_cua)
clf_add_test(qa_CLFCuaInputPlan     clf_cua_helper_core)
if(WIN32)
    clf_add_test(qa_CLFCuaWin32Input clf_cua_helper_win32)
    clf_add_test(qa_CLFCuaWin32Capture clf_cua_helper_win32)
    clf_add_test(qa_CLFCuaTempStorage clf_cua_helper_win32)
    clf_add_test(qa_CLFCuaWin32Windows clf_cua_helper_win32)
    clf_add_test(qa_CLFCuaHelperProcess clf_cua)
    clf_add_test(qa_CLFCuaWin32Process clf_cua)
    add_dependencies(qa_CLFCuaClient CLFCuaHelper)
endif()

# —— clf_capabilities ——
clf_add_test(qa_CLFFileOps          clf_capabilities)

# —— clf_network ——
# 请求头回归（2026-11-05 DeepSeek 415 实抓：重复 Content-Type）；
# clf_network 的 OpenSSL/schannel 依赖照 qa_CLFAgentLoop 惯例显式传递
if(WIN32)
    clf_add_test(qa_CLFHttpClient   clf_network ${CLF_OPENSSL_LIBS} ws2_32 crypt32)
else()
    clf_add_test(qa_CLFHttpClient   clf_network ${CLF_OPENSSL_LIBS})
endif()

# —— clf_core ——
clf_add_test(qa_CLFToolExecutor     clf_core clf_tui)
clf_add_test(qa_CLFConsentManager   clf_core)
clf_add_test(qa_CLFConsentRouting   clf_core)
if(WIN32)
    clf_add_test(qa_CLFAskUserQuestion clf_tools clf_core clf_network ${CLF_OPENSSL_LIBS} ws2_32 crypt32)
else()
    clf_add_test(qa_CLFAskUserQuestion clf_tools clf_core clf_network ${CLF_OPENSSL_LIBS})
endif()
clf_add_test(qa_CLFToolScheduler    clf_core)
if(WIN32)
    clf_add_test(qa_CLFComputerUseManager clf_core clf_cua clf_tools clf_network ${CLF_OPENSSL_LIBS} ws2_32 crypt32)
else()
    clf_add_test(qa_CLFComputerUseManager clf_core clf_cua clf_tools clf_network ${CLF_OPENSSL_LIBS})
endif()
if(WIN32)
    add_dependencies(qa_CLFComputerUseManager CLFCuaHelper)
endif()
clf_add_test(qa_CLFRetryPolicy      clf_core)
clf_add_test(qa_CLFAsyncTaskManager clf_core)
clf_add_test(qa_CLFSubagentManager  clf_core)
clf_add_test(qa_CLFSubagentActivity clf_core clf_view)
clf_add_test(qa_CLFBackgroundActivity clf_core clf_view)
clf_add_test(qa_CLFSubagentPersistence clf_core)
clf_add_test(qa_CLFMessageCodec     clf_core)
clf_add_test(qa_CLFPasserby         clf_core)
clf_add_test(qa_CLFTodoStore        clf_core)
clf_add_test(qa_CLFSessionFileCtx   clf_core)
# W 系列引用 CLFAgentLoop（W5 端到端）→ httplib/OpenSSL 符号——显式链接
# （同 qa_CLFAgentLoop 惯例；MSVC 链接需要）
clf_add_test(qa_CLFSessionReplayer  clf_core ${CLF_OPENSSL_LIBS})
if(WIN32)
    clf_add_test(qa_CLFSessionWriter    clf_core ${CLF_OPENSSL_LIBS} ws2_32 crypt32)
    clf_add_test(qa_CLFImagePersistence clf_core ${CLF_OPENSSL_LIBS} ws2_32 crypt32)
    clf_add_test(qa_CLFBackgroundShell  clf_core clf_tools ${CLF_OPENSSL_LIBS} ws2_32 crypt32)
    clf_add_test(qa_CLFSubagentS2       clf_core clf_tools ${CLF_OPENSSL_LIBS} ws2_32 crypt32)
    clf_add_test(qa_CLFSubagentNotice   clf_core ${CLF_OPENSSL_LIBS} ws2_32 crypt32)
    clf_add_test(qa_CLFSubagentCommands clf_core clf_network clf_tui clf_tools ${CLF_OPENSSL_LIBS} ws2_32 crypt32)
else()
    clf_add_test(qa_CLFSessionWriter    clf_core ${CLF_OPENSSL_LIBS})
    clf_add_test(qa_CLFImagePersistence clf_core ${CLF_OPENSSL_LIBS})
    clf_add_test(qa_CLFBackgroundShell  clf_core clf_tools ${CLF_OPENSSL_LIBS})
    clf_add_test(qa_CLFSubagentS2       clf_core clf_tools ${CLF_OPENSSL_LIBS})
    clf_add_test(qa_CLFSubagentNotice   clf_core ${CLF_OPENSSL_LIBS})
    clf_add_test(qa_CLFSubagentCommands clf_core clf_network clf_tui clf_tools ${CLF_OPENSSL_LIBS})
endif()
clf_add_test(qa_CLFSummaryCache     clf_core)
clf_add_test(qa_CLFContextWindow    clf_core)
clf_add_test(qa_CLFSystemComponents clf_core)
clf_add_test(qa_CLFConfigLoader     clf_core)

# —— clf_tui 渲染级（ftxui 组件 + Screen）——
clf_add_test(qa_CLFInputSelection clf_tui)

# —— clf_core + clf_tui ——
clf_add_test(qa_CLFContext          clf_core clf_tui)
clf_add_test(qa_CLFProtocolAdapter  clf_core clf_tui)
clf_add_test(qa_CLFSecurityPolicy   clf_core clf_tui)
clf_add_test(qa_CLFSessionManager   clf_core clf_tui)
clf_add_test(qa_CLFStreamAccumulator clf_core clf_tui)
clf_add_test(qa_CLFHeadTail         clf_core clf_tui)
clf_add_test(qa_CLFPasteCoalescer   clf_core clf_tui)
clf_add_test(qa_CLFSelectionModel   clf_core clf_tui)
clf_add_test(qa_CLFScrollView       clf_core clf_tui)
clf_add_test(qa_CLFInputRender      clf_core clf_tui)
clf_add_test(qa_CLFInputWrap        clf_core clf_tui)
clf_add_test(qa_CLFTipsBar          clf_core clf_tui)

# —— clf_core + clf_capabilities ——
clf_add_test(qa_CLFCapabilities     clf_core clf_capabilities clf_tui)

# —— clf_tui ——
clf_add_test(qa_CLFAnsiParser       clf_tui)
clf_add_test(qa_CLFViewStore        clf_tui)
clf_add_test(qa_CLFViewRenderer     clf_tui)
clf_add_test(qa_CLFViewTerminalAdapter clf_tui)
# A5 集成用例引用 CLFAgentLoop → httplib/OpenSSL 符号——显式链接
# （MSVC Release 链接实抓 LNK2019 BIO_*，2026-10-13；照 qa_CLFAgentLoop 惯例）
if(WIN32)
    clf_add_test(qa_CLFTerminalEventAdapter clf_tui ${CLF_OPENSSL_LIBS} ws2_32 crypt32)
else()
    clf_add_test(qa_CLFTerminalEventAdapter clf_tui ${CLF_OPENSSL_LIBS})
endif()

# —— clf_tools ——
clf_add_test(qa_CLFSearchContent    clf_tools)

# —— clf_core + clf_network + clf_tui + OpenSSL ——
# （clf_network 含 httplib schannel 证书 API——Windows 另需 ws2_32/crypt32，
#   GCC 15 链接实抓 undefined Cert* 符号，2026-10-13）
if(WIN32)
    clf_add_test(qa_CLFAgentLoop  clf_core clf_network clf_tui ${CLF_OPENSSL_LIBS} ws2_32 crypt32)
    clf_add_test(qa_CLFTurnOutcome clf_core clf_network clf_tui ${CLF_OPENSSL_LIBS} ws2_32 crypt32)
    clf_add_test(qa_CLFReplBackground clf_core clf_network clf_tui clf_tools ${CLF_OPENSSL_LIBS} ws2_32 crypt32)
    clf_add_test(qa_CLFTodoPanel  clf_core clf_network clf_tui ${CLF_OPENSSL_LIBS} ws2_32 crypt32)
    clf_add_test(qa_CLFCommandDispatcher clf_core clf_network clf_tui ${CLF_OPENSSL_LIBS} ws2_32 crypt32)
else()
    clf_add_test(qa_CLFAgentLoop  clf_core clf_network clf_tui ${CLF_OPENSSL_LIBS})
    clf_add_test(qa_CLFTurnOutcome clf_core clf_network clf_tui ${CLF_OPENSSL_LIBS})
    clf_add_test(qa_CLFReplBackground clf_core clf_network clf_tui clf_tools ${CLF_OPENSSL_LIBS})
    clf_add_test(qa_CLFTodoPanel  clf_core clf_network clf_tui ${CLF_OPENSSL_LIBS})
    clf_add_test(qa_CLFCommandDispatcher clf_core clf_network clf_tui ${CLF_OPENSSL_LIBS})
endif()

# —— clf_tools + OpenSSL（Windows 另需 ws2_32/crypt32）——
if(WIN32)
    clf_add_test(qa_CLFWebFetch     clf_tools ${CLF_OPENSSL_LIBS} ws2_32 crypt32)
    clf_add_test(qa_CLFBuiltinTools clf_tools clf_core clf_network ${CLF_OPENSSL_LIBS} ws2_32 crypt32)
    clf_add_test(qa_CLFComputerUseTools clf_tools clf_core clf_network ${CLF_OPENSSL_LIBS} ws2_32 crypt32)
else()
    clf_add_test(qa_CLFWebFetch     clf_tools ${CLF_OPENSSL_LIBS})
    clf_add_test(qa_CLFBuiltinTools clf_tools clf_core clf_network ${CLF_OPENSSL_LIBS})
    clf_add_test(qa_CLFComputerUseTools clf_tools clf_core clf_network ${CLF_OPENSSL_LIBS})
endif()

# ============================================================================
# 测试插件（2.1 §4.2：测试插件 = 插件开发样板，2.2a 照此抄骨架；
# 注册内聚于 plugins/CMakeLists.txt——2.3 收尾重构同生产插件模式）
# ============================================================================
add_subdirectory(plugins)

clf_add_test(qa_CLFPluginManager clf_core)
# 插件目录绝对路径注入（多配置生成器下 $<CONFIG> 展开为实际配置）
target_compile_definitions(qa_CLFPluginManager PRIVATE
    CLF_TEST_PLUGIN_DIR="${CMAKE_SOURCE_DIR}/bin/$<CONFIG>/plugins_test")
# 测试插件头（plugins/TestPluginCommon.hpp：qa 与插件共享的第二服务接口定义）
target_include_directories(qa_CLFPluginManager PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
# 运行期依赖：测试插件 DLL 须先构建
add_dependencies(qa_CLFPluginManager
    clf_plugin_teststub
    clf_plugin_teststub_badinit
    clf_plugin_teststub_badabi
    clf_plugin_teststub_multisvc
    clf_plugin_teststub_loopA
    clf_plugin_teststub_loopB
    clf_plugin_teststub_svc1
    clf_plugin_teststub_svc2
    clf_plugin_teststub_depA
    clf_plugin_teststub_depB
    clf_plugin_teststub_nosym
)

# —— FileOps 域插件全链路（2.2a）——
clf_add_test(qa_CLFPluginFileOps clf_core clf_tools ${CLF_OPENSSL_LIBS})
target_compile_definitions(qa_CLFPluginFileOps PRIVATE
    # 生产插件目录（tools.fileops.dll）——与测试插件目录（plugins_test）隔离
    CLF_FILEOPS_PLUGIN_DIR="${CMAKE_SOURCE_DIR}/bin/$<CONFIG>/plugins")
add_dependencies(qa_CLFPluginFileOps clf_plugin_fileops)

# —— 2.3 三域插件全链路（command/search/web）——
clf_add_test(qa_CLFPluginDomains clf_core clf_tools ${CLF_OPENSSL_LIBS})
target_compile_definitions(qa_CLFPluginDomains PRIVATE
    CLF_PROD_PLUGIN_DIR="${CMAKE_SOURCE_DIR}/bin/$<CONFIG>/plugins")
add_dependencies(qa_CLFPluginDomains
    clf_plugin_command clf_plugin_search clf_plugin_web)

# 真实 Win32 CUA/helper 窗口测试共享桌面级状态（前台窗口、光标、窗口枚举）。
# 这些测试内部会断言 helper 不改变全局前台/光标；彼此并行时另一测试的可见窗口
# 可能成为前台，造成假失败（已复现：CLFCuaCapWindow_* 抢前台、光标被并发改动）。
# 用同一 RESOURCE_LOCK 串行化这些桌面敏感测试；不改变断言内容，也不影响其它纯单测并行。
if(WIN32)
    set_tests_properties(
        qa_CLFCuaClient
        qa_CLFCuaWin32Input
        qa_CLFCuaWin32Capture
        qa_CLFCuaWin32Windows
        qa_CLFCuaHelperProcess
        qa_CLFCuaWin32Process
        qa_CLFComputerUseManager
        PROPERTIES RESOURCE_LOCK clf_cua_desktop
    )
endif()
