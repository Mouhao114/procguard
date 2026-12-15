# 路线图

当前版本 v0.4

这份文件只记**已经定下来的**东西。想法和未决问题放最后，不要混进前面的版本里。

---

## 已定的设计约定

写代码之前先看这里，避免把已经讨论过的事再讨论一遍。

| 约定 | 内容 |
|---|---|
| 配置格式 | `command` 与 `program`+`arg` **互斥**，同时出现报错 |
| `arg` | 可重复，按出现顺序追加；值为空时**忽略该行**（不是报错） |
| 未知键 | 只 warning，不中止 |
| 错误信息 | 一律 `line N: ...`，带行号是这个程序最像样的部分，别丢 |
| 进程组 | 子进程 `setpgid`，父进程 `kill(-pid, SIGTERM)` 连同子孙一起收 |
| 版本号 | 功能增量用 `v0.4` / `v0.4.1`；`0.x.y` 里 y 留给补丁 |
| tag | 全部用 `git tag -a` 并写一句说明 |

---

## v0.4 — poll 接主循环 + http 接入（已完成）

**一个版本两件事，但分两步做，第一步跑通再动第二步。**

### 第一步：替换 sleep（已在 v0.3.3 完成，输出与 v0.3.2 逐字一致）

```cpp
sleep(delay)   →   poll(nullptr, 0, delay * 1000)
```

**唯一的坑**：两者被信号打断时返回值语义不同。

- `sleep` 返回**剩余的秒数**（非负），程序继续往下走
- `poll` 返回 **-1**，`errno = EINTR`

所以这一行改完必须跟着处理返回值，否则原来"睡完继续"的流程会走成错误路径。

**验收**

- 与 v0.3.2 输出逐字相同（用下面的归一化方法）
- 等待期间 Ctrl+C 立刻生效
- 退出码仍是 0

### 第二步：listen fd 进 poll（已完成 2026-12-15：运行与退避阶段都用 100ms poll 循环，期间正常响应面板）

- `http_listen()` 拿到的 fd 已经设了 `O_NONBLOCK`，直接放进 `pollfd` 数组
- **poll 返回后要遍历所有 fd**，把有 `revents` 的全部处理完，再 `waitpid(-1, WNOHANG)` 循环到返回 0
- **不能"处理完 http 就 continue"**——多个事件可能同时就绪。现在单 fd 看不出这个 bug，接上 http 后会偶发丢请求，且复现不了

**验收**

- 浏览器打开面板显示**真实服务状态**，不再是"演示数据"

---

## v0.4 评审发现（2026-12-15 晚，随后续版本一起修复）

两轮独立沙盒测试（ChatGPT / Claude）对着 v0.4 代码跑出来的问题，先记在这里，等 v0.4.1 一起排。

### 已确认的 bug

- **Ctrl+C 落在 HTTP 处理期间会漏杀子进程**：`kill(-pid, SIGTERM)` 只写在 `poll` 的 EINTR 分支里。信号若在 `http_handle()` 的阻塞 `recv()` 期间到达（或 `poll` 返回后到下一轮 `while (!g_stop)` 之间），`poll` 不会返回 EINTR，内层循环因 `!g_stop` 直接退出，清理整段被跳过：`status` 还是初始值 0，日志打印 `child exited with code 0`，退出码 0，子进程成孤儿。
  - 修法：清理挪到内层循环之后，用 `g_stop && w != pid` 判断还没回收，再 `kill(-pid, SIGTERM)` + 阻塞 `waitpid` 收尸（记得把 `w` 标成已回收，下面才会按 `WTERMSIG` 打印）；可顺手加 SIGTERM 超时后再 SIGKILL。
- **HTTP 请求行没读完**：`http_handle()` 只 `recv()` 一次；请求行被拆成两次发（`GET /api/` + `status HTTP/1.1...`）会返回 404。TCP 是字节流，应循环收/累积到 `\r\n` 或缓冲满 `kReqMax`。
- **监听地址与 README 不一致**：`http.cpp` 绑的是 `INADDR_ANY`，README 展示的是 `127.0.0.1:8099`；无鉴权，PID、重启次数等会暴露给局域网。应改 `INADDR_LOOPBACK`，远程访问做成显式配置项。

### 待定 / 取舍

- **8099 写死，bind 失败整个 procguard 退出**：守护进程因为面板端口被占而起不来，优先级反了；候选做法是降级为 warning、关掉面板继续守护。
- **运行阶段 100ms 轮询**：子进程退出最多晚 100ms 才发现，且每秒空转 10 次；候选方案 SIGCHLD + self-pipe 塞进同一个 `poll`，v0.4.x 再说。
- **`sleeping` 状态 `uptime_sec` 恒为 0**：目前是有意为之，是否改成显示"距下次重启"另说。
- **`restarts` 语义**：仍按累计实现，见下方未决问题。

