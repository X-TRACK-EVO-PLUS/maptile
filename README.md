# maptile

嵌入式设备上的矢量地图渲染组件：读 MVT 矢量瓦片，按样式把整个视口一次画出来，缩放连续、可旋转。
不依赖 GUI 框架，输出走一个很小的 `Canvas` 接口，后端可以是 LVGL、SVG，或者你自己的。

由 [X-MAP](https://github.com/X-TRACK-OVERFLOW/X-MAP) 演化而来（MIT，HanfG 和 _VIFEXTech），保留原作者署名。
X-TRACK-EVO-PLUS 的地图页用它，也可以给别的产品用。

## 特点

- **连续缩放和旋转**：`Camera` 有浮点 `zoom` 和 `bearing`。瓦片取最近的整数级，几何每帧投影，矢量始终清晰，超出数据最高级时直接放大。
- **整视口渲染**：所有可见瓦片按样式层合并，一个样式层一次绘制调用；折线在屏幕空间按像素容差简化，视口外和过小的要素被剔除。
- **不用 protobuf**：MVT 解码器自带，约 250 行，解出来是紧凑的数组而不是对象树。
- **可选依赖**：zlib（gzip 瓦片）和 sqlite3（MBTiles）都是可选的，没有时只是少两种数据源。样式用自带的小 JSON 解析器，没有 cJSON 依赖。
- **同一套样式多个主题**：颜色写 `"$名字"`，运行时 `Style::setColor()` 换调色板，不用重新加载。
- **标注**：点、线、面要素的名称，线标注沿线每隔 `repeat` 像素重复，按样式顺序抢位置，可以给界面划出禁区；文字始终水平。
- **图标**：标注规则可以带图标，图标名写在样式里或取要素的属性值（`amenity=cafe` 就是 `cafe`），和文字一起抢位置；怎么画由画布决定，maptile 不带图标文件，见 `docs/04-icons-design.md`。
- **路径规划**：`Router` 在 `.rng` 路网文件上做 A\*（骑行权重），见 `docs/01-routing-design.md`。

## 用法

```cpp
#include "maptile/renderer.h"

MapTile::MBTilesSource source;                  // 或 DirectorySource("dir/%d/%d/%d.mvt")
source.open("beijing.mbtiles");

MapTile::Style style;
style.loadFile("style-light.json");
style.setColor("water", MapTile::Color::rgb(0x10202d));   // 换主题

MapTile::Camera cam;
cam.setCenterLonLat(116.3895, 39.9225);
cam.zoom = 16.4f;                               // 连续
cam.bearing = 35;                               // 车头朝向
cam.viewW = 240; cam.viewH = 320;
cam.anchor = { 120, 224 };                      // 骑行位置放在偏下，前方留得多

MapTile::MapRenderer renderer(source, style);
MapTile::RenderOptions opt;
opt.labelKeepOut.push_back({ 0, 0, 240, 40 });  // 顶部面板，标注不要压上去
opt.loadBudget = 2;                             // 每帧最多解码 2 个新瓦片，其余下一帧
renderer.render(canvas, cam, opt);              // canvas 是你的 Canvas 后端
// renderer.stats().tilesPending > 0 时下一帧再画一次
```

路线、定位点、标记这类叠加层由应用自己画：`Camera::toScreen()` / `lonLatToScreen()` 给出屏幕坐标，
`panByScreen()` 处理拖动。

## 数据工具
`tools/` 里的 Python 脚本从 OpenStreetMap 数据做出一个区域数据包（矢量瓦片、路网、搜索索引、`region.json`）：
```bash
pip install pypinyin osmium numpy scipy
python3 tools/fetch_region.py --id beijing --name 北京市区 --bbbike Beijing --work work/beijing --out Maps --archive
```
| 脚本 | 做什么 |
| --- | --- |
| `fetch_region.py` | 串起下面各步；每步的结果留在工作目录，再跑只做缺的 |
| `download_tiles.py` | 按范围下载矢量瓦片到 `.mbtiles`，限速、断点续传 |
| `extract_routing.py` | 从 `.pbf` 提取骑行路网，写 `.rng` |
| `extract_routing_large.py` | 同上，给内存放不下的输入（整个国家）；中间结果放磁盘，输出逐字节相同 |
| `build_places.py` | 生成搜索索引 `places.pidx`，见 `docs/03-places-index.md` |
| `pack_region.py` | 写 `region.json` 并检查数据包 |
测试：`python3 -m unittest discover -s tests/tools`。数据包的格式和用法见 X-TRACK-EVO-PLUS 的 `Docs/MapData.md`。
## 后端
| 后端 | 位置 | 用途 |
| --- | --- | --- |
| SVG | `backends/svg` | 单元测试、命令行 `maptile-svg`、给设计稿生成真实地图 |
| LVGL 9.6 | `backends/lvgl` | 设备。用 `lv_draw_vector`（ThorVG），字体由应用提供 |
| 软件 | `backends/soft` | 自己的光栅化器（纯色多边形和折线，不画文字），没有任何全局状态，每个线程一个实例；`BitmapPool` 用几个线程把瓦片画成位图，`TileStore` 让它们共用解码后的瓦片。`tools/bench_tile` 量一块瓦片的时间 |

自己写后端只需实现 `Canvas` 的 6 个函数：`beginFrame`、`fill`、`stroke`、`measureText`、`drawText`、`endFrame`。
要画图标时再实现 `measureIcon` 和 `drawIcon`，它们有默认实现（没有任何图标），不实现也能用。
坐标都是屏幕像素，一批路径一次交给后端。

## 样式格式（schema 2）

```json
{
  "schema": 2,
  "name": "ride-light",
  "background": "$land",
  "palette": { "land": "#e6e4dd", "water": "#a8c2d0", "halo": "#f5f4f0e6" },
  "layers": [
    { "id": "water", "source": "water_polygons", "type": "fill", "color": "$water" },
    { "id": "primary", "source": "streets", "type": "line",
      "filter": { "kind": ["primary", "primary_link"], "!tunnel": ["true"] },
      "color": "#fffdf6", "width": [[10, 0.8], [16, 6.5], [18, 13.5]], "min_zoom": 10 }
  ],
  "labels": [
    { "id": "road", "source": "street_labels", "filter": { "kind": ["secondary", "tertiary"] },
      "field": "name", "color": "$label", "halo": "$halo", "size": [[14, 9], [17, 11]], "weight": 500,
      "min_zoom": 14, "repeat": 200 }
  ]
}
```

- `layers` 按数组顺序绘制，所以描边（casing）就是在主路前面再放一层更宽更深的线。`type` 是 `fill`（只画面）或 `line`（画线，面要素画轮廓）。
- `source` 是瓦片里的图层名，样例数据是 Shortbread 方案（`streets`、`water_polygons`、`buildings`、`land` 等）。
- `filter`：每个键对应一组允许的值（比较文字形式，数字和布尔也按文字），键之间是“且”，键名前加 `!` 表示不在其中（属性缺失也算）。
- `width` / `size` / `opacity`：一个数字，或 `[[zoom, 值], ...]` 按缩放线性插值，宽度单位是像素。
- `min_zoom`（含）/ `max_zoom`（不含）：该层的可见缩放范围。
- `dash`、`cap`（butt / round / square）、`join`（miter / round / bevel）：线型。
- 标注的图标：`icon`（图标名）、`icon_from`（取这个属性的值当图标名，`icon` 是没有时的默认）、`icon_only`（只画图标）、`icon_size`（像素，可随缩放）、`icon_color`（缺省取 `color`）。
- 标注的 `weight` 是 100–900，由后端映射到字体，配合可变字体可以连续调节。
- 颜色 `#rgb` / `#rrggbb` / `#rrggbbaa`，或 `$调色板名`。

## 日志
库自己不往任何地方写（没有 stderr、printf、文件）。出错时消息交给程序设置的一个函数，没设置就丢掉：
```cpp
#include "maptile/log.h"
static void toUart(MapTile::LogLevel level, const char* message, void*) { uart_printf("maptile %s: %s\n", MapTile::logLevelName(level), message); }
MapTile::setLogHandler(toUart, nullptr);   // 启动时设，在线程开始之前
MapTile::setLogLevel(MapTile::LogLevel::Warn); // 缺省就是 Warn
```
细节、系统调用的检查和内存数字见 `docs/05-embedded.md`。Error 是让一次调用失败的故障（文件读不了、瓦片解不开、没内存），Warn 是库绕过去的故障（关闭文件失败、路径状态表超过预算），Info 和 Debug 留给查问题。瓦片不在数据里（没有路网的地方）是正常情况，不记。每条消息在栈上格式化，最长 `MAPTILE_LOG_BUFFER`（160）字节；编译时定义 `MAPTILE_LOG_LEVEL`（0 到 4）可以把低于它的调用连同格式串一起从二进制里去掉。命令行工具把消息写到 stderr（`tools/tool_log.h`）。
## 构建和测试

```sh
cmake -S . -B build -G Ninja -DMAPTILE_WERROR=ON
cmake --build build
ctest --test-dir build --output-on-failure
```

## 提交前的检查

`tools/install-hooks.sh` 装上三个钩子（`core.hooksPath` 指向 `.githooks`）：

| 钩子 | 检查什么 |
| --- | --- |
| `pre-commit` | 暂存的 C/C++ 文件按 `.clang-format`（WebKit，函数定义之间空一行）排版；不过的话用 `tools/code_format.sh --staged && git add -u` 改好 |
| `commit-msg` | 标题是 `<type>(<scope>): <说明>`（type 是 feat、fix、docs、refactor、test、chore、style、perf，只有 docs 可以没有 scope），全文只用英文（ASCII），没有 `Change-Id`；规则在 `tools/check_commit_msg.sh` |
| `pre-push` | 跑 `tools/check.sh`，也就是 CI 的全部检查 |

`tools/check.sh` 分阶段，CI 的每个任务跑其中的一个或几个阶段（`lint` 是 commits 和 format；`build` 是 release、minimal 和 embedded；`test` 阶段不单独占任务，因为 coverage 的构建和它一样），所以本地通过就等于 CI 通过：

```sh
tools/check.sh                  # 全部阶段
tools/check.sh format test      # 只跑点名的阶段
```

| 阶段 | 做什么 |
| --- | --- |
| `commits` | 还没推送的提交的信息 |
| `format` | clang-format 和 cmake-format（`tools/code_format.sh --check`） |
| `test` | `-Werror` 构建并跑测试 |
| `release` | 同上，优化构建（有些警告优化之后才出现，比如 maybe-uninitialized） |
| `sanitize` | 同上，AddressSanitizer 加 UndefinedBehaviorSanitizer（`-DMAPTILE_SANITIZE=ON`）；`damaged-*` 三组损坏输入的测试各是一个 ctest，ctest -j 让它们并行跑（它们占了大半时间，在 coverage 里也覆盖解码器的 13 行出错分支，所以各阶段都跑） |
| `minimal` | 同上，不带 zlib 和 sqlite3 |
| `embedded` | 库和命令行工具按小设备的方式构建：不带异常和 RTTI，没有日志代码（`MAPTILE_LOG_LEVEL=0`），按体积优化；测试要异常（doctest），所以这一阶段不跑测试 |
| `coverage` | 用 gcc 的计数器构建并跑测试gcovr 数跑到的行：全部代码至少 90%，每个文件至少 80%（`tools/check_coverage.py`）；报告在 `build/coverage/report/index.html`。范围是 `src/`、`include/`、`backends/soft`、`backends/svg` 和命令行工具；LVGL 后端要 LVGL，由用到它的应用来测 |
| `tools` | Python 工具的测试（`tests/tools`） |

每个阶段都会跑完，最后汇总哪些没过；缺的工具会报错并给出安装命令，不会悄悄跳过。构建放在 `build/<阶段>`，再跑只编改过的。需要跳过一次钩子时用 `git push --no-verify`。

`tests/mvt_reference.cpp` 是解码器改成流式之前的版本，原样留着，`tests/test_mvt_equivalence.cpp` 拿它和现在的解码器逐字段比较，损坏的输入也比。

构建不用维护文件清单：库和后端是各自目录里的全部 `.cpp`（核心还有 `.c`），测试是 `tests/` 里的全部 `.cpp`，命令行工具是 `tools/` 里的每个 `.cpp`（一个文件一个程序，`maptile_svg.cpp` 的程序叫 `maptile-svg`）。加一个文件，下一次构建就会编译它。

依赖：C++11 编译器（`-DMAPTILE_CXX_STANDARD=14` 等可以换更新的）；zlib、sqlite3 可选（`-DMAPTILE_WITH_ZLIB=OFF` / `-DMAPTILE_WITH_SQLITE=OFF` 关掉）。
作为子项目引入时只构建核心库 `maptile::maptile`。

命令行把一个视图画成 SVG：

```sh
build/maptile-svg --mbtiles tests/data/beijing-mini.mbtiles --style tests/data/style-light.json \
    --center 39.9225,116.3895 --zoom 16 --bearing 30 --size 240x320 --out map.svg
```

`tests/data/beijing-mini.mbtiles` 是从北京样例裁出的 34 个瓦片（OpenStreetMap 数据，ODbL）。`tests/data` 里每个文件的来源和许可，包括由 OpenStreetMap 生成的 `places.pidx` 和 `routing/`，见 `tests/data/NOTICE.md`。

## 限制

- 瓦片在调用 `render()` 的线程里同步读取和解码；用 `loadBudget` 把代价摊到多帧。后台线程预取还没做。
- 标注文字水平摆放，不沿道路弯曲。
- 数据按 Web Mercator 的 WGS-84 处理；`gcj02_to_wgs84()` 留给需要的调用者做坐标转换。

## 许可

MIT，见 `LICENSE`。
