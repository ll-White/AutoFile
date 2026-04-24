import subprocess
import time
from pathlib import Path

PROJECT_DIR = Path(r"E:\Project\AutoFile")
STOP_FILE = PROJECT_DIR / "stop.flag"

PROMPT = """
请阅读 AGENTS.md、tasks.md、progress.md、issues.md。
继续完成下一个未完成的小阶段。

执行规则：
1. 只做 tasks.md 中下一个未完成阶段
2. 不要跳阶段
3. 修改代码后运行必要的编译或测试
4. 成功后更新 progress.md
5. 有问题写入 issues.md
6. 本阶段完成后主动退出
"""

while True:
    if STOP_FILE.exists():
        print("检测到 stop.flag，停止自动执行。")
        break

    result = subprocess.run(
        ["codex", "exec", "--full-auto", PROMPT],
        cwd=str(PROJECT_DIR),
        text=True
    )

    print("本轮完成，返回码:", result.returncode)

    time.sleep(10)