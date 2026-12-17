# maptile 文档
文件名前的编号是读的顺序，也是写的先后：新文档用下一个编号，不改已有的编号（别处引用着它们）。
| 文档 | 内容 |
| --- | --- |
| [01-routing-design.md](01-routing-design.md) | 设备端路径规划：路网数据格式（`.rng`）、A\* 和骑行权重 |
| [02-router-refactor.md](02-router-refactor.md) | 路线规划器的重构方案：内存、迭代次数、启发式权重，附实测数据 |
| [03-places-index.md](03-places-index.md) | 搜索索引 `places.pidx`：怎么从瓦片或 OSM 数据生成 |
| [04-icons-design.md](04-icons-design.md) | 标注图标：样式字段、布局、`Canvas` 接口、测试 |
| [05-embedded.md](05-embedded.md) | 在小设备上用：对编译器和运行库的要求、日志、系统调用的返回值、内存的实测和还能压的地方、现在做不到的 |
| [06-board-comparison.md](06-board-comparison.md) | 新旧 maptile 在板子和主机上的对比：方法、数据、为什么板上看不出差别、没测的 |
