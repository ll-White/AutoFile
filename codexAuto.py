import argparse
import shutil
import subprocess
import sys
import time
from datetime import datetime
from pathlib import Path


PROJECT_DIR = Path(__file__).resolve().parent
STOP_FILE = PROJECT_DIR / "stop.flag"
LOG_FILE = PROJECT_DIR / "codexAuto.log"
DEFAULT_INTERVAL_SECONDS = 10

# 这些文件不再由脚本读取后拼进 prompt。
# Codex CLI 会自动读取 AGENTS.md；AGENTS.md 中应要求 Codex 每轮读取 task.md / progress.md。
IMPORTANT_FILES = (
    "AGENTS.md",
    "task.md",
    "progress.md",
    "database.sql",
)

QUOTA_EXHAUSTED_KEYWORDS = (
    "quota",
    "insufficient_quota",
    "out of credits",
    "billing",
    "exceeded your current quota",
    "额度",
    "额度不足",
    "额度已用完",
    "额度用完",
    "配额不足",
    "配额已用完",
    "配额用完",
    "余额不足",
    "信用额度",
)


def timestamp() -> str:
    return datetime.now().strftime("%Y-%m-%d %H:%M:%S")


def log_event(message: str) -> None:
    line = f"[{timestamp()}] {message}"
    try:
        with LOG_FILE.open("a", encoding="utf-8") as log_file:
            log_file.write(line + "\n")
    except OSError as exc:
        print(f"写入日志失败: {exc}", file=sys.stderr)


def find_codex_command() -> str:
    candidates = ("codex.cmd", "codex.exe", "codex")
    for candidate in candidates:
        found = shutil.which(candidate)
        if found:
            return found

    fallback = Path(r"D:\npm\codex.cmd")
    if fallback.exists():
        return str(fallback)

    raise FileNotFoundError("未找到 codex 命令，请确认 Codex CLI 已安装并加入 PATH。")


def check_important_files(project_dir: Path) -> None:
    """只做提示，不阻止运行。

    规则文件由 Codex CLI 自己读取；脚本这里只检查一下常用文件是否存在，
    方便发现脚本放错目录的问题。
    """
    missing_files = [name for name in IMPORTANT_FILES if not (project_dir / name).exists()]
    if not missing_files:
        return

    message = "提示：当前目录缺少以下文件：" + "、".join(missing_files)
    log_event(message)
    print(message)
    print("请确认脚本是否放在项目根目录；本脚本不会主动读取这些文件，Codex 会按 AGENTS.md 规则自行读取。")


def build_prompt() -> str:
    return """请根据当前仓库根目录的 AGENTS.md 执行本轮自动开发。

重要说明：
1. Python 自动脚本不再把 Markdown 文档内容主动传入本轮 prompt。
2. 你必须从磁盘读取当前最新文件，不要依赖历史上下文或旧快照。
3. 必须严格遵守 AGENTS.md 中的所有项目规则。
4. 每轮开始前，按 AGENTS.md 要求读取 task.md、progress.md 以及必要的源代码文件。
5. progress.md 是唯一进度来源；根据其中“未完成事项”和“下一步建议”继续推进下一个未完成小阶段。
6. 修改代码前先阅读相关模块，沿用现有项目风格。
7. 执行必要的构建或测试。
8. 只有当本轮对项目功能、工程能力或阶段目标有实际推进时，才按 AGENTS.md 规则更新 progress.md。
9. 后续对话和文档记录使用中文。
10. 本轮完成后主动结束，不要继续开启下一轮。
"""


def contains_quota_error(output: str) -> bool:
    lower_output = output.lower()
    return any(keyword.lower() in lower_output for keyword in QUOTA_EXHAUSTED_KEYWORDS)


