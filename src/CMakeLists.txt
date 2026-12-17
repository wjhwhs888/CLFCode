# ============================================================================
# clf_plugin_api — 插件 ABI 接口头（阶段 2 §3.5：唯一跨 DLL 共享头，INTERFACE
# target 统一提供；禁依赖 CLFPluginApi/ 之外任何项目头）
# ============================================================================
add_library(clf_plugin_api INTERFACE)
# include 根与既有 target 惯例一致（clf_types/clf_core 等均为 ${CMAKE_CURRENT_SOURCE_DIR} = src）
target_include_directories(clf_plugin_api INTERFACE ${CMAKE_CURRENT_SOURCE_DIR})
target_sources(clf_plugin_api INTERFACE
    ${CMAKE_CURRENT_SOURCE_DIR}/CLFPluginApi/CLFPluginApi.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/CLFPluginApi/CLFToolApi.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/CLFPluginApi/CLFFileService.hpp
)

# ============================================================================
# 插件 target 模板（阶段 2 §3.5；2.1 建立，2.2a 首个生产使用）
# 约定：一个 DLL = 一个能力域；只导出工厂 C 符号；与主程序同一编译链与运行时。
# 注意：函数定义必须先于调用（后面各插件 target 直接使用本模板）
# ============================================================================
function(clf_add_plugin TARGET_NAME OUTPUT_BASENAME)
    # 用法：clf_add_plugin(clf_plugin_fileops tools.fileops SOURCES ... LIBS ...)
    # 可选 PLUGIN_DIR <目录>：输出子目录（默认 plugins；测试插件用 plugins_test
    # 隔离——2026-09-21 实机实抓：测试插件混入生产目录致主程序加载 teststub，
    # 工具路由错乱）
    cmake_parse_arguments(ARG "" "PLUGIN_DIR" "SOURCES;LIBS" ${ARGN})
    if(NOT ARG_PLUGIN_DIR)
        set(ARG_PLUGIN_DIR "plugins")
    endif()
    add_library(${TARGET_NAME} SHARED ${ARG_SOURCES})
    target_link_libraries(${TARGET_NAME} PRIVATE clf_plugin_api ${ARG_LIBS})
    set_target_properties(${TARGET_NAME} PROPERTIES
        PREFIX ""                                              # 无 lib 前缀
        OUTPUT_NAME "${OUTPUT_BASENAME}"                       # tools.fileops.dll
        # 运行时库**不硬设**——跟随全局配置（Debug=MDd / Release=MD），与宿主/
        # clf_types 同运行时（"统一运行时"§3.5 的正确实现；2.2a 实抓：硬钉 /MD
        # 链接 clf_types 静态库报 LNK2038 RuntimeLibrary 不匹配）
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_SOURCE_DIR}/bin/$<CONFIG>/${ARG_PLUGIN_DIR}"   # .dll
        ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_SOURCE_DIR}/lib/$<CONFIG>/${ARG_PLUGIN_DIR}"   # 导入库
    )
endfunction()

