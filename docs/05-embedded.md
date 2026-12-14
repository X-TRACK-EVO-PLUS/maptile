# 05 在小设备上用 maptile

这份文档说 maptile 对运行环境要什么、怎么压内存、出错怎么办，以及哪些事现在还做不到。数字都是在 `tests/data/beijing-mini.mbtiles`（34 个瓦片）上量的，不是估的。

## 1 对编译器和运行库的要求

| 项目 | 现状 | 怎么验证 |
| --- | --- | --- |
| C++ 标准 | C++11（`MAPTILE_CXX_STANDARD`，缺省 11；库、后端、命令行工具和测试都用它构建） | `tools/check.sh test` |
| 异常 | 不需要。`-fno-exceptions` 能构建；有异常时 `TileStore` 和 `BitmapPool` 会接住 `bad_alloc` 之类，没有时内存不够就由标准库终止程序 | `tools/check.sh embedded` |
| RTTI | 不需要（`-fno-rtti`） | 同上 |
| 标准库 | 要 `std::string`、`vector`、`map`、`set`、`list`、`unordered_map`、`shared_ptr`、`mutex`、`condition_variable`；`BitmapPool` 另要 `std::thread` | |
| 堆 | 要。解码后的瓦片、路网块、A\* 状态表都在堆上 | |
| 文件 | `DirectorySource`、`Style::loadFile`、路网 `.rng` 用 stdio（`fopen`/`fread`）；MBTiles 用 sqlite3；gzip 用 zlib。三样都可以不要：自己写一个 `TileSource`，用 `Style::loadString` | `tools/check.sh minimal` |
| 线程 | `TileStore` 有互斥量，单线程用也要链接 pthread（或者你的 RTOS 提供的等价物） | |
| POSIX | `Router` 的状态表在 Unix 上用 `mmap`，别处用 `calloc`；`BitmapPool` 在 Linux 上给工作线程降优先级（`setpriority`），`aligned_alloc` 要 C11 / C++17 的库 | |

C++ 的标准库是最大的一块：没有它的目标（裸机 C）用不了 maptile。要在这种目标上用，得换掉容器，这是个大改动，现在没有计划。

## 2 日志

库不往任何地方写（没有 stderr、printf、文件）。程序用 `setLogHandler()` 给一个函数，消息交给它；不设就丢掉。接口、级别和线程规则在 `include/maptile/log.h` 的注释里。

- 每条消息在栈上格式化，最长 `MAPTILE_LOG_BUFFER` 字节（缺省 160），长的被截断。
- `MAPTILE_LOG_LEVEL`（0 到 4，缺省 4）在编译时去掉低于它的调用。为 0 时库里没有日志代码，格式串也不在二进制里（`tools/check.sh embedded` 就用 0）。
- 什么记、记成什么：

| 级别 | 记什么 | 例子 |
| --- | --- | --- |
| Error | 让一次调用失败的故障 | 文件打不开或读短、路网头里的数目比文件长、gzip 解不开、瓦片解码失败、没有内存、SVG 写不出 |
| Warn | 库绕过去的故障 | 读完的文件关闭失败、路径状态表超预算、MBTiles 元数据里的缩放级别不是数、瓦片坏了一部分只画读到的、设优先级失败 |
| 不记 | 正常情况 | 瓦片不在数据里（没有路网的地方、地图上的空洞） |

测试里用 `tests/log_capture.h` 接消息，`tests/test_log_faults.cpp` 对每个故障查级别和内容。

## 3 系统调用的返回值

下面这些调用的结果都查，失败就返回错误并记日志，没有一个是直接丢掉的：

| 调用 | 在哪 | 失败时 |
| --- | --- | --- |
| `fopen` | 瓦片、样式、路网、SVG | 不存在不记（正常），其余记 Error |
| `fseek`、`ftell` | 取文件大小 | Error，调用失败 |
| `fread` | 读文件 | 短读：用 `ferror` 区分系统出错和文件被截断 |
| `fclose` | 读完关闭 | Warn（读到的数据是好的）；SVG 写出时是 Error（数据可能没写完） |
| `snprintf` | 拼路径 | 放不下就失败，不用被截断的路径 |
| `mmap`、`munmap`、`calloc` | 路径搜索的状态表 | `mmap` 失败当作内存不够，搜索以 `TooLong` 结束；`munmap` 失败 Warn |
| `aligned_alloc` | 瓦片位图 | 失败就没有这张位图，Error |
| `setpriority` | 工作线程 | Warn，用正常优先级继续 |
| `inflateInit2`、`inflate`、`inflateEnd` | gzip | 前两个失败是 Error，最后一个 Warn（数据已完整） |
| `sqlite3_open_v2`、`bind_*`、`step`、`close` | MBTiles | `step` 返回 `SQLITE_DONE` 是“没有这个瓦片”（正常），其余 Error |
| `std::thread` 构造 | `BitmapPool`（有异常时） | Error，用已经起来的线程，一个也没有就在调用线程里画 |