### 顺手清理

- Makefile 里 http-smoke 上方"还没接进主循环"的注释已过期
- `make run` 是废目标，该删（见未决问题）
- `procguard.cpp` 缩进较乱，跑一遍 `make fmt`

---

## v0.4.1 — Service 表 + 多节头解析

纯数据结构改动，行为不变，但要造出可验证的信号。

- 抽出 `struct Service`（name / pid / restarts / uptime / last_exit_* / next_start_at）
- 解析器认出多个 `[section]`，装进表里
- **运行时仍然只跑第一个服务**
- 启动时打印一行：`发现 2 个服务：web（未启动）、db（未启动）`

**验收**：这一行打印正确；单服务行为与 v0.4 完全一致。

> 这一步最容易产生"我这一晚上干了啥"的感觉，因为行为完全不变。所以必须造出那行输出——没有可验证的信号，重构会让你怀疑自己改坏了。

---

## v0.4.2 — 多服务真正跑起来

- `waitpid(-1)` 回收任意子进程
- 按 pid 在 Service 表里**线性查找**认领（服务数是个位，别上哈希表）
- 找不到 pid 打 warning（理论上不该发生；发生了说明有别的代码在 fork）
- 每个服务记 `next_start_at`，主循环算出最近的那个，作为 `poll` 的 timeout

**timeout 的坑**：`poll` 的 timeout 是 `int` 毫秒，负数是无限等。算出的差值要 clamp 到 `[0, INT_MAX]`，否则溢出成负数 → 变成永久等 → 那个服务永远起不来。

**验收**：同时跑两个服务，各自独立退避、独立重启。

---

## v0.5 — `command` 拆 `program` + `arg`

放在 v0.4.x 之后，因为这是**配置格式的一次破坏**，最好一次破坏完。

```
# 旧
command = python3 app.py --port 8080

# 新
program = /usr/bin/python3
arg     = app.py
arg     = --port
arg     = 8080
```

**为什么值得做**：`command` 按空格切词，参数里带空格就切坏，而路径带空格很常见。多行 `arg` 是唯一能彻底删掉这个 bug、又不需要引号解析器的做法。

**四条规则**

1. `command` 和 `program` 不能同时出现
2. `command` 重复 → 报错；`arg` 重复 → 合法追加
3. 只有 `arg` 没有 `program` → 报错（这条最容易漏：`arg` 本身合法、`program` 缺失不会自然触发任何错误，程序会带着空命令去 exec）
4. `arg` 与 `program` 的顺序无关（流式解析，先缓存，最后统一组装）

---

## v1.0 的定义

不是"功能做完了"，是这三条同时成立：

1. **clone 能跑**——在干净机器上 `git clone && make && ./procguard -c test/demo.conf` 一次成功
2. **看得懂**——不注释也能顺着读下来
3. **不像半成品**——README 里没有"将在未来提供"

---

## 验收方法（复用，别再自己发明）

两版输出对比时，**pid 每次都不同**，必须先归一化：

```bash
norm() { sed -E 's/(parent|child) pid: [0-9]+/\1 pid: N/'; }

./procguard -c conf > /tmp/new.txt 2>&1
```

旧版基线：

```bash
git show HEAD~1:src/procguard.cpp > /tmp/old.cpp
g++ -std=c++17 -o /tmp/pg_old /tmp/old.cpp
```

**只归一化 pid，不要 `s/[0-9]+/N/g`**——那会把退避序列（`next start in 4s`）也抹掉，等于什么都没比。

固定跑多久：用 `timeout 9` 配 `max_delay=6`，退避 1→2→4 恰好跑完 4 轮，每次一致。

---

## 未决问题

- `restarts` 该定义成**累计次数**还是**连续重启次数**？后者才是退避的依据，但面板上用户想看的可能是前者
- 健康检查的语义：进程活着但业务死了（帧率掉到 5fps）该怎么判定？这是 systemd 给不了的能力，也是将来"为什么不用 systemd"的答案来源
- `make run` 是废目标，该删
- 面板端口被占用时：整个 procguard 退出，还是降级继续守护？
- 多服务时 `[section]` 节名与旧的无节配置如何兼容（v0.4.1 前定）

## 明确不做

- 多机 / 分布式（时间是玩具级，做不出真东西）
- 重传与协议编解码（不属于进程守护的职责）
- "AI 预测故障"这一类加戏（会把项目毁掉）