# ============================================================================
# CLFTypes — 基础类型 (header-only + EventQueue, 无项目依赖)
# ============================================================================
add_library(clf_types STATIC
    CLFTypes/CLFEncoding.cpp
    CLFTypes/CLFEventBus.cpp
    CLFTypes/CLFImageInput.cpp
    CLFTypes/CLFPeriodicTimer.cpp
    CLFTypes/CLFPlatform.cpp
    CLFTypes/CLFProcessRunner.cpp
    CLFTypes/CLFTextUtil.cpp
)
target_include_directories(clf_types PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

# ============================================================================
# CLFComputerUse — CUA 独立底层（C-low：仅新目录/新 target，尚未接 core）
# ============================================================================
add_library(clf_cua STATIC
    CLFComputerUse/CLFCuaProtocol.cpp
    CLFComputerUse/CLFCuaClient.cpp
    CLFComputerUse/CLFCuaClock.cpp
)
target_link_libraries(clf_cua PUBLIC clf_types)
target_include_directories(clf_cua PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

add_library(clf_cua_helper_core STATIC
    CLFCuaHelper/CLFCuaHelperCore.cpp
    CLFCuaHelper/CLFCuaInputPlan.cpp
)
target_include_directories(clf_cua_helper_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

if(WIN32)
    add_library(clf_cua_helper_win32 STATIC
        CLFCuaHelper/CLFCuaWin32Input.cpp
        CLFCuaHelper/CLFCuaWin32Capture.cpp
        CLFCuaHelper/CLFCuaTempStorage.cpp
        CLFCuaHelper/CLFCuaWin32Windows.cpp
    )
    target_link_libraries(clf_cua_helper_win32 PUBLIC clf_cua_helper_core user32 gdiplus dwmapi bcrypt)
    target_include_directories(clf_cua_helper_win32 PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

    add_executable(CLFCuaHelper CLFCuaHelper/CLFCuaHelperMain.cpp)
    target_link_libraries(CLFCuaHelper PRIVATE clf_cua clf_cua_helper_win32)
    target_sources(clf_cua PRIVATE CLFComputerUse/CLFCuaWin32Process.cpp CLFComputerUse/CLFCuaWin32Transport.cpp)
endif()

# ============================================================================
# CLFCapabilities — 能力层雏形（C1：FileOps/Diff 归属修正，依赖 clf_types 单向）
# 阶段 2 试点时 FileOps 域迁 DLL，此目标即迁移单元
# ============================================================================
add_library(clf_capabilities STATIC
    CLFCapabilities/FileOps/CLFFileOps.cpp
    CLFCapabilities/FileOps/CLFDiff.cpp
    CLFCapabilities/FileOps/CLFFileServiceImpl.cpp
    CLFCapabilities/CLFHandlerScaffold.cpp
    CLFCapabilities/FileOps/CLFFileOpsHandlers.cpp
)
target_link_libraries(clf_capabilities PUBLIC clf_types)
target_include_directories(clf_capabilities PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

# ============================================================================
# 生产插件（阶段 2；各插件经自己的 CMakeLists 管理——2.3 收尾重构 2026-09-21：
# 新增插件 = 新目录 + 自己的 CMake + CLFPlugins/CMakeLists.txt 加一行，
# 主 CMake 不再随插件增删而改动；clf_add_plugin 模板在本文件前部，
# 子目录作用域继承父作用域函数）
# ============================================================================
add_subdirectory(CLFPlugins)

# ============================================================================
# CLFNetwork — HTTP 传输 (依赖 CLFTypes)
# ============================================================================
add_library(clf_network STATIC
    CLFNetwork/CLFHttpClient.cpp
    CLFNetwork/CLFThinkingIndicator.cpp
)
target_link_libraries(clf_network PUBLIC clf_types)
if(MINGW)
    # OpenSSL + schannel 证书 API（ws2_32/crypt32）是 clf_network 成员的固有
    # 依赖（httplib header-only 直接引用）——仅 MinGW 收窄（GCC 15 链接实抓
    # undefined BIO_*/Cert* 符号，2026-10-13）。MSVC 保持原链接组合不变——
    # 用户实抓：PUBLIC imported target 传递改变 MSVC 链接组合致 API SSL
    # 验证失败，回退（2026-10-13 用户指引）
    target_link_libraries(clf_network PUBLIC ${CLF_OPENSSL_LIBS} ws2_32 crypt32)
endif()
target_include_directories(clf_network PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(clf_network PRIVATE -Wno-error=deprecated-declarations -Wno-error=conversion-null)
endif()

# ============================================================================
# CLFView — 展示适配层（设计-UI界面信息显示优化 v1.2 §2.1）
# 只依赖 clf_types；禁止依赖 core/TUI/FTXUI。V0：CLFViewContract v1 纯类型 +
# ui 显示策略纯函数 + CLFUiProjector 骨架；富渲染在 CLFTUI 侧按分期接入。
# ============================================================================
add_library(clf_view STATIC
    CLFView/CLFActivityHub.cpp
    CLFView/CLFActivityPanel.cpp
    CLFView/CLFActivityText.cpp
    CLFView/CLFUiPolicy.cpp
    CLFView/CLFUiProjector.cpp
    CLFView/CLFSubagentNoticeView.cpp
    CLFView/CLFViewText.cpp
    CLFView/CLFUiProjector.hpp
    CLFView/CLFViewTypes.hpp
)
target_link_libraries(clf_view PUBLIC clf_types)
target_include_directories(clf_view PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

# ============================================================================
# CLFCore — Agent 核心逻辑 (依赖 CLFTypes + CLFNetwork)
# ============================================================================
add_library(clf_core STATIC
    CLFCore/CLFAgentLoop.cpp
    CLFCore/CLFArgParser.cpp
    CLFCore/CLFAsyncTaskManager.cpp
    CLFCore/CLFBackgroundShellManager.cpp
    CLFCore/CLFComputerUseClientBackend.cpp
    CLFCore/CLFComputerUseManager.cpp
    CLFCore/CLFComputerUsePrompt.cpp
    CLFCore/CLFConsentManager.cpp
    CLFCore/CLFConfigLoader.cpp
    CLFCore/CLFContext.cpp
    CLFCore/CLFFileServiceProxy.cpp
    CLFCore/CLFContextWindow.cpp
    CLFCore/CLFDangerousCommandDetector.cpp
    CLFCore/CLFLogger.cpp
    CLFCore/CLFMessageCodec.cpp
    CLFCore/CLFHostApiImpl.cpp
    CLFCore/CLFPasserby.cpp
    CLFCore/CLFPluginManager.cpp
    CLFCore/CLFProjectRulesLoader.cpp
    CLFCore/CLFProtocolAdapter.cpp
    CLFCore/CLFRetryPolicy.cpp
    CLFCore/CLFSecurityPolicy.cpp
    CLFCore/CLFSessionFileCtx.cpp
    CLFCore/CLFSessionManager.cpp
    CLFCore/CLFSessionReplayer.cpp
    CLFCore/CLFSessionWriter.cpp
    CLFCore/CLFSessionSummarizer.cpp
    CLFCore/CLFSkillLoader.cpp
    CLFCore/CLFSubagentManager.cpp
    CLFCore/CLFSubprocessRunner.cpp
    CLFCore/CLFSummaryCache.cpp
    CLFCore/CLFSystemInfoProvider.cpp
    CLFCore/CLFSystemPromptBuilder.cpp
    CLFCore/CLFTodoStore.cpp
    CLFCore/CLFToolExecutor.cpp
    CLFCore/CLFToolScheduler.cpp
)
target_link_libraries(clf_core PUBLIC clf_types clf_network clf_capabilities clf_plugin_api clf_cua)
if(WIN32)
    target_link_libraries(clf_core PUBLIC user32)
endif()
if(MINGW)
    # ${CLF_OPENSSL_LIBS}：clf_core 成员（SummaryCache/Summarizer/AgentLoop）
    # 经 httplib 直接引用 OpenSSL 符号——仅 MinGW 收窄（GNU ld 单遍解析静态库
    # 需要接口展开；MSVC link.exe 天然多遍无此问题，保持原链接组合——
    # 2026-10-13 用户指引回退）
    target_link_libraries(clf_core PUBLIC ${CLF_OPENSSL_LIBS})
endif()
target_include_directories(clf_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

# ============================================================================
# CLFTUI — 终端 UI (依赖 CLFCore + CLFNetwork)
# ============================================================================
add_library(clf_tui STATIC
    CLFTUI/CLFAnsi.cpp
    CLFTUI/CLFAnsiParser.cpp
    CLFTUI/CLFAsyncSubmit.cpp
    CLFTUI/CLFClipboard.cpp
    CLFTUI/CLFCommandDispatcher.cpp
    CLFTUI/CLFCommands.cpp
    CLFTUI/CLFConfirmBar.cpp
    CLFTUI/CLFInputHandler.cpp
    CLFTUI/CLFInputWrap.cpp
    CLFTUI/CLFPasteCoalescer.cpp
    CLFTUI/CLFRepl.cpp
    CLFTUI/CLFReplView.cpp
    CLFTUI/CLFSelectionModel.cpp
    CLFTUI/CLFScrollView.cpp
    CLFTUI/CLFTerminal.cpp
    CLFTUI/CLFTerminalEventAdapter.cpp
    CLFTUI/CLFTipsBar.cpp
    CLFTUI/CLFViewStore.cpp
    CLFTUI/CLFViewRenderer.cpp
    CLFTUI/CLFViewTerminalAdapter.cpp
)
target_link_libraries(clf_tui PUBLIC clf_core clf_view ftxui::screen ftxui::dom ftxui::component)
target_include_directories(clf_tui PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

# ============================================================================
# CLFTools — 工具实现 (依赖 CLFCore)
# ============================================================================
add_library(clf_tools STATIC
    CLFTools/CLFBuiltinTools.cpp
    CLFTools/CLFAskUserQuestionTool.cpp
    CLFTools/CLFBackgroundShellTool.cpp
    CLFTools/CLFComputerUseTools.cpp
    CLFTools/CLFCommandExec.cpp
    CLFTools/CLFCommandToolHandler.cpp
    CLFTools/CLFSearchToolHandler.cpp
    CLFTools/CLFSubagentChild.cpp
    CLFTools/CLFSubagentTool.cpp
    CLFTools/CLFWebToolHandler.cpp
    CLFTools/CLFPluginTools.cpp
    CLFTools/CLFSearchContent.cpp
    CLFTools/CLFWebFetch.cpp
)
target_link_libraries(clf_tools PUBLIC clf_core clf_capabilities)
target_include_directories(clf_tools PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

# ============================================================================
# 主程序
# ============================================================================
add_executable(CLFCode main.cpp)
target_link_libraries(CLFCode PRIVATE clf_core clf_network clf_tools clf_tui ${CLF_OPENSSL_LIBS})
if(WIN32)
    target_link_libraries(CLFCode PRIVATE ws2_32 crypt32)
endif()

# ============================================================================
# 测试（迁至 test/CMakeLists.txt 统一管理；Boost.UT，L1 单元 + L2 Mock 集成）
# 注意：必须位于全部库 target 定义之后（target_link_libraries 引用未定义
# target 会被当作 -l<name> 字符串传递给链接器）
# ============================================================================
if(CLF_BUILD_TESTS)
    add_subdirectory(test)
endif()
