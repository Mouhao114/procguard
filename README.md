# procguard

English | [简体中文](README.zh-CN.md)

A process supervisor: restarts the command whenever it exits, backs off exponentially between restarts, and takes down the whole process group on Ctrl+C.

Current version: v0.4

## Usage

```bash
procguard <command> [args...]      # command given on the command line
procguard -c <config>              # command read from a config file
```

```bash
./procguard ./crasher 3
./procguard /usr/bin/python3 -m http.server
./procguard -c test/demo.conf
```

With no arguments it prints usage and exits with code 1. Same for `-c` with no file path after it.

While running, a status dashboard is served at `http://127.0.0.1:8099/` (start from the repository root so `Watcher.html` can be read; the JSON endpoint is `GET /api/status`).

## Config file

```
# Lines starting with # and blank lines are ignored
command=/bin/sleep 5
max_delay=10
```

| Field | Required | Description |
|---|---|---|
| `command` | yes | Split on spaces into argv, handed to `execvp` |
| `max_delay` | no | Upper bound of the backoff in seconds, default 30, range 1–3600 |

Spaces and tabs around `=` are ignored, so `command = /bin/echo hi` equals `command=/bin/echo hi`.

`command` is split on spaces only and **does not parse quotes**. `command=/bin/echo "hello world"` therefore yields three arguments (`/bin/echo`, `"hello`, `world"`), not two.

For arguments containing spaces, or anything that needs shell features, put the logic in a script and invoke it by a path without spaces:

```
command=/bin/sh /home/user/run.sh
```

Bad input prints the line number and exits with 1:

| Message | Trigger |
|---|---|
| `line N: missing '='` | line has no equals sign |
| `line N: missing key name` | nothing before the equals sign |
| `line N: command is empty` | `command` has an empty value |
| `line N: command already defined` | `command` appears a second time |
| `line N: max_delay is not a number` | value is not an integer |
| `line N: max_delay is out of range` | integer exceeds the `int` range |
| `line N: max_delay must be >= 1` | below 1 |
| `line N: max_delay must be <= 3600` | above 3600 |

These only warn and do not abort:

- `warning: unknown key 'xxx'` — unknown field, the line is skipped
- `line N: bracket section header is not supported` — bracketed line is skipped

If the whole file is consumed without a `command`, it reports `missing required field: command` and exits with 1. **Multi-service support is planned for a future release**; bracketed section headers will only be parsed then.

## Build

Requires g++ (C++17) and make.

```bash
make          # builds ./procguard
make debug    # -g -O0, writes ./procguard-d
make release  # -O2 -DNDEBUG, writes ./procguard-r
```

## Behavior

- **Restart**: the supervised command is restarted after it exits
- **Backoff**: 1 → 2 → 4 → … capped at `max_delay`. If a child stays alive for more than 60 seconds, the backoff resets to 1s — crash loops wait longer, stable processes aren't punished
- **Shutdown**: on `SIGINT` or `SIGTERM`, sends `SIGTERM` to the child's process group, reaps it, and exits with code 0. The received signal is not forwarded verbatim; how to wrap up is decided here, not by the child

## Testing

```bash
make crasher        # build the target only
./crasher           # picks a random death at startup
./crasher 3         # forces death #3, for reproduction
make demo           # build and supervise it directly; Ctrl+C to stop
```

Six ways the target can die: exit code 0 / 1 / 3, `SIGSEGV`, `SIGABRT`, and sleeping forever.

## Known limitations

- If the command does not exist or is not executable, `execvp` fails (exit code 127). procguard treats that as a normal exit and keeps restarting with backoff — it never gives up. The only difference shows up as the exit code in the log
- No health check: a process that is stuck but not exiting (deadlock) goes unnoticed
- While running, a dashboard is served on port 8099: open `http://127.0.0.1:8099/` in a browser (the page `Watcher.html` is read from the current working directory, so start from the repository root). `GET /api/status` returns the live status snapshot (one service tracked for now, `name` is hard-coded to `service`; `cpu_pct` and `rss_kb` are still `null`)
- HTTP is handled synchronously in the main loop: a slow client can block it for up to 2 seconds (read/write timeouts), delaying child-exit detection by that much
- Logs go to stdout only — no file, no rotation. Long-running deployments have to redirect them
- Changing the config requires a restart; there is no reload
- Shutdown sends `SIGTERM` to the child process group and then blocks. No timeout, no follow-up `SIGKILL`. A child that ignores `SIGTERM` (or a grandchild stuck in the group) hangs procguard, leaving you to kill it and the leftovers by hand
- Nothing supervises procguard itself — a real deployment has to hand that to systemd
