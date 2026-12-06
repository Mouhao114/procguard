// flaky.cpp —— 长跑靶子：先活一段时间，然后随时可能崩
//
// 和 crasher 的区别只有一个，但这个区别很要紧：
// crasher 睡 1~3 秒就动手，所以 procguard 里这条分支从来没被执行过：
//
//     if (ran > 60) delay = 1;      // 存活超过 60 秒，退避重置
//
// flaky 默认活 20~120 秒，能跨过 60 秒那条线，专门用来打这一条。
//
// 崩法都是真崩（写空指针、整数除零、栈溢出、double free），
// 不是 raise(SIGSEGV) 假装的。父进程看到的信号完全一样，
// 但用 gdb 挂上去的时候真崩有栈可回溯，假装的没有。
//
// 用法：
//   ./flaky            随机时长（20~120 秒）+ 随机死法
//   ./flaky 30         活 30 秒，随机死法
//   ./flaky 30 2       活 30 秒，第 2 种死法（要复现就用这个）
//
// 死法：
//   0  正常退出，码 0
//   1  正常退出，码 1
//   2  写空指针        → WTERMSIG 11 (SIGSEGV)
//   3  整数除零        → WTERMSIG 8  (SIGFPE)
//   4  无限递归撑爆栈  → WTERMSIG 11 (SIGSEGV)
//   5  double free     → WTERMSIG 6  (SIGABRT)
//   6  不退出          → 用来测 Ctrl+C（只能显式指定，不参与随机抽签）

#include <cstdio>
#include <cstdlib>
#include <unistd.h>

namespace {

// 这几个都加 volatile，否则 -O2 下一算就知道结果，崩不了。
// "写了不该写的代码"和"编译器把它优化没了"是两件事，
// 靶子必须保证前者真的发生在运行期。
volatile int* volatile g_null = nullptr;
volatile int g_zero = 0;

// 死法 2：往空指针写
void die_null_write() {
    std::fprintf(stderr, "[flaky %d] dying: null write\n", getpid());
    *g_null = 1;
}

// 死法 3：整数除零。x86 上是 SIGFPE，不是 SIGSEGV。
void die_div_zero() {
    std::fprintf(stderr, "[flaky %d] dying: divide by zero\n", getpid());
    volatile int r = 100 / g_zero;
    (void)r;
}

// 死法 4：无限递归。必须 noinline，否则尾调用优化会把它变成一个跳转，
// 栈永远不涨，最后变成死循环而不是崩溃。
//
// 那个 1e8 的上界是写给编译器看的：让它静态地看到一个出口，
// 否则 GCC 会报 -Winfinite-recursion。实际栈只有 8 MB，
// 4096 字节一帧撑不到两千层就爆了，永远走不到这个上界。
__attribute__((noinline)) void recurse(long depth) {
    volatile char pad[4096];
    pad[0] = static_cast<char>(depth);
    if (depth < 100000000L) {
        recurse(depth + 1);
    }
    (void)pad;
}

void die_stack_overflow() {
    std::fprintf(stderr, "[flaky %d] dying: stack overflow\n", getpid());
    recurse(0);
}

// 死法 5：double free。glibc 会检测到并主动 abort，
// 所以父进程看到的是 SIGABRT，不是 SIGSEGV。
void die_double_free() {
    std::fprintf(stderr, "[flaky %d] dying: double free\n", getpid());
    char* p = new char[16];
    delete[] p;
    delete[] p;
}

}  // namespace

int main(int argc, char* argv[]) {
    // 拿 pid 当种子：同一秒里连开好几次也能拿到不同结果
    srand(getpid());

    int life = (argc > 1) ? atoi(argv[1]) : 20 + rand() % 101;  // 默认 20~120 秒

    // 默认只在 0~5 里抽。6 是"不退出"，随机抽到会让退避测试卡死在某一轮上，
    // 而且卡住的样子和 "procguard 挂了" 一模一样，很难判断。
    // 要测 Ctrl+C 就显式写 ./flaky 30 6。
    int mode = (argc > 2) ? atoi(argv[2]) : rand() % 6;

    if (life < 0) life = 0;
    if (mode < 0 || mode > 6) mode = 0;

    // 开局把时长和死法都报出来。看日志的时候不用猜
    // "这轮为什么活了 87 秒"——它在第一行就写着。
    std::fprintf(stderr, "[flaky %d] start: life=%ds mode=%d\n", getpid(), life, mode);

    // 心跳每 10 秒一次。太密会把 procguard 自己的日志冲掉，
    // 太稀又看不出它还在跑。10 秒这个粒度刚好能数清 60 秒线在哪。
    for (int s = 0; s < life; ++s) {
        sleep(1);
        if ((s + 1) % 10 == 0 || s + 1 == life) {
            std::fprintf(stderr, "[flaky %d] alive %ds\n", getpid(), s + 1);
        }
    }

    switch (mode) {
    case 0:
        std::fprintf(stderr, "[flaky %d] exit 0\n", getpid());
        return 0;
    case 1:
        std::fprintf(stderr, "[flaky %d] exit 1\n", getpid());
        return 1;
    case 2:
        die_null_write();
        return 0;  // 到不了这行
    case 3:
        die_div_zero();
        return 0;
    case 4:
        die_stack_overflow();
        return 0;
    case 5:
        die_double_free();
        return 0;
    default:
        std::fprintf(stderr, "[flaky %d] hanging, waiting for Ctrl+C\n", getpid());
        sleep(3600);
        return 0;
    }
}
