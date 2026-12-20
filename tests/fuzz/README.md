# Fuzzletest

`tests/fuzz/` 提供两层测试：

1. **GTests（`rookie_rhi_tests`）**
   - `RandomSeedsStayStable`：多个确定性种子驱动完整 ABI 状态机（随机操作 + 结构化成功路径）。
   - `ArbitraryByteStreamsDoNotCrash`：把任意字节流当 libFuzzer 输入喂给同一状态机，覆盖截断/短输入。
   - `EveryOpcodeWithAdversarialPatterns`：逐一对每个 opcode 注入全 0 / 全 0xFF / 周期字节模式。
   - `MutatedCorpusStreams`：随机字节流 + 字节翻转变异。
   - `CrossDeviceHandlesAreRejected`：跨设备句柄、错类型句柄、过期时间线引用都必须显式失败且不破坏原对象。

2. **独立 runner（`rookie_rhi_fuzzletest`）**
   ```bash
   xmake build rookie_rhi_fuzzletest
   ./build/linux/x86_64/release/rookie_rhi_fuzzletest --seeds 24 --steps 3000
   ./build/linux/x86_64/release/rookie_rhi_fuzzletest --steps 2000 corpus1.bin corpus2.bin
   ```
   可选环境变量 `RHI_FUZZ_TRACE=1` 打印每一步 opcode，便于复现挂起/崩溃。

3. **libFuzzer 入口（`fuzz_libfuzzer.cpp`）**
   本机无 clang 时可用 GCC 的确定性 runner；有 clang 时可手动构建：
   ```bash
   clang++ -std=c++20 -DRHI_ENABLE_PERF_MARKERS=1 -Isrc -Itests/fuzz \
     tests/fuzz/fuzz_engine.cpp tests/fuzz/fuzz_libfuzzer.cpp \
     build/linux/x86_64/release/librookie_rhi.so \
     -Wl,-rpath,$PWD/build/linux/x86_64/release -fsanitize=fuzzer,address,undefined -o rhi_fuzzer
   ```

状态机使用真实 API 句柄 token（不伪造任意指针），并按一定比例混合：
- live 句柄、stale 句柄、null、错类型句柄（验证句柄 magic 校验）；
- 合法与损坏的 `struct_size`/枚举/越界偏移/极大 capacity；
- 资源创建/销毁、映射、bindless 幂等、别名、外部内存描述符、多平面视频帧；
- 命令生命周期、首错 poisoning、屏障、bindless 绑定、间接执行、时间线、query pool 帧段、
  marker/perf scope、frame stats 环形缓冲；
- 结构化 submit / perf 成功路径（真实 GPU 提交、timeline 等待、timestamp 回读）。
