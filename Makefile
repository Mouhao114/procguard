CXX      ?= g++
CXXFLAGS ?= -std=c++17 -Wall -Wextra -Wshadow
TARGET    = procguard
SRC       = src/procguard.cpp src/http.cpp
CRASHER   = crasher
HTTP      = http_smoke
FLAKY     = flaky
DEBUG_BIN = procguard-d
REL_BIN   = procguard-r

all: $(TARGET)

$(TARGET): $(SRC) src/http.h src/status.h
	$(CXX) $(CXXFLAGS) -o $@ $(SRC)

# 测试靶子：一个会随机崩溃的进程，用来喂给 procguard
$(CRASHER): test/crasher.cpp
	$(CXX) $(CXXFLAGS) -o $@ $<

# http.cpp 的独立验靶：起一个真接口，浏览器和 curl 都能打。
# 还没接进主循环，所以单独一个目标，不影响 procguard 的构建。
#   make http-smoke && ./http_smoke   →  http://localhost:8099/
$(HTTP): src/http.cpp test/http_smoke.cpp src/http.h src/status.h
	$(CXX) $(CXXFLAGS) -o $@ src/http.cpp test/http_smoke.cpp

# 长跑靶子：活 20~120 秒再崩，用来打 "存活 60 秒重置退避" 那条分支。
# crasher 活不过 3 秒，永远走不到那里。
$(FLAKY): test/flaky.cpp
	$(CXX) $(CXXFLAGS) -o $@ $<

http-smoke: $(HTTP)

demo: $(TARGET) $(CRASHER)
	./$(TARGET) ./$(CRASHER)

# 调试版和发布版输出到独立文件名，不覆盖 $(TARGET)
# 这样 make debug 之后再敲 make，不会误以为已经编了正式版
debug: $(DEBUG_BIN)

$(DEBUG_BIN): $(SRC) src/http.h src/status.h
	$(CXX) $(CXXFLAGS) -g -O0 -o $@ $(SRC)

release: $(REL_BIN)

$(REL_BIN): $(SRC) src/http.h src/status.h
	$(CXX) $(CXXFLAGS) -O2 -DNDEBUG -o $@ $(SRC)

run: $(TARGET)
	./$(TARGET)

fmt:
	clang-format -i $(SRC) src/http.cpp test/crasher.cpp test/http_smoke.cpp

clean:
	rm -f $(TARGET) $(CRASHER) $(HTTP) $(FLAKY) $(DEBUG_BIN) $(REL_BIN) src/$(TARGET)

# 只放动作目标。crasher / http_smoke / procguard-d / procguard-r 都是真实文件，
# 放进 .PHONY 会让它们永远"过时"，每次重编，时间戳判断失效。
.PHONY: all debug release run fmt clean http-smoke demo
