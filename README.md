# 给俄罗斯方块发块：C++ 算法 + Python 接口

发块算法用 C++ 实现，Python 负责在网页和 C++ 程序之间转发，网页负责游戏和演示：

```
tetris.html  ⇄  run.py  ⇄  policy.py  ⇄  dealer.exe
 网页游戏       本机服务器    转发局面       C++ 发块程序（源码 core/dealer.cpp）
```

浏览器里的网页不能直接运行本机程序，所以由 `run.py` 在本机开一个服务器接收发块请求，`policy.py` 再把局面交给常驻的 `dealer.exe`。

## 运行

需要 Python 3（推荐 3.8 或更高）和 MinGW g++（支持 C++17）。

1. 编译 C++ 发块程序：双击 `build.bat`，或在本目录运行
   `g++ -O2 -std=c++17 -o dealer.exe core/dealer.cpp core/rules.cpp`
2. 运行 `python run.py`。浏览器会打开游戏，保留启动窗口即可游玩。游戏只连接到本机，Python 部分仅使用标准库。

## 写你们的策略

发块逻辑在 `core/dealer.cpp` 的 `choosePiece` 中，目前与原示例相同：从可选块中随机选一个。修改 C++ 代码后，重新运行 `build.bat`，再重启 `run.py`。

`core/rules.h` / `core/rules.cpp` 是照搬网页的游戏规则：方块形状、碰撞、SRS 旋转踢墙、硬降、锁定消行和 T-spin 判定，坐标约定与 `tetris.html` 相同。算法需要模拟落块时直接调用它们；以后若修改网页规则，这两个文件也要同步修改。

`policy.py` 中的两个开关仍然有效：

- 默认使用随机七袋和五块预览。如果要实现“玩家刚放完，我方立即根据新局面刁难他”，把 `PREVIEW_COUNT` 设为 `0`。
- 如果还希望每步都能从七种块中任选，把 `USE_SEVEN_BAG` 设为 `False`。

首次暂存也可能触发发块，此时已锁定的棋盘没有变化。与已有暂存块交换时不会调用策略。

### Python 与 C++ 的通信格式

`policy.py` 首次发块时启动 `dealer.exe` 并保持常驻，之后每次发块写一行请求、读一行回复：

| 方向 | 格式 | 说明 |
| --- | --- | --- |
| 请求 | `DEAL <可选块> <盘面>` | 可选块如 `IJLOSTZ`；盘面为 400 个字符，40 行 × 10 列从上到下逐行排列，`.` 为空，`#` 为已锁定的块 |
| 回复 | `OK <块字母>` | 选中的方块 |
| 回复 | `ERR <原因>` | 请求格式错误等 |
| 请求 | `QUIT` | 结束程序 |

网页传给 `policy.py` 的局面 `state` 包含以下内容，需要更多信息时可以扩展请求格式：

| 输入 | 含义 |
| --- | --- |
| `state["board"][y][x]` | 40 行 × 10 列，前 20 行隐藏，后 20 行可见。0 表示空格，字母表示已锁定的块。|
| `state["remainingBag"]` | 本次允许返回的方块列表，已预告的块不会再出现在同一袋的候选中。|
| `state["active"]`、`state["next"]`、`state["hold"]` | 当前活动块、已承诺的预览序列和暂存块。|
| `state["score"]`、`state["lines"]`、`state["level"]` | 当前得分、累计消行数和等级。|

等待发块时游戏暂停下落。若 C++ 程序报错或返回不合法的形状，页面会显示错误，启动窗口保留 Python 的报错位置。若 `dealer.exe` 意外退出，下一次发块时会自动重启。

## 带到答辩电脑

复制整个项目文件夹，在装有 Python 3 的展示电脑上运行 `run.py`。`dealer.exe` 不在仓库中（由 `.gitignore` 排除），需要在展示电脑上用 `build.bat` 编译，或把已编译好的 `dealer.exe` 一起复制过去。`tetris.html`、`run.py`、`policy.py`、`dealer.exe` 需要在同一目录。

游戏原型、Python 接口、C++ 通信框架、C++ 规则移植和随机示例由 AI 辅助编写。规则资料已标在游戏源码中；提交作业时请另外注明小组实现的算法和实际使用的参考资料。
