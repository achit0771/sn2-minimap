# SN2 Minimap

**[下载 v0.5.3 正式版](https://github.com/achit0771/sn2-minimap/releases/download/v0.5.3/sn2-minimap-0.5.3.zip)** · [更新说明](https://github.com/achit0771/sn2-minimap/releases/tag/v0.5.3) · [安装方法](#安装) · [验证记录](VALIDATION.md)

Subnautica 2 的地图模组：屏幕右上角一个圆盘，画出海底深度色带、玩家朝向、
信标/载具/基地，以及三行坐标读数；按 `M` 打开全屏大地图（上北下南、左西右东、可平移缩放、
叠着 wiki 的地点）。多数设置可通过 JSON 热重载。

支持 **experimental 分支 CL-142521**（2026-12-08 构建；`version.json` 里
`build_server_label` 是 `335_TEST_RELEASE02DEV_CL-142521_B-138`，`config = Test`）。
`src/offsets.h` 里的 RVA 是按这一版重新生成的，换构建要重跑 `tools/gen_offsets.py`。

## v0.5.3 正式版

修复小地图在移动后或切换到 400 米档时，已加载的地形仍长时间留空的问题。
采样器按当前档位从近到远检查缺失的高度。原地停留时也会补采，按 `N` 或滚轮换档后会检查新范围。
已取得的有效高度继续复用。持续查不到高度时会放慢重试，游戏尚未提供高度的部分仍显示背景。

无需修改配置。15 项自动化测试通过，四个档位均已通过模拟地形延迟加载的测试。
同一海域的实际恢复速度和帧时间待实机验证，详见[验证记录](VALIDATION.md)。

## v0.5.2 大地图方向与坐标

大地图现在和游戏罗盘、[Wiki 标准地图](https://map.subnauticawiki.com/) 使用同一方向。
向北游时，箭头朝上，轨迹从下方延伸到玩家位置。向东游时，箭头朝右。
默认跟随模式下玩家居中，拖动地图可以固定视野，按 `C` 恢复跟随。
焦油平原等地点在底图上的位置保持不变，点击地点写入对应的游戏世界坐标。

**升级提示**  旧标记保留原来的世界坐标。以前按玩家所在位置放的点可以继续用。
如果曾在旧版大地图上对着地形或 Wiki 图标远程落点，建议按 `L` 核对并重新放置偏移的点。
以焦油平原残骸 1 为例，正确位置约为 X −2643 米、Y 3638 米，旧版点击图标会得到 Y 5008 米。

路径回溯会复用未改变的坐标，满容量时绘制端点数据从 48 KiB 降至 32 KiB。
切换世界时清空旧轨迹。此前的轨迹构建完成了两小时单人稳定性采样。
v0.5.2 已通过 15 项自动化测试，大地图实际游动、跨存档和联机地形仍待游戏内复测。
详见[验证记录](VALIDATION.md)。

## 底图画质与加载

第一次按 `M` 才读取底图。准备期间面板提示“正在加载底图”，地点和底图就绪后一起出现。
成功上传后释放插件的调色板像素和上传缓冲，保留 Wiki 地点。关闭大地图后，
引擎纹理留在本次游戏会话中供下次打开复用。仅使用小地图时无需创建这张纹理。

新配置和缺少 `bigMapTextureSize` 的旧配置默认使用 2048。这个分辨率
将单张底图的 BGRA8 像素量从 64 MiB 降到 16 MiB，减少首次开图时的上传开销。
已有配置中的有效设置继续生效。可在 `sn2minimap.json` 中设为 4096 获取更清晰的近景，
或设为 1024 进一步降低内存。首次打开后修改这项需要重启游戏。

| bigMapTextureSize | 每像素约覆盖 | 单张 BGRA8 像素数据 |
|---|---:|---:|
| 1024 | 3.2 米 | 4 MiB |
| 2048（默认） | 1.6 米 | 16 MiB |
| 4096 | 0.8 米 | 64 MiB |

按 `F3` 可查看底图状态、纹理像素量和插件保留的索引图大小。
表中只计算纹理像素。首次打开会临时分配同等大小的上传缓冲，创建纹理仍可能短暂停顿。
纹理注册失败时使用矩形绘制，并保留所选分辨率及以下的索引图。底图缺失或损坏时，
面板显示提示，玩家标记仍可用。修复文件后重启游戏。

静止时如果中心格为空，采样器约每秒重试一次。中心格已有高度时，周围的缺块仍会独立补采。
一轮补采结束后，如果有格子恢复，日志会写入 `terrain repair` 并记录档位和恢复数量。
遇到黑盘可查看 `sn2minimap.log` 中的 `terrainLayer` 和 `filledBlocks`。
`empty` 表示圆盘内尚无有效高度，`disabled` 表示配置关闭地形，`transparent`
表示透明度为零。`filledBlocks` 记录有有效高度的格数及圆盘内总格数。
若旧配置中有 `"showTerrain": false`，请改为 `true` 并保存以显示地形。
v0.5.1 已在 CL-142521 的单人存档验证小地图地形、首次开图、纹理复用、
F3 和返回主菜单后重进同一存档。受影响的联机客户端仍需实测。
遇到联机黑盘时，请留意 [联机诊断步骤](VALIDATION.md#联机黑盘诊断)中的日志字段。

## 版本

本轮重建从 **v0.5.0** 开始正式发布。v0.4.3 仅作为历史预发布版本保留，供排查小地图黑盘时对照。

| tag | 内容 | 发行形态 |
|---|---|---|
| `v0.1.0` | MVP：圆盘 + 箭头 + 指北 + 三轴读数 + JSON 配置 | 仅源码 |
| `v0.2.0` | 上面 + 地形色带 + 圆盘交互 + 全屏大地图 | 仅源码 |
| `v0.2.1` | 上面 + PLAN 收尾记录（无代码改动） | 源码 + zip 二进制 |
| `v0.3.0-beta.1` | 上面 + 方位角/距离读数（`v0.3` 第一项） | 源码 + zip 二进制 |
| `v0.3.0` | 上面 + 路径回溯 + 多人队友显示 + 头顶警示 + 界面中文化 | 源码 + zip 二进制 |
| `v0.3.1` | 上面 + 大地图最细档 2048→4096（1.6 m→0.8 m/texel），近看不再糊成块；修掉放大时的画面撕裂 | 源码 + zip 二进制 |
| `v0.3.2` | 上面 + 大地图底图改纹理绘制（清晰度到 texel 级，顶点 52k→11k）；修掉大地图拖不动 / 拖动跳动 / 误插标记 | 源码 + zip 二进制 |
| `v0.3.3` | 上面 + 修掉纹理路径的红蓝互换（底图颜色终于和 wiki 一致）；调色板 64→256 色、上传档 2048→4096 | 源码 + zip 二进制 |
| `v0.3.4` | 上面 + 大地图标记点放大到 8 px、大地图地点名与坐标点管理列表字号 1.7×；新增 `L` 坐标点管理列表（查看/选中/删除/二次确认清空）；修掉字号放大导致的顶点溢出花屏 | 源码 + zip 二进制 |
| `v0.4.0` | 上面 + **DPI 适配**（圆盘、大地图、标签、标记列表与点击/拖拽阈值按窗口 DPI 缩放，可用 `uiScale` 钉住）；**性能面板**（`F3` 开关，显示绘制耗时、帧间隔、顶点/索引/cmd 与剩余顶点余量、当前缩放） | 源码 + zip 二进制 |
| `v0.4.1` | 上面 + **大地图 wiki 点位 Y 镜像**（随底图 south-up 一起翻，只镜像 wiki 点位、不动用户标记/玩家箭头/点击）；**小地图独立倍率** `minimapScale`（默认 1.25 → 400 px，不再跟随 DPI，全屏地图与性能面板仍是 `uiScale`）；**主界面/未进世界时隐藏小地图**（不绘制、也不吞该区域点击，进世界后自动恢复） | 源码 + zip 二进制 |
| [`v0.4.3`](https://github.com/achit0771/sn2-minimap/releases/tag/v0.4.3) | 默认启用地形并保留小地图诊断日志 | 预发布，非正式版本 |
| [`v0.5.0`](https://github.com/achit0771/sn2-minimap/releases/tag/v0.5.0) | 按需加载底图、三档画质、静止时减少地形遍历、补采空白地形、F3 资源状态 | 正式版，提供安装包 |
| [`v0.5.1`](https://github.com/achit0771/sn2-minimap/releases/tag/v0.5.1) | 默认使用 2048 底图，减少首次上传开销并保留画质配置 | 正式版，提供安装包 |
| [`v0.5.2`](https://github.com/achit0771/sn2-minimap/releases/tag/v0.5.2) | 修复大地图南北方向和点击偏移，优化路径回溯 | 正式版，提供安装包 |
| [`v0.5.3`](https://github.com/achit0771/sn2-minimap/releases/tag/v0.5.3) | 修复小地图部分地形长时间留空，换档后检查可见范围 | 正式版，提供安装包 |

`v0.3`（导航增强）**已全部完成**：方位角/距离读数、路径回溯（5 分钟窗口，圆盘与大地图都画）、
多人队友显示（默认关闭，`showTeammates`）、头顶警示（`§4.5`）。
`v0.4`（打磨）完成了 **DPI 适配** 与 **性能面板**两项，其余（图标风格统一、色盲友好配色、
版本检测降级）未做；**双语**一项已以「界面中文化」的形式落地（见下）。

早期标签曾在 2026-12-13 重新编号，历史说明见 [PLAN.md](PLAN.md) 的「版本与发行」一节。

更早的 `3b0e756`~`543bac4`（2026-12-08~09）是 **`tbs.dll` 代理模式**，已废弃：
它自带 MinHook、要放游戏根目录、和 SN2Loader 的 `dwmapi.dll` 劫持位冲突。
**这段历史不打 tag、不发版**，细节见 [PLAN.md](PLAN.md) 的「版本与发行」一节。
## 它现在做什么

- 右上角一个半透明圆盘，带边框、网格、两道距离环
- 中心三角箭头 = 玩家位置与朝向（玩家永远在中心，永远朝上）
- 圆盘边缘的 `N` 标记 = 正北方向，随玩家转向绕圈
- **标记层**：信标（琥珀）、载具（绿）、基地（白）三点分色。圆盘外的钳到盘缘，
  盘内的标出距离文字
- **地形层**：圆盘范围内按海底深度铺一层色带（浅青 → 深蓝，每 5 m 一档），
  由引擎**实时回答**高度，不读图也不烘焙
- 圆盘下方三行居中读数：`深度` （米）、`航向` （度数 + 16 方位名，如 `航向 061 ENE`）、`X / Y / Z` 坐标（米）
- **界面全中文**。游戏自带的字体图集是 latin-only（实测：中文一律渲染成 `?`），
  所以中文由 mod 自己用 GDI 在运行时栅格化（`src/render/cjkfont.h`），
  每个汉字转成若干矩形填充。纯 ASCII 的字符串仍然走游戏原生字体，更清晰也更省顶点。
  16 方位缩写（N / NNE / ENE …）保留英文，那是罗盘记号
- **路径回溯**：默认保留最近 5 分钟的位置，圆盘和大地图都画（`trailMinutes`）
- **多人队友显示**：`showTeammates` 打开后，其他玩家角色按 `队友` 色标在图上（默认关闭，单人局没有东西可画）
- `M` 打开全屏大地图，`Shift+M` 显示/隐藏圆盘，`N` 切圆盘缩放档（80 / 150 / 250 / 400 m），
  配置文件可改颜色、透明度、开关
- **大地图**（`M`）：北向上，东向右，拖拽平移、滚轮缩放、`C` 重新居中到玩家；底图来自 wiki 的
  地形图，上面叠 wiki 的地点（5 类分色）和玩家自身位置
- **大地图方位条**：左上角显示指向目标的方位角与距离（如 `信标 059 ENE 2 米`），
  有选中标记时指向选中项，否则指向最近的标记
- **在地图上插自己的标记**：点一下落一个点，再点同一个点是选中它；`R` 换名字（12 个预设）、
  `F` 换颜色（8 种）、`Delete` 删除、`Esc` 取消选中。按存档分开存，落盘在
  `mods\sn2-minimap\markers_<存档id>.json`，改完立刻写
- **小地图隐藏**：主界面/未进世界时不绘制小地图，也不拦截该区域的鼠标点击；进入世界后自动出现
- **坐标点管理**：大地图内按 `L` 开关右侧列表，列出全部标记（编号、名字、坐标），每行可
  选中或单独删除；底部「清空全部」需在 3 秒内再点一次「确认清空」才生效。列表上滚轮
  滚动列表、不缩放地图，点列表不会在地图上误插标记
- **DPI 适配**：大地图面板与字号、标记、列表、点击半径与拖拽判定阈值按游戏窗口 DPI
  缩放（`uiScale = 0` 表示自动跟随窗口 DPI；填正数如 1.5 表示固定系数）；小地图圆盘
  不跟随 DPI，改由独立倍率 `minimapScale` 控制（默认 1.25 → 320×1.25 = 400 px）
- **性能面板**：`F3` 开关，左下角显示底图资源状态、本插件绘制耗时、帧间隔、drawlist 的顶点/索引/cmd
  计数与剩余顶点余量、当前 UI 缩放（`showPerf` 可设启动默认值）

标记不是靠 `GetAllActorsOfClass` 找的 —— 那条路走不通（游戏根本不实例化那些类）。
改为遍历关卡 actor 数组按**类名**分类：`BP_Beacon_Scannable_C` 是信标，基地是一堆
`BP_BaseModule_*` 按距离聚成一个点。详见 `src/game/markers.h` 顶部的说明。

地形同样不是「读一张高度图」：游戏没有可用的高度图纹理，cooked 的碰撞 heightfield
也是空的。现在的做法是调 `ALandscapeProxy::GetHeightAtLocation`，8 m 一格问引擎，
128×128 格覆盖 1 km，问到的结果按格缓存、有界时间片增量采样，稳态几乎不花时间。
详见 `src/game/terrain.h` 与 [PLAN.md](PLAN.md) §4.3。

填充是**环形、由内向外、每帧只花一个有界时间片**，所以刚进世界时圆盘边缘会有一圈空。
它是会追上的：走到新的一格就重新从中心开始走一遍（已在缓存里的格只花一次 tag 比较），
把新流式加载进来的地形补上。这一条曾经断过 —— 走满 128 环之后没有任何东西重启填充，
玩家游开半个岛之后，背后的圆盘就一直是底盘背景色，看着像「只加载了附近一块」。
现在 `terrainFillRestart()` 同时认「整环空」和「环走满」两种结束，`tools/test_terrainfill.cpp` 守着它。

底图是**离线烘焙**成「每格一个调色板索引」的多级分辨率位图
（`assets/sn2map.bin`，由 `tools/bake_map.py` + `tools/bake_compress.cpp` 生成）。
首次开图时后台线程解压所选分辨率及以下的层级，转换最高可用层级的颜色。
游戏线程创建纹理并交给绘制回调。纹理不可用时，按当前尺度选择层级并合并同色矩形。

纹理这条路绕了三个弯，都记在 NOTES 的《底图改成纹理绘制》：`CreateTransient` 的
`FName` 按值传而 `RegisterTexture` 的按引用传；`ImTextureID` 是纹理表的下标
（步长 0xD0）不是 `UTexture*`；以及造出来的 `UTexture` 是无人引用的 UObject，
不钉进 root set 会在三分钟后被 GC 回收，表现为「先白屏、再崩溃」。
详见 `src/render/mapasset.h`、`src/render/texture.h` 与 NOTES.md 的《全屏大地图》。

底图只覆盖 wiki 那张图的边界（`kMapMinX/kMapMaxX/kMapMinY/kMapMaxY`，3277 m 见方）。
大地图视野最宽是 7392 m，所以拉远时四周会是**面板背景色**，那不是没加载完，
是那里本来就没有图。想补的话只能往里叠实时地形色带（圆盘用的那套），那是另一件事。

**头顶警示**：圆盘的地形层只能画每个位置最高的那个面 —— 引擎的 `GetHeightAtLocation`
忽略查询点的 Z，问不出「脚下 300 m 处是什么」（实测见 [PLAN.md](PLAN.md) §4.3）。
所以站在悬垂岩架下面时，圆盘画的是岩架，和一片开阔浅滩长得一样。与其假装画洞穴，
模组只说一件确实知道的事：**这一块上面有地形**，用琥珀色叠在深度色带上
（默认高于玩家 5 m 触发、叠色强度 0.75，都可在配置里改）。深度色带仍然看得见 ——
悬垂下面的水有多深仍然是你最想读的信息。

圆盘上琥珀色的比例完全取决于你站在哪：同一张盘，开阔水面只有 0.2%，钻到岩架下面
能到 18%。所以「打开后应该有一片黄」是错的期待，看到琥珀说明**你的头顶**有东西。

还没有：迷雾（已决定舍去，见 PLAN §4.4）、v0.4 剩余项（图标风格统一、色盲友好配色、游戏版本检测降级）。

深度色带的深端不是纯黑：超过 150 m 的水会被画成很暗的蓝，但和底盘背景是能分开的两种颜色。
这一点曾经做错过 —— 末端色暗到和底盘分不清，玩家看到 250 m 的水域读成「这一块没渲染」。
判据不是眼睛，是数像素：圆内匹配底盘背景色的像素数必须是 0。

圆盘放在右上角，是因为游戏自己的 HUD 全挤在下面和左边（快捷栏在底部中央，状态在右下，任务面板在左上），右上角是唯一一块空着的角落。读数因此可以放在圆盘下方居中，不会撞上任何东西。位置由 `Config::anchorRight` 决定，屏幕窄到放不下时会自动退回左边。

字号是**相对**游戏字体算的（`Config::readoutScale = 2.0`，再钳在 `readoutMinSize` 22 px 与 `readoutMaxSize` 46 px 之间），不是写死的像素值 —— 玩家改 UI 缩放时读数会跟着一起变，但不会在 4K 下大到盖住圆盘、也不会在 1080p 下小到看不清。加粗也不是真的粗体：游戏只加载了一个字重，没有粗体字面可以切，所以把字形错开半个像素画三遍来压粗笔画。

地图平面是世界的 **XY** 平面。UE 的 Z 是竖直轴，实机日志也印证了这点：下潜时 Z 从 2.4 掉到 -13.8，而朝向向量的 Z 分量始终是 0.00。早先版本把 Z 当成水平轴，结果玩家一改变深度圆盘上的东西就乱跳。

## 配置文件

首次启动会在 `mods\sn2-minimap\` 写出 `sn2minimap.json`，内容就是全部默认值。
多数设置支持热重载，底图分辨率在本次游戏首次开图时确定。写法见 `src/ui/config.h` 的字段注释。

和大地图标记相关的三个键：`bigMapShowUserMarks`（画不画自己的标记）、
`bigMapMarkHitPx`（点中标记的半径，像素，默认 12）、
`marksSaveId`（钉住存档 id，空字符串 = 自动探测）。点的大小是常量（`kUserMarkDotPx = 8`），
不跟距离缩放：平移或缩放大地图时，标记仍保持相同的屏幕尺寸。
大地图地点名与坐标点管理列表的字号是 1.7× 基准（约 22 px，对齐右下角「实验性版本」）。
字放大后 CJK 文本的顶点成本按面积涨（700 × 1.7² ≈ 2023 顶点/标签），而整帧共用
65535 的 16 位索引上限、大图之后游戏 HUD 还要占约 14k–16k，所以标签按剩余预算逐条
绘制，放不下就少画几个标签，绝不越限（越限的表现是整帧花屏）。

## 它怎么工作

不用 UE4SS，也不用 Lua。本模组现在是 [SN2Loader](https://github.com/tc1911/sn2-loader)
的插件，三件事都交给加载器：

1. **加载器负责进进程**。它占 `dwmapi.dll` 的槽位，自己做完注入。本模组不再自带
   代理 DLL，也不再和别的模组抢 DLL 名。
2. **游戏线程取数走加载器的 world tick 分发**。`api->register_world_tick(&cb)` 注册回调，
   加载器持有 `UWorld::Tick` 的唯一 detour 并把它分发给所有插件（联机插件也用这个入口）。
   本模组自己**不装任何钩子** —— MinHook 也不在仓库里：一个进程只该有一个 MinHook
   客户端，而加载器就是那一个；两个客户端对同一目标挂钩不会链式叠加，后装的只会把
   先装的 detour 变成孤儿。
3. **绘制走 `api->register_draw()`**，仍然用游戏自己的 ImGui 画：
   `GetForegroundDrawList()` 直接给我们一块画布。加载器负责 `ImGui::Render` 那个
   detour，我们只被回调。

所以现在的分工是：加壳/挂钩/绘制时机归加载器，读对象图、算坐标、画圆盘归我们。

所有函数地址都从**游戏随包发布的 PDB** 里查出来，写进 `src/offsets.h`。不扫内存特征码。

> 历史：这个模组曾经是一个 `tbs.dll` 代理，自带 MinHook 和 `dwmapi.dll` 冲突规避逻辑。
> 那些文件（`proxy.cpp`、`hooks.cpp`、`dllmain.cpp`、离线 `smoke_test.cpp`）都已删除。
> 如果你看到旧文档教你把 `tbs.dll` 放进游戏目录，那是废弃用法 —— 现在**不要**任何
> 代理 DLL，装好加载器后只放 `mods/sn2-minimap/`。

### 世界指针每帧重读

`GWorld` 是个全局变量，每次切关卡都会被换成新世界 —— 退回大厅、读档、开新游戏都算。早先版本只在它是 null 时才重读，于是切关卡后仍拿着已经销毁的旧世界指针，调 `GetPlayerPawn` 时在引擎深处崩掉（`tbs.dll -> UGameplayStatics::GetPlayerPawn -> UEngine::GetWorldFromContextObject`，access violation）。现在每帧直接读一次这个全局，指针一变就把控制器和 pawn 一起清掉重找。读一个全局变量是一次解引用，没有理由缓存它。

引擎自己的 `GIsRequestingExit` 也一并检查：一旦它为真，整个世界图都在拆除中，直接停止采样。

## 安装

先装 [SN2Loader](https://github.com/tc1911/sn2-loader)：把它的 `dwmapi.dll` 放进

```
<游戏安装根>\Subnautica2\Binaries\Win64\
    Subnautica2-Win64-Test.exe
    dwmapi.dll         <- SN2Loader，不是本模组
```

退出游戏，下载上方的 `sn2-minimap-0.5.3.zip`，解压到 `mods\sn2-minimap\` 目录。
升级时直接覆盖压缩包内的同名文件，保留已有的 `sn2minimap.json` 和 `markers_*.json`。
解压后，`mod.json` 和 DLL 应位于同一层。

```
    mods\sn2-minimap\
        mod.json
        sn2-minimap.dll
        sn2map.bin         <- 大地图底图，4.8 MB
```

从源码构建时，可以双击 `deploy.bat`，也可以运行以下命令。

```
python tools\deploy.py
```

它会把 `build\sn2-minimap.dll`、仓库根的 `mod.json` 和 `assets\sn2map.bin`
一起复制过去。前两个必须成对更新：加载器从 `mod.json` 读版本、从 DLL 取代码，
两者对不上时它不会报警。`sn2map.bin` 缺了不报错 —— 圆盘和所有实时功能照常工作，
大地图会提示底图不可用（`deploy.py` 会打一条警告，并提示去跑
`tools/bake_map.py`）。

游戏还开着的时候脚本会拒绝执行 —— 插件 DLL 被加载器映射着，覆盖要么失败，要么
更糟：写进一个仍被映射的文件，游戏在下次缺页时才崩，而不是在复制时崩。

进入存档后，**右上角**应该出现圆盘。主菜单默认隐藏小地图。加载器自己会让控制台（默认 `~` 键）可用。

日志有两份：

- `mods\sn2-minimap\sn2minimap.log` —— 本模组自己的，每次启动重写
- `logs\loader.log` —— 加载器的，含插件加载/拒绝的原因

卸载：删掉 `mods\sn2-minimap\` 整个目录。别动 `dwmapi.dll`，那是加载器，别人也在用。

### 游戏目录怎么定位

`deploy.bat` 和 `tools/` 下的脚本都不硬编码盘符，按以下顺序找游戏：

1. `%SN2_DIR%` — 直接指向 `Binaries\Win64`
2. `%SN2_GAME_DIR%` — 指向安装根（含 `version.json` 的那层）
3. **Steam 库自动探测** — 读注册表拿 Steam 路径，再解析 `libraryfolders.vdf`，遍历所有库和盘符

都没找到就报错并提示设哪个变量。想显式指定：

```
set SN2_GAME_DIR=C:\Program Files (x86)\Steam\steamapps\common\Subnautica2
```

然后 `deploy.bat` 直接双击即可。单独检查解析结果：

```
python tools\gamepaths.py
```

## 构建

需要 MinGW-w64（UCRT 运行时）和 CMake ≥ 3.20。Windows 上最省事的装法：

```
winget install BrechtSanders.WinLibs.POSIX.UCRT
```

然后：

```
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

产物是 `build/sn2-minimap.dll`（约 750 KB，静态链接，不依赖 libstdc++）。
大地图底图使用仓库内的 `assets/sn2map.bin`，常规构建无需重新烘焙。

跑一遍单测：

```
ctest --test-dir build --output-on-failure
```

共 15 项，包括 `wiki_fit`（核对 Wiki 标准地图坐标和 8135 个点位）、 `terrain_streaming`（延迟加载、部分缺块、连续移动、四档缩放与切换世界）、`basemap_resources`（异步解码、三档画质、纹理复用、释放和失败回退）、
`geom`（圆盘变换、大地图八方向、箭头、拖拽与点击）、`json`（设置解析）、`configfile`（首次运行写出的模板真的
能被自己的解析器读回来）、`palette`（深度色带：每档颜色互不相同、越深越暗）、
`mapasset`（C++ 读回 python 烤出来的 `sn2map.bin`，两种语言一个文件格式，
没有任何东西保证它们一致，只有这个测试保证）、`basemap`（矩形合并的合成用例）、
`basemap_asset`（四处地标、456 个点的底图采样以及同一个合并在真实底图和真实面板尺寸下的矩形数 —— 数量是这个栅格
的颜色布局的属性，合成用例看不出来）、`ceiling`（头顶警示的判定，含 `atan2(+0,-0)`
这类符号陷阱）、`terrainfill`（环形填充的两条结束路径都要重启）、`trail`（路径
回溯的 5 分钟窗口）、`markers`（标记扫描的类别与去重）、`usermarks`（玩家标记
落盘格式）。
`configfile` 跑的是真实文件系统，`tools/run_configfile_test.py`
会先把 exe 拷到临时目录再执行。

### 重新烤底图

Wiki 源图、`tools/wikimap/markers.json` 或烘焙格式变化时需要重烤。修改运行时投影无需重烤。

```
python tools/bake_map.py
```

一条命令，但底下是两个程序：这个脚本用 Pillow 解码 webp、降采样到 6 级、量化到
一个共用调色板，写出未压缩的中间文件，然后调用 `build/bake_compress.exe` 把每个块
压成 MSZIP 写进 `assets/sn2map.bin`。分两步是因为两边工具链不同：Python 有唯一的
webp 解码器，而 MSZIP 只有 Windows 压缩 API 能产出它自己认的帧（`zlib` 拼出来的帧
API 拒绝接收，这段踩坑记在 NOTES.md）。只跑前半段用 `--stage-only`；打包器不存在时
脚本会说明而不是假装成功。参数见 `tools/bake_map.py` 顶部。

> 以前的 `smoke_test.exe` 没了。它验证的是「`tbs.dll` 代理能正确转发
> `Tbsi_GetDeviceInfo`」，而插件版根本没有导出要转发 —— 加载器直接
> `LoadLibrary` 我们的 DLL 并调用 `SN2_PluginEntry`。这一步的等价物是启动游戏后看
> `logs\loader.log` 里有没有 `loaded sn2-minimap`。

## 游戏更新后怎么办

重新生成地址表：

```
python tools/gen_offsets.py
```

它读游戏自带的 PDB，2 秒扫完 134 万个公共符号，重写 `src/offsets.h`。如果某个符号找不到了，脚本以非零码退出并列出缺哪个，不会生成半张表。

脚本通过 `tools/gamepaths.py` 定位 PDB，规则同上（`SN2_GAME_DIR` / `SN2_DIR` / Steam 自动探测）。

然后重新编译、重新部署。

运行时还有一道防线，但**位置变了**。本模组不再装任何钩子，所以早期那套
`prologueMatches()` + `alreadyHooked()` 也一并删掉了 —— 它们防的是「把 detour 装到
错误的入口」，而现在没有 detour 可装。取而代之的是三层：

1. `SN2_ABI_VERSION` 与函数表尺寸不符 → 入口返回 1，加载器直接判为拒载；
2. 函数表里缺 `register_world_tick` → 返回 2，**不会**带着一个不工作的读状态入口启动；
3. 加载器自己的 `hook_manager` 拒绝同一地址装两次，`ImGui::Render` 的 13 字节前缀由它校验。

`Tick` 那两条 prologue 常量（`UGameViewportClient::Tick` / `UWorld::Tick`）在加载器里
已经有定义但没有任何引用 —— 也就是说挂错地址时**不会**有人替我们拦下来。护栏因此
落在数据侧：不缓存任何引擎对象指针，每帧从 `GWorld` 重新解析
`PlayerController → Pawn`，地形在每个需要采样的 Tick 从关卡 actor 数组重建 proxy 列表（`terrain.cpp`
的 `discoverLandscapes(world, ..., false)`），指针不成立就当「本帧没有数据」，宁可空白
也不解引用。这一条是被真实崩溃换来的，见 NOTES.md。

只比操作码，不比紧随其后的常量。这曾经是个坑：`ImGui::Render`（`lea r13,[rip+disp32]`
那条）原先比 13 字节，末尾 4 字节是位移；142521 只重排了镜像布局，位移从 `0x07BF0D83`
变成 `0x07BF4D43`，指令一条没变，却被判成「不支持的构建」。加载器至今仍按这条规则
校验 `ImGui::Render`，所以这个坑对上游仍然成立 — 只是不再由本仓库维护。

## 代码结构

```
src/
  plugin.cpp         SN2_PluginEntry：启动序列、宿主校验、注册 world tick 与绘制
  offsets.h          自动生成，别手改
  game/
    types.h          FVector / 数学 / 坐标换算
    game.h/.cpp      从引擎读玩家状态
    markers.h/.cpp   扫描信标 / 载具 / 基地
    terrain.h/.cpp   调 GetHeightAtLocation 采样海底高度，按格缓存
  render/
    imgui_abi.h      ImGui 的 ABI 切片（只声明用到的部分）
    draw.h/.cpp      唯一接触 ImGui 的层（含 drawListStats：读回 ImDrawList 的
                     vtx/idx 计数，用来判断「图被 16 位索引吃掉了」而不是「合并得少」）
    palette.h        深度 -> 颜色（纯函数，可单测）
    terrain_draw.h/.cpp  把高度网格画成圆盘内的色带
    basemap_resources.h/.cpp 首次开图、后台准备、资源发布与回退
    texture.h/.cpp   游戏线程创建和注册纹理
    mapasset.h/.cpp  读回 assets/sn2map.bin（MSZIP via cabinet.dll）、按尺度选级
  ui/
    config.h         尺寸、颜色、开关
    minimap.h/.cpp   圆盘绘制
    bigmap.h/.cpp    全屏大地图：面板、视图状态、平移缩放、wiki 点、状态栏
    usermarks.h/.cpp 玩家自己的标记：按存档绑文件、增删改名换色、落盘读回
    mousehook.h/.cpp 盘内吞鼠标的 WH_MOUSE_LL 钩子（也记录光标位置，见 NOTES《圆盘上的鼠标》）
    basemap.h        矩形合并（把同色相邻格并成矩形，纯函数，可单测）
    basemapgrid.h    大地图的屏幕/世界换算与按块采样（纯函数）
    geom.h           圆盘投影、裁剪、贴边钳制
    settings.h/.cpp  设置加载
    configfile.h/.cpp 写模板、读回、热重载
  util/
    log.h/.cpp       文件日志（并镜像进加载器的日志）
    json.h/.cpp      最小 JSON 解析
sdk/                 SN2Loader 的 SDK，从上游原样复制
tools/
  gamepaths.py       定位游戏安装（环境变量 + Steam 库探测）
  deploy.py          复制 DLL + mod.json 到 mods/sn2-minimap/
  enter_world.py     自动从主菜单进到存档（过弹窗、点继续、等 world changed）
  capture_window.py  截窗口（DPI-aware）、定位游戏窗口
  gen_offsets.py     PDB -> offsets.h
  pdb_symbols.py     纯 stdlib 的 PDB 读取器
  pdb_find.py        按修饰名查符号
  pdb_multi.py       一次扫描批量搜多个片段
  rva_sym.py         反查地址属于哪个符号
  crosscheck_rvas.py / verify_rva.py  复核 offsets.h 的地址与函数签名
  watch_process.py   盯进程与日志，崩溃时定位到最后一行
  push_via_api.py    走 GitHub API 推提交（github.com:443 连不上时的替代）
  dump_prologue.py   导出任意 RVA 的前导码（核对地址用；运行时校验已移交加载器）
  measure_north.py   量截图里的圆盘圆心与 N 标记方位（精确配色 + 连通域 + 圆拟合）
  calibrate_north_auto.py  从日志里截取一段直线行走，复核北向 = -Y
  table_error.py     各罗盘朝向下 N 应有的读数（旧变换 vs 新变换）
  probe_seabed_anchor.py / probe_family_delta.py / probe_family_coverage.py
                     决定「问哪个 landscape 族」的取证脚本（见 PLAN.md §4.3）
  verify_markers.py / verify_readout.py   对截图核对标记与读数
  bake_map.py        把 wiki 的 webp + markers.json 烤成 assets/sn2map.bin（前半段）
  bake_compress.cpp  同上后半段：MSZIP 压缩（Windows 压缩 API）
  wikimap/           烘焙的输入：simple.webp、markers.json、标定表、以及
                     _probe_*.py（投影是怎么定下来的那份记录）
  test_geom.cpp      圆盘变换的单测，挂在 ctest 的 geom 上
  test_json.cpp      设置解析的单测
  test_configfile.cpp 首次运行模板的往返测试
  test_palette.cpp   深度色带的单测
  test_terrain_streaming.cpp 模拟地形延迟加载、静止后恢复和切换世界
  test_mapasset.cpp  C++ 读回 python 烤出来的底图（真实文件，非合成）
  test_basemap.cpp   矩形合并的合成用例
  test_basemap_resources.cpp 底图资源生命周期和模拟上传
  test_basemap_asset.cpp 合并在真实底图 + 真实面板尺寸下的矩形数与覆盖率
  mutate.py          往源码里注入错误，验证单测真的会失败
  release_zip.py     打 release 附件：mod.json + dll + sn2map.bin + README，平铺在根
  scratch/           一次性探针（已被 .gitignore，NOTES 里按名字引用）
```

### 维护与发布

每轮工作完成时同步更新本地与 GitHub 的 `README.md`，核对功能、配置、安装说明、验证结果与已知限制。
正式发布从 `v0.5.0` 起递增版本号。打包前运行 `ctest --test-dir build --output-on-failure`，
再用 `python tools/release_zip.py` 生成安装包。核对 `mod.json`、Git 标签、Release 名称和附件版本一致，
并确认压缩包内的 README 与该标签下的文件一致。

## 已知限制

- **北向已实测确认是 `-Y`**（不再是推测）。方法是朝游戏罗盘 `0°` 直线游 104.6 m，位移落在 `-Y` 上，偏差 0.3°；再朝罗盘 `90°` 游一次，位移落在 `+X` 上。`tools/calibrate_north_auto.py` 可复跑这条验证。
  像素侧另有两帧独立复核：罗盘 `38.9°` 时 N 量出 `321.0°`（旧代码会给出 `309.0°`，差 12°）；罗盘 `0.3°` 时量出 `359.7°`（旧代码会给出 `270.3°`，差 89°）。`measure_north.py <截图> <罗盘度>` 可直接复现。
- **`AActor::GetActorLocation` 可能返回全零**。它在 actor 没有根组件时会走一条早退分支，直接返回常量 `(0,0,0)`（`GetActorForwardVector` 同样返回 `(1,0,0)`）。代码检测到全零就改调 `APawn::GetPawnViewLocation` 取视点位置，并写一行警告带上根组件指针，方便判断是不是 pawn 本身不对。若回退之后仍为全零（出生中/菜单关卡），则 `valid = false`，主界面/未进世界时不绘制小地图（也不再画“无世界”占位），进入世界后自动恢复；深度为 0 时归一化避免出现“-0 米”。
- **大地图按游戏世界坐标绘制**。北为 −Y，东为 +X。Wiki 标准地图优先使用地点的 `x/y`，旧数据中的 `pixelY` 从底边起算。底图、地点、箭头、轨迹和点击共用相同的方向。先前关于焦油平原残骸位置缺图的判断使用了错误的行号，已更正。
- **小地图地形取决于游戏提供的高度**。远处区域可能晚于玩家当前位置加载。模组会分批重试空白区域，仍取不到高度时保留空白。不同海域和移动速度下的覆盖率可能不同。
- **大地图只有一张底图，颜色是 256 色**。底图来自 wiki 的合成图，不是引擎数据，
  所以它不会随游戏版本改变、也不会随海况变化；256 色是「一格一个字节 + 共用调色板」
  的代价，海岸线和浅滩分得清，纹理细节分不清。为什么不是 RGB565：实测 1024² 上
  256 色 MEDIANCUT 的 MAE 是 **2.00**，RGB565 是 **2.77** —— 更贵还更不准，不走。
- **底图的颜色通道序是易错点，判据是数像素不是看图**。`sn2map.bin` 里存的是 R,G,B，
  ImGui 要的是 `0xAABBGGRR`（红在低字节）；拼错一处的表现是整张图红蓝互换 ——
  蓝白水域画成米黄、陆地画成蓝绿，看起来像「底图不对」而不是像「通道序不对」。
  因为底图是不透明矩形、每块填一个精确的调色板项，正确时截图像素必须**逐字节等于**
  某个调色板项：`python tools/verify_basemap.py <截图> <玩家Xm> <玩家Ym> <m/px>` 在底图
  方块内抽样，正确的通道序命中率 98% 以上，错的命中 0%。
- **大地图的矩形预算**（纹理不可用时的退路）。整张面板靠合并同色格成矩形来画；
  ImGui 的 16 位索引只够 16383 个四边形，一次超大面板全按 8 px 画会翻倍超支。做法是
  按 1.5x 逐级放粗直到落进 8000 以内，落不进去就放弃这一帧并打一条 WARN ——
  **宁可空一帧，也不画半张**（画半张会被误读成采样 bug）。日志里
  `drawlist: vtx .. idx ..` 就是这条预算的读数。
- **纹理之后顶点账目变了**。底图从「几千个矩形」变成「1 个四边形」，整帧顶点
  52130 → 11566（索引 92475 → 33057），离 65535 有了安全余量。也就是说上一条的
  预算现在只剩 wiki 标签在花，底图已经不参与了。
- **顶点上限 65535 是硬墙，切 draw command 翻不过去**。曾经想靠分批绘制把超限的
  顶点摊到多个 draw command，实测行不通：游戏自己的 ImGui 后端
  `io.BackendFlags == 0`，从不声明 `RendererHasVtxOffset`，渲染时**忽略
  `ImDrawCmd::VtxOffset`**，第二批的索引会指回顶点缓冲开头，画面比不修还乱。
  所以只能压预算。顺带一条反直觉的账：面板上最贵的是 **wiki 的中文标签**（40 个标签
  约 23912 顶点，比整张底图还多），不是底图矩形 —— 中文走 GDI 逐像素栅格化，一个
  字几百个四边形。所以标签数按剩余顶点动态发（`kLabelVertexCost = 700`），wiki 点的
  描边圆也删了（省约 20000 顶点）。细节见 NOTES 的《16 位索引这条线又炸了一次》。
- **头顶警示是「上面有东西」，不是「上面是洞穴」**。它只知道该点最高的面比玩家高，
  不知道那个面有多厚、是不是一层岩架、下面有没有空腔。它也不会告诉你脚底下的地形
  （那需要第二层数据，而这个 build 没有）。判定阈值是 5 m，可在配置里改
  `ceilingWarnMetres`；叠色强度是 `ceilingWarnTint`（0.75，0 = 看不出，1 = 盖掉水深）；
  关掉是 `showCeilingWarn: false`。
- **标记的名字只能从 12 个预设里挑**。本模组不建 ImGui 窗口（`GetForegroundDrawList` 上直接画），
  没有地方打字，所以 `R` 是在预设名之间循环而不是改名输入。文件里存的是下标，
  预设表只能追加不能重排。
- **标记按存档分开存，存档 id 是猜的**。「`Saved/SaveGames` 下 mtime 最新的 `savegame_*.sav`」
  取文件名，PDB 里没有能直接读存档 GUID 的符号。猜错是静默的 —— 写进别的存档的标记，
  在重载之前和写对的完全一样 —— 所以状态条右侧一直显示 `save <id>`。认错了就改配置里的
  `marksSaveId`，钉住之后不再重探。
- **底图依赖 `cabinet.dll`**。MSZIP 只有 Windows 自己的压缩 API 能解（`zlib` 不行，
  见 NOTES.md），所以 DLL 多了一个系统库依赖 —— 它在每个 Windows 上都有，但这也
  意味着底图格式换不得。
- **仅支持 experimental CL-142521**。游戏更新后需重新核对兼容性，其他构建可能无法加载或出现崩溃。
- **和 SN2LAN 不再互相提防**。SN2LAN 也已经是加载器插件（`mods/sn2-lan/`），
  DLL 槽位由加载器统一持有，两边不再抢 `dwmapi.dll` 也不用各自规避 hook 点。

## 许可

MIT，见 [LICENSE](LICENSE)。`sdk/` 来自 SN2Loader，按上游许可使用。MinHook 曾内嵌在
`third_party/minhook`（BSD 2-Clause），随代理 DLL 一起移除，构建已不引用它。