def run_one_round(codex_cmd: str, round_no: int, bypass_approvals: bool) -> int:
    check_important_files(PROJECT_DIR)

    prompt = build_prompt()
    output_file = PROJECT_DIR / ".codex-auto-last-message.md"

    command = [
        codex_cmd,
        "exec",
        "--cd",
        str(PROJECT_DIR),
        "--output-last-message",
        str(output_file),
    ]

    if bypass_approvals:
        command.append("--dangerously-bypass-approvals-and-sandbox")
    else:
        command.append("--full-auto")

    # 使用 stdin 传入简短启动指令。
    # 具体项目规则和任务内容由 Codex 根据 AGENTS.md 自行读取磁盘文件。
    command.append("-")

    start_time = time.monotonic()
    mode_text = "无审批且绕过沙箱" if bypass_approvals else "full-auto"
    log_event(f"第 {round_no} 轮开始，模式={mode_text}，工作目录={PROJECT_DIR}")

    print(f"\n[{timestamp()}] 开始第 {round_no} 轮 Codex 自动执行。")
    print(f"工作目录: {PROJECT_DIR}")
    print(f"执行模式: {mode_text}")

    process = subprocess.Popen(
        command,
        cwd=str(PROJECT_DIR),
        stdin=subprocess.PIPE,
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        text=True,
        encoding="utf-8",
        errors="replace",
    )

    assert process.stdin is not None
    assert process.stdout is not None

    process.stdin.write(prompt)
    process.stdin.close()

    collected_output = []
    for line in process.stdout:
        print(line, end="", flush=True)
        collected_output.append(line)

    return_code = process.wait()
    output_text = "".join(collected_output)
    elapsed_seconds = time.monotonic() - start_time
    log_event(f"第 {round_no} 轮结束，返回码={return_code}，耗时={elapsed_seconds:.1f}秒")
    print(f"\n[{timestamp()}] 第 {round_no} 轮结束，返回码: {return_code}")

    if contains_quota_error(output_text):
        log_event(f"第 {round_no} 轮检测到额度耗尽或余额不足，准备退出")
        print("检测到额度耗尽或余额不足，停止自动执行。")
        return 99

    return return_code


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(description="循环调用 Codex 自动继续当前项目开发。")
    parser.add_argument("--interval", type=int, default=DEFAULT_INTERVAL_SECONDS, help="每轮之间等待秒数，默认 10。")
    parser.add_argument("--max-rounds", type=int, default=0, help="最多执行轮数，0 表示无限循环。")
    parser.add_argument(
        "--full-auto",
        action="store_true",
        help="使用 Codex --full-auto。默认使用 --dangerously-bypass-approvals-and-sandbox 以实现无审批直接执行。",
    )
    parser.add_argument(
        "--stop-on-error",
        action="store_true",
        help="已废弃：为保证持续运行，Codex 非额度错误不会停止循环；仅保留参数兼容旧命令。",
    )
    return parser.parse_args()


def main() -> int:
    args = parse_args()
    log_event(
        "脚本启动，"
        f"interval={args.interval}，max_rounds={args.max_rounds}，"
        f"full_auto={args.full_auto}，stop_on_error={args.stop_on_error}"
    )

    try:
        codex_cmd = find_codex_command()
    except FileNotFoundError as exc:
        reason = str(exc)
        log_event(f"脚本退出，原因=未找到 Codex 命令，详情={reason}")
        print(reason, file=sys.stderr)
        return 1

    log_event(f"Codex 命令={codex_cmd}")
    bypass_approvals = not args.full_auto
    round_no = 0

    while True:
        if STOP_FILE.exists():
            log_event(f"脚本退出，原因=检测到停止文件 {STOP_FILE}")
            print(f"检测到 {STOP_FILE.name}，停止自动执行。")
            return 0

        if args.max_rounds and round_no >= args.max_rounds:
            log_event(f"脚本退出，原因=达到最大轮数 {args.max_rounds}")
            print(f"已达到最大轮数 {args.max_rounds}，停止自动执行。")
            return 0

        round_no += 1

        try:
            code = run_one_round(codex_cmd, round_no, bypass_approvals)
        except KeyboardInterrupt:
            log_event("脚本退出，原因=键盘中断 Ctrl+C")
            print("\n收到键盘中断，停止自动执行。")
            return 130
        except Exception as exc:
            log_event(f"第 {round_no} 轮执行异常，原因={exc}；未检测到额度耗尽，将继续循环")
            print(f"第 {round_no} 轮执行异常: {exc}", file=sys.stderr)
            code = 1

        if code == 99:
            log_event("脚本退出，原因=额度耗尽或余额不足")
            return 0

        if code != 0:
            log_event(f"第 {round_no} 轮返回非零状态码 {code}；未检测到额度耗尽，将继续循环")
            print("本轮返回非零状态码；未检测到额度耗尽，将继续下一轮重试。")

        log_event(f"第 {round_no} 轮后等待 {args.interval} 秒")
        print(f"等待 {args.interval} 秒后继续下一轮。创建 {STOP_FILE.name} 可停止循环。")
        time.sleep(max(0, args.interval))


if __name__ == "__main__":
    raise SystemExit(main())