文件里的数目和大小不直接相信：路网头里的 `nodeCount` 等先和文件大小比，大了就是 `Corrupt`，不去分配；瓦片、样式文件有上限（`MAPTILE_MAX_TILE_BYTES`，缺省 16 MiB；样式 1 MiB），gzip 解压后超过上限也拒绝。

## 4 内存

### 4.1 量出来的

解码后的瓦片是内存的大头：34 个瓦片，压缩的 MVT 共 2.12 MB，解码后：

| | 改之前 | 现在 |
| --- | --- | --- |
| 一个瓦片平均 | 190 KB | 147 KB |
| 和原始大小之比 | 3.04 倍 | 2.35 倍 |
| 34 个共 | 6.45 MB | 4.99 MB |

少下来的 1.46 MB 来自两处：`MvtLayer::tags` 从 32 位改成 16 位（一层里键或值超过 65536 个时，超出的标签丢掉并记 Warn；城市瓦片的一层远远不到），以及解码完把数组多留的空间还回去（`points` 和 `partStart` 的预留是上界，实际用的少，空闲超过八分之一才收，避免没必要的复制）。

现在 4.99 MB 的构成：

| 数组 | 字节 | 占比 | 说明 |
| --- | --- | --- | --- |
| `tags` | 1.03 M | 21% | 每个标签两个 16 位 |
| `features` | 1.37 M | 27% | 每个要素 28 字节 |
| `points` | 1.16 M | 23% | 每个点 4 字节，已经是 `int16` 对 |
| 属性值 `values` | 0.88 M | 18% | 每个值 48 字节（`std::string` 32 字节，加 `double` 和类型）；超过 15 个字符的字符串还要堆 |
| `partStart` | 0.26 M | 5% | |
| 键名、层名、层的结构 | 0.29 M | 6% | |

### 4.2 用字节限制瓦片缓存

`TileStore` 原来只能限瓦片个数（缺省 48 个，按平均就是 7 MB，但一个密集的瓦片能有几百 KB）。现在可以限字节：

```cpp
store.setByteLimit(4 * 1024 * 1024); // 解码后的瓦片合起来不超过 4 MB，用得最早的先丢；最新读的那个一定留下
store.bytes();                        // 现在占多少
```

个数限制和字节限制同时有效，哪个先到哪个起作用。应用里的 `TileStore` 要调用它才会生效，maptile 自己不替应用选数。

### 4.3 还能压的，和为什么没做

| 办法 | 估计能省 | 为什么没做 |
| --- | --- | --- |
| `MvtValue` 里的字符串放进一块字符池，值只存偏移 | 约 0.5 MB（10%） | 渲染器、标注和测试里按 `values[i].text` 取字符串的地方都要改；`const std::string&` 的接口没法保留 |
| `MvtFeature` 的 `partN`、`tagN` 改 16 位 | 约 0.4 MB（8%） | 一个要素的部分数超过 65535（很大的多点）时要另外处理 |
| 瓦片位图画布的累积缓冲（`SoftCanvas::_acc`，`(宽 + 20) × 高` 个 `float`）改成定点 | 260×260 的位图每个线程省约 145 KB | 要重写光栅化的内部，结果会有细微差别，所有渲染测试要重新定基准 |
| 要素按用到的样式层过滤，不用的层不解码 | 视样式而定，没量 | 样式和解码器要打通；之前设想的 `DecodePlan` 就是这个 |

这几项都能做，但每项要碰很多地方，收益在 10% 上下。先量你的目标上真正的峰值（`TileStore::bytes()` 加 `BitmapPool` 线程数乘位图加累积缓冲），再决定做哪一项。

### 4.4 不是数组，但占内存的

- 路径搜索的状态表：`Router::setMaxStateBytes()` 设上限，超了就以 `TooLong` 结束，不会无限涨。
- 路网块缓存：`RoutingGraph::setCacheSize()`（块数）和 `setCacheBytes()`（字节）。
- 标注文字的量度缓存：每帧新建，随帧释放。

## 5 现在做不到的

- 没有异常时，`new` 和 `std::vector` 增长失败会终止程序，库没法接住。路网块（`new (std::nothrow)`）和位图（`aligned_alloc`）是例外，它们会返回错误。要在内存紧的设备上跑，请用 `setByteLimit` 和 `setMaxStateBytes` 把用量压在余量以下。
- 日志的处理函数和级别没有加锁，要在线程开始前设好。
- JSON 解析器用 `strtod`，它受 C 区域设置影响，也认 `inf`、`nan`、十六进制。样式文件由开发者写，不当作不可信输入；要接受别人给的样式，应该先换一个严格的数字解析。
- `borderCrossingCost()` 的注释说“直线距离的 1.25 倍”，代码是 `×0.8 ÷ 0.8`，等于没乘。改它会改变路线，要先用 `route_validate` 看影响，这次没有动。
