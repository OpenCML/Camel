// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "cache_options.h"

/**
 * @file state.h
 * @brief 调试器全局状态与任务表：单例状态（文件、verbose、日志路径）、任务注册与 target 解析。
 *
 * 设计要点：
 * - verbose/allocStepEnabled 等为“当前进程/任务”状态：父进程有任务时 getStateJson
 * 不再输出这些顶层字段，由前端按 target 调 GET /api/settings 获取。
 * - tasks 仅父进程维护；子进程 g_tasks 为空，getStateJson 输出单任务字段以兼容“隐式任务”。
 */

#include "camel/core/context/context_fwd.h"
#include "camel/core/module/userdef.h"
#include "camel/parse/parse.h"
#include "server.h"

#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace debugger {

using context_ptr_t     = camel::core::context::context_ptr_t;
using UserDefinedModule = camel::core::module::UserDefinedModule;

/// 父进程侧记录的一个子进程（任务）：id 一般为 port 字符串，供 API 的 target 解析。
struct TaskInfo {
    std::string id;
    int port = 0;
    std::string scriptPath;
    std::string taskState; /// "running" | "paused" | "completed" | "loaded" 等
};

/// 命令行解析结果，REPL 启动时据此派发 startServer/loadSource/configure/launch，避免重复解析。
struct StartupOptions {
    bool serve = false;
    int port   = 8765;
    std::string file;
    bool run     = false;
    bool verbose = false;
    std::string logFile;
    /// The module cache switches this process was started with; a worker this process spawns gets
    /// the same ones.
    camel_cli::CacheOptions cache;
};

/// 当前加载的脚本与编译/解析上下文，供 compile、run
/// 等模块使用；与“任务”无关，父进程也可持有一份用于 file 命令。
struct DebuggerState {
    std::string targetFile;
    context_ptr_t ctx;
    std::shared_ptr<UserDefinedModule> mainModule;
    std::shared_ptr<camel::parse::CamelParser> parser;
    /// Pass 列表：与 CLI 的 Run::targetFiles[1:] 一致，空时 applyPasses 使用 std::run
    std::vector<std::string> runPasses;
    /// Values for the parameters of `main`, as on the command line (`name=value`).
    std::vector<std::string> runArgs;
    /// Only the program writes to standard output: no "Running ..." / "Run completed." lines
    /// (the debug adapter forwards the output to an editor as the program's).
    bool quiet = false;
    /// The compilation in ctx/parser/mainModule succeeded and has not been run yet.
    bool compiledPending = false;

    bool hasFile() const { return !targetFile.empty(); }
};

/// 逐 pass GIR 快照条目：index 0 为 pass 管线之前的入口图（pass 为空串），index >= 1 为
/// 各 pass 的输出图；consumed 表示该快照的图被下一个 pass 消费（管线在该 pass 终止）。
struct PassGraphEntry {
    size_t index = 0;
    std::string pass;
    bool consumed = false;
    std::string dot;
    std::string gir; // Versioned whole-program GIR JSON for editor tooling.
};

/// 逐 pass GIR 快照存储：runScriptOnce 执行线程经 pass 快照钩子写入，HTTP 请求线程读取。
/// DOT 在钩子回调内立即序列化为 std::string，不持有图的指针（GC 会移动/回收）。
struct PassGraphStore {
    std::mutex mutex;
    std::vector<PassGraphEntry> entries;
};

/// 进程内单例（父/子进程各一份）。父进程不跑脚本，始终为空。
PassGraphStore &getPassGraphStore();

StartupOptions &getStartupOptions();
DebuggerState &getState();
std::string &getTaskState();
bool getVerbose();
void setVerbose(bool v);
std::string &getExePath();
void setExePath(const std::string &path);
DebuggerServer &getServer();

/// 返回当前进程的状态 JSON；父进程有任务时不包含顶层
/// verbose/allocStepEnabled/taskState，子进程或无任务时包含。
std::string getStateJson();
void setLogFilePath(const std::string &path);
const std::string &getLogFilePath();
void setSettings(bool verbose, const std::string &logFile);

bool isInterrupted();
void setInterrupted(bool v);

void registerTask(
    int port, const std::string &scriptPath, const std::string &initialState = "running");
void setTaskState(int port, const std::string &taskState);
std::vector<TaskInfo> getTasks();
/// 将 API 的 target（id 或 port 字符串）解析为端口号，空时先看前台任务再回退到单任务，用于转发。
/// 仅返回非 exited 任务的端口；exited 任务返回 0。
int resolveTargetToPort(const std::string &target);
/// 同上，但包含已退出的任务，用于返回已退出任务的缓存数据（如 log、父进程 settings）。
int getTaskPortByTargetIncludingExited(const std::string &target);

/// 主进程 CLI 前台任务：未显式指定 target 时默认作用于此任务。
std::string getForegroundTaskId();
void setForegroundTaskId(const std::string &id);

/// 父进程专用：子进程 stdout/stderr 管道内容按行追加到该任务日志缓冲，供 GET /api/log?target=
/// 返回，与父进程自身 Logger 分离。
void appendTaskLogLine(int port, const std::string &line);
/// 父进程专用：按 offset 分页读取某任务的日志行；nextOffset 为下次请求应使用的 offset。
void getTaskLogLines(int port, size_t offset, std::vector<std::string> &lines, size_t &nextOffset);

/// 事件与程序输出走两条通道：事件走 HTTP，输出走子进程的 stdout 管道。父进程读到事件时，
/// 管道里的输出可能还没被读线程处理完，只按到达顺序打印就会把输出排到事件之后。
/// 子进程在把事件交给 HTTP 之前，先把这一行写到 stdout；父进程见到编号不小于事件的标记，
/// 才知道该事件之前的输出已经全部进入任务日志。
constexpr const char *kTaskLogMarkPrefix = "\x1e" "camel-db-event:";
constexpr char kTaskLogMarkEnd          = '\x1f';

/// 标记行的完整文本（不含换行）。
std::string taskLogMark(uint64_t seq);
/// 解析一行；是标记时返回 true 并写回 seq。
bool parseTaskLogMark(const std::string &line, uint64_t &seq);
/// 父进程专用：读线程处理到标记时记下编号；同一任务只前进，不后退。
void noteTaskLogMark(int port, uint64_t seq);
uint64_t getTaskLogMark(int port);
/// 父进程专用：同一端口换了新的 worker（restart）时把标记归零，旧的编号不能替新的事件作证。
void resetTaskLogMark(int port);

} // namespace debugger
