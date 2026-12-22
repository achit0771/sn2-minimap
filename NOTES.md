# 待办与已核实的事实

记录实机测试（2026-12-08 夜起，跨若干轮）的结论，供下次接着做。
不是路线图，只是「哪些已经确认、哪些还没」的清单。每条都带证据，
其中不少是「看起来该成立、实测不成立」的否定结论 —— 那些比结论本身更值钱。

> **先读这段。** 下面的记录是按时间追加的，早期段落里的数字（圆盘 220 px、
> 圆心 126.5、左上角锚定）是当时的实测值，**不是现状**。现状：圆盘 320 px、
> 右上角锚定、读数三行居中放大、地形色带已上。要一份「现在是什么样」的说明，
> 看 [README.md](README.md)；要「为什么是这样」，才往下读。
>
> 当前状态：地形层已实机验收，**全屏大地图（`M`）底图 + 平移缩放 + wiki 点 + 自己的标记已上**，
> `ctest` **十个 target** 全绿（geom / json / palette / ceiling / terrainfill / mapasset /
> basemap / basemap_asset / configfile / usermarks）。迷雾已舍去；洞穴层证明数据不存在，
> 改成头顶警示。没做的：v0.3 其余三项（方位距离读数、路径回溯、多人）。

## 本轮已确认

**渲染链路通了。** 读状态的入口是加载器的 world tick 分发（`api->register_world_tick`），
绘制挂在 `ImGui::Render` 上，两者都不再和联机插件抢同一个 detour。3 分钟实测无崩溃，
坐标每 2 秒刷新一次。

**绘制是 1:1 客户端像素。** 截图实测圆盘直径 219 px、圆心 (126.5, 126.5)，
与 `config.h` 的 `size = 220`、`margin = 16`、`r = 110` 完全吻合，客户端区是 1706x1066。
所以左上角锚定不依赖屏幕尺寸，`layoutFor()` 忽略 `painter` 是对的。

**坐标轴已定。** 下潜时 Z 从 2.4 掉到 -13.8，而 forward 的 Z 分量恒为 0.00 ——
Z 是竖直轴，地图平面是 XY。`depth = -Z / 100` 正确。

**坐标能对上游戏 HUD。** 模组读到的 `X -3242  Z -23` 与游戏 HUD 的 `X -3370  Z 2`、
`23 米` 一致（X 相同，Z 为负深度）。

## 本轮修掉的两个缺陷

1. **坐标行被裁掉。** 圆盘贴左边（圆心 126），而坐标行宽约 260 px，
   居中后起点是 -4，最前面的 `X` 跑到屏幕外。`centredX()` 现在把它夹在
   `[cfg.margin, width - cfg.margin - w]` 之间。已编译部署。

2. **`watch_process.py` 过早退出。** 游戏还没启动时它采完第一个样本就返回，
   于是 3 分钟窗口根本没等。现在改为等进程出现才开始计时。

## 北向标记的绘制：那次「差 86°」是测量错误，但代码本身也有错

之前量出「差 86°」是**测量错误**，不是代码错误。三个原因：

1. 抓图时玩家在转身，日志样本（heading `-141.7`）和截图描述的不是同一瞬间。
2. 把 `N` 字母和圆点算进同一个质心 —— 字母画在点上方，会把质心整体拉偏。
3. 量圆盘时用「亮像素」当边界，结果扫到了被照亮的海水，圆心报成 (141.5, 271.5)，
   实际是 (126.5, 126.5)。

改用静止帧 + 精确配色（`colBorder = 0xFFB0A090` → RGB(0x90,0xA0,0xB0)，
`colNorth = 0xFF5050FF` → RGB(0xFF,0x50,0x50)）后，实测与推算吻合：

| | 推算 | 实测 |
|---|---|---|
| 偏移 | (-87.8, -65.4) | (-86.9, -70.3) |
| 方位角 | 306.7° | 309.0° |

圆盘实测直径 219 px、圆心 (126.5, 126.5)，与 `size=220 / margin=16 / r=110` 一致。

**当时的结论是「`worldToDisc()` 的旋转方向是对的」，这个结论是错的** ——
它只说明「实测与当时那份代码的推算吻合」，不说明代码正确。那份代码把
ahead/right 两轴写反了。而这次核对落在罗盘 39°，离镜像轴 45° 只差 6°，
误差只有 12°，肉眼看起来就是"抖了一下"，所以完全看不出问题。详见下面「已修复」一节。

## 北向：已实测确认是 `-Y`

不是猜的，是走出来的：站着朝游戏罗盘 `0°`（北）直线游了 104.6 m，
位移是 `dX -0.50 / dY -104.60`，方向角 `-90.3°`，途中 heading 没有漂移
（`fwd=(0.01 -1.00 0.00)` 全程不变）。再朝罗盘 `90°`（东）游一次，
位移是 `dX +51.4 / dY +0.6`。两次自洽：**罗盘 0° → 世界 -Y，罗盘 90° → 世界 +X**。

所以 `northY` 现在直接写死 `-1.0`，`Config::northIsNegativeY` 这个开关已删除。
`tools/calibrate_north_auto.py` 保留下来做回归验证：它现在只报告是否与写死的值一致。

顺带记一个换算关系，以后换算向会用到：`heading` 内部是弧度，定义在
`src/game/game.h:26` 的 `atan2(forward.Y, forward.X)`；它与罗盘方位角 `b` 的关系是
`heading = b - 90°`。

## 已修复：`worldToDisc()` 把 ahead 和 right 两轴写反了

老代码算的是 `cos(-heading)/sin(-heading)` 的旋转，代数上等价于
`px = ahead`、`py = right`，但随后 `outX = px`、`outY = -py`，于是
**「前方」被写进了屏幕 X、「右方」被写进了屏幕 Y**，两轴互换。

正确写法是 UE 平面基向量的点积：

```
ahead = dx*cos(h) + dy*sin(h)
right = -dx*sin(h) + dy*cos(h)
outX  = right * scale     // 右 → 屏幕 +X
outY  = -ahead * scale    // 前 → 屏幕 -Y（玩家永远朝上）
```

### 这个 bug 的性质（都经过数值验证，别再凭印象说）

- `det(old) = -1`、`det(new) = +1` → 老版本是**镜像**，不是旋转错。
- 镜像轴是 45°/225°。所以实际画面误差**不是恒定的**，而是在 0°~180° 之间变化：
  罗盘 45°(NE) 和 225°(SW) 处**恰好完全正确**，135°(SE) 和 315°(NW) 处**完全镜像反了（180°）**，
  正南北东西四个方向上错 90°。
- 已交付的那一版还叠加了 `northIsNegativeY = false`（即按 +Y 算北），
  所以"玩家实际看到的错误"= (老变换 + 北=+Y) 对比 (新变换 + 北=-Y)，就是上表。
  实测表可直接跑 `tools/table_error.py` 复现。

### 为什么会一路混过三道检查

先前 44-51 行那次像素核对，量到 N 在 309.0°，与"老代码 + 北=+Y"的预测**完全一致**，
于是被判为正确。问题在于那是**自洽性检查**：实测像素和代码推算都基于同一个错变换，
当然一致。三种检查都验不出它：

- 目视：那时候罗盘 39°，离镜像轴 45° 只差 6°，误差只有 12°，看起来"就是对的"。
- 像素核对：如上，自洽不等于正确。
- 日志复核：heading 数值本身没错，错的是拿它做的映射。

所以它必须有个单测。`tools/test_geom.cpp` 就是为此写的，已挂在 `add_test(NAME geom)`。

### 关于我自己在这一节里的反复

这一节我改了三遍，两次数值说错，记下来免得下次又踩：

1. 先说"h=-51° 时只差 3°" —— 单位混用（把罗盘度当弧度 heading 传入）算出的假象。
2. 再说"恒定错 90°" —— 用 `acos` 求夹角时忘了缩放因子，全表被钳成 90°。
3. 最终结论：镜像，误差 0~180°，零点在 45°/225°，由 `det=-1` 与逐点比对确认。

教训：判断"两个变换差多少"这类问题，必须先把单位和量纲钉死，再用一个可独立验证的
判据（这里是行列式符号）来定性，最后才谈数值。

## 已绕过：`DisplaySize` 读到 3840x2160，但客户端只有 1706x1066

模组日志打的是 `display 3840x2160`，实测客户端 1706x1066。
活进程探针（`tools/probe_io.py`）读 `*GImGui`：

```
+0x0008  (0.000, 0.000)      <- ImGuiIO::DisplaySize 该在的位置
+0x0010  (2560.000, 1600.000)
```

0x08 是空的，0x10 有一对可疑的数。要么这个 ImGui 版本的 `ImGuiIO` 布局
和我假设的不同，要么 `GImGui` 在切关卡时换过上下文，要么日志里那个
3840x2160 是更早某次读到的值被缓存住了（`beginFrame()` 只在
`> 1.0f` 时覆盖，一旦写进去就不会退回）。

**本轮的处理：不去猜 `ImGuiIO` 的布局，直接问窗口。** `Painter::beginFrame()`
现在先用 `GetClientRect` 量游戏自己那个窗口（同进程、可见、客户区面积最大），
量不到才退回 ImGui。理由很直接：圆盘按 220 单位画出来实测 219 px 宽，
窗口客户区是唯一有实测支撑的尺寸来源，而 ImGui 那边的数的出处本来就没弄明白。

句柄缓存住并用 `IsWindow` 复核 —— 切显示模式时游戏会重建窗口。
日志现在会写明尺寸来自 window 还是 ImGui，下次再对不上就不用猜是哪个。

**仍然未解：`*GImGui + 0x08` 为什么是空的。** 现在不挡路了，但那是
「ImGui 内部状态在别的地址」的证据，以后要读 `ImGuiIO` 的其他字段还会撞上。

## 实机复核：圆盘与北向都对上了（build 142521）

在游戏里截了两张静止帧，覆盖两个相隔 39° 的朝向。第一张是菜单里
（`tools/calib_menu.png`，玩家静止在 `X -3178.3 Y 4310.8 Z -11.1`，
`heading=-51.0 deg`，即罗盘 `38.9°`），用 `tools/measure_north.py` 量：

| | 值 |
|---|---|
| 圆盘拟合圆心 / 半径 | (126.49, 126.50) / 109.36 px |
| 拟合残差 | 中位数 0.29 px，p90 0.50 px |
| 北点质心 | (58.5, 42.5)，距圆心 108.1 px（半径的 0.988） |
| 实测方位角 | **321.0°**（从正上方顺时针） |
| 新变换 + 北=-Y 的预测 | 321.0° |
| 旧变换 + 北=+Y 的预测 | 309.0° |

**321.0 不是近似吻合，是把旧版本排除掉的判据** —— 两者差 12°，正是罗盘 39°
贴近镜像轴 45° 时那个「只差 12°、肉眼像抖了一下」的残差。圆盘直径 218.7 px
与配置 `size=220 / margin=16` 的 220/126 一致，也顺带证实了按窗口客户区取尺寸
（`c46931e`）是对的。

`tools/measure_north.py` 为此改了三处（原来那版会把结果量歪）：

1. 圆盘不再取 bbox。读数行「DEPTH 11 m / X -3178 …」的抗锯齿像素是 (161,160,160)，
   正好落在 TOL=22 的边框色容差内，把 bbox 往下拉了 122 px，圆心因此偏低 6.4 px。
   现在取边框色的最大连通域再最小二乘拟合圆。
2. 北点不再把点与 `N` 字母平均。两者通常分开成两个连通域，字母在点外侧，
   (56.4,29.5) 与点 (58.5,42.5) 混算会把质心拉向圆内。但**只在 `N` 不朝正上方时分开**：
   朝北时字母与点接触成一个连通域，取最大连通域会把质心放到字母上，读出 `1.09 r`
   （见下面第二帧）。现在改成只保留半径 0.90–1.03 这一圈的红像素再求质心。
3. 容差从 22 收到 10。水面帧的天空灰 `(164,160,161)` 与边框色 `(144,160,176)` 只差 20，
   容差 22 时天空贡献 14 465 个「边框像素」，最大连通域变成天空，拟合飞到
   `(301.5, 35.8)`、残差 30 px，北向量出来偏 80°。收紧后两帧都是残差 < 0.4 px。

这三处都是同一个教训：**配色匹配的容差要按「目标色是纯色填充」来定，不能按「看得清」来定**，
而且**任何「取最大连通域」都要先确认目标在那个场景里确实大于干扰物**。

第二帧是在游戏里、面朝北时截的（`tools/calib_north.png`，罗盘 `0.3°`，玩家在
`X -3164.7 Y 4293.7 Z -0.0` 的水面上）：N 点读数 `359.7°`，预测 `359.7°`，误差 `0.0°`。

这一帧比第一帧的判据更强。两帧的取值：

| 帧 | 罗盘 | 新变换预测 | 旧变换预测 | 实测 | 新/旧相差 |
|---|---|---|---|---|---|
| 菜单 | 38.9° | 321.0° | 309.0° | **321.0°** | 12.0° |
| 水面朝北 | 0.3° | 359.7° | 270.3° | **359.7°** | 89.4° |

第一帧两者只差 12°，靠 0.3 px 的测量精度才能分辨；第二帧差 89.4° ——
旧变换会把 N 画到左边（9 点方向）而不是正上方，肉眼一眼就能看出来。
两帧同时成立，北向 = `-Y` 与「forward → 屏幕 -Y、starboard → 屏幕 +X」这两条
都不再有别的解释空间。

用法是 `measure_north.py [截图] [罗盘度数]`，两个都可省略：不带参数时量 `tools/calib_menu.png`，
给罗盘度数就会直接打印实测/期望/误差和 `AGREES` / `DISAGREES`。

## 读数第三行：`HDG <度数> <方位名>`

`Config::showHeading` 默认开。格式 `HDG 061 ENE`：整数罗盘度数 + 16 方位名。
三轴坐标行仍保留，但它是给核对用的调试信息，不是给玩家看的。

三件事值得记下来，因为每一件都是一个已经踩过的坑的镜像：

**换算不是 `bearing = -heading`。** 内部 `heading` 是 `atan2(forward.Y, forward.X)`，
0 指向 **+X（东）**；罗盘 0 指向 **-Y（北）**。所以 `bearing = heading_deg + 90`，
不是取负、也不是加减 180。这个关系现在是一个函数（`geom.h` 的 `compassDegrees()`），
不再是绘制代码里的一句表达式——旧的圆盘变换之所以能错那么久，就是因为它的约定只活在注释里。

**取整必须在取模之前。** 359.7° 四舍五入是 360°，罗盘没有 360°，得印成 `000`。
所以是先 `(int)(bearing + 0.5) % 360`，再用 `%03d` 打印；直接用 `%03.0f` 打浮点会印出 `360`。

**单测用真帧做锚。** `fwd=(0.87 -0.48 0.00) heading=-29.0 deg` 是 09:14:29 那条真实日志，
玩家站在救生舱朝东北。+X 是东、-Y 是北，所以方位角必须落在 61° 附近（ENE）。
四分之一圈或符号错会把它推到 20° 或 150°，而圆盘上的 N 标记照样看着是对的——
这跟 `worldToDisc` 那次是同一个失败形状，所以必须有这个断言。

## 标记层：为什么是 `GetAllActorsOfClass` 而不是 `GUObjectArray`

**静态验证（2026-12-09，游戏未开）。** `tools/verify_markers.py` 把标记层用到的 8 个 RVA
逐一对回二进制：必须落在 `.text`、必须是某个 public symbol 的**起点**（不允许「就近命中」，
那正是地址打错 typo 却看起来很确定的原因）、`GetAllActorsOfClass` 的前导码必须和推导 ABI 时
记下的 17 字节完全一致。8/8 通过。`GetActorLocation` 反汇编进一步坐实了约定：

```
sub  rsp,0x28
mov  rax,[rcx+0x1c0]      ; this->RootComponent，this 在 RCX
movups xmm0,[rax+0x220]   ; 组件的相对平移
...
lea  rax,[rsp]
mov  rax,rdx              ; 出参指针在 RDX，返回它
```

即「成员函数 this 在 RCX、按值返回的 24 字节 `TVector<double>` 走 RDX 隐藏出参」，
和 `game.h` 里 `GetActorLocation(self, out)` 的自由函数声明一致。
`0x041A29C0` 同时挂着 `?GetActorLocation@AActor@@` 和 `?GetTargetLocation@AActor@@`——
MSVC 的相同代码折叠，两个名字一个地址，不是打错。

PLAN.md §4.2 的护栏写着「平时用 `GUObjectArray` 增量比对」。做到这一步时这条被推翻了，
原因不是它做不到，而是它对不齐：

- `GUObjectArray`（RVA `0x0DA7F670`）里每一项是完整的 `UObject`，要判断「这是个信标还是一块石头」
  得先取 `UClass*`、再和候选类逐个比指针——而这个候选类集合本来就要靠类访问器拿。
  也就是说增量遍历省掉的是 `GetAllActorsOfClass` 的开销，却把「每个对象多读两次指针」的成本
  摊到**全部**对象上；世界里有一百多万个对象，Actor 只有其中很少一部分。
- `GetAllActorsOfClass` 内部走的就是引擎自己的 actor 索引，返回的已经是过滤好的结果。
  它是静态函数（`SAX`，返回 void），ABI 已核对：`WorldContextObject`(RCX) /
  `TSubclassOf<AActor>`(RDX，8 字节 `UClass*`) / `TArray<AActor*>`(R8)。
  prologue 里没有跳板改造，**可以直接普通调用，不需要 hook**。
- 所以真正要控制的是**调用频率**，不是换数据源。`MarkerScanner` 每 500ms 扫一次，
  扫完发布快照，渲染线程只读快照。

**`TArray` 的内存必须还给 `FMemory::Free`。** 引擎填完 `TArray<AActor*>` 后那块缓冲区归调用方，
但它是 `FMemory` 分配的，不是 CRT。用 `delete`/`free()` 释放不是「漏一点内存」而是**破坏堆**——
症状会是几十秒后在完全无关的地方崩。已加 `RVA_FMemory_Free`（`?Free@FMemory@@SAXPEAX@Z`）。

**双缓冲，不用锁。** 游戏线程填 `1 - writeIndex_`，然后把 `published_` 用 release store 翻过去；
渲染线程只 acquire 读 `published_`，碰到的那个槽永远不会被写。游戏线程绝不等渲染线程。

**快照带 `origin`，但旋转用实时 `heading`。** 距离是扫描时刻量的，所以圆心必须用同一个点，
否则点和它的距离标签会各说各话。但圆盘是 heading-up 的：玩家箭头和北向标都跟着实时航向转，
如果标记用半秒前的航向旋转，转身时整个标记场会比圆盘慢最多 45°——这是肉眼可见的。
于是分工：**平移用快照的 `origin`，旋转用本帧的 `heading`**。漂移只剩游泳速度 × 0.5s，
在 150m 盘上是几米，看不出来；而旋转滞后是直接错位，必须消掉。

**「是否超出量程」用米判断，不要用像素长度。** 第一版写的是
`lenPx <= radius - 1.5`（给 sqrt 舍入留余量），单测当场抓到：99m/100m 的标记被判成 clamped，
于是被画成空心圈——等于对外宣称「它在量程外，只是方向对」。改成 `metres <= rangeMetres`
就没有讨好舍入的余地了。这个坑和 `worldToDisc` 那次同源：**拿派生量（像素）代替原始量（米）做判断**。

**`AUWEPingMarker` / `ASN2PossessableVehicle` / `ASN2Trident` / `ASN2SubmersibleActor` /
`AUWESculpturalBaseActor` 都用 `_NoRegister` 访问器。** 原因见上一节：它们是 inline 声明不导出，
导出的是 `?Z_Construct_UClass_<Class>_NoRegister@@YAPEAVUClass@@XZ`（函数，返回 `UClass*`，
首次调用时构造）。救生舱没有 `AUWEEscapePod`，只有 `ASN2LifepodManager`（size 744），
且它的 `_NoRegister` 变体解析不到——所以救生舱暂时不在标记层里。

**登录的是类别而不是 Actor 名。** 日志只在第 1 次和每 20 次扫描时打一行
`marker scan #N: K within 400 m (raw beacon=... base=... vehicle=... trident=... sub=...)`，
外加一次 `marker classes: ping=... base=...` 的指针快照。`raw` 是**距离剔除之前**引擎
返回的 actor 数，用来区分「这个类没有实例」和「有实例但都在半径外」——两者的 kept 都是 0，
但该查的地方完全不同。见下一节。
**部分解析失败不致死**：某个类访问器返回 null，`gather()` 跳过那一类，其余照常。
只有全部为 null 时才 WARN 一次并停在那里——没有任何一类能查，扫描没有意义。
这一点是刻意的：将来补丁只改掉 Trident 的名字，不该把信标和基地一起拖下线。

**换关卡必须清空，而不是等下一帧去比位置。** 关卡切换时 `GWorld` 换指针、玩家被丢到原点、
朝向变成单位向量（12:56:49 的日志就是这样）。此时旧世界扫出来的标记不是「稍微偏了一点」，
而是**从一个已经无意义的原点量出来的**——它们会全部落在看着很合理的错位置上，
比空图更危险。所以 `tick()` 记住上一次的 `world`，一变就当场把快照清空并把扫描间隔归零
（立刻重扫，不用等上一关剩下的半秒）。清空走的是同一套双缓冲：先翻 `writeIndex_`，
再清新槽，再发布。

## 标记层为什么一个点都扫不出来：`TSubclassOf` 是按引用传的

实机跑了 9320 次扫描，每次 `0 within 400 m`，不崩、不报错、五个类指针全非空。
三件事叠在一起看着像「游戏里就是没有这些 actor」，实际上是我们调错了。

**先排除掉的嫌疑。** `tools/probe_actors.py` 从进程外只读遍历
`UWorld+0x30 PersistentLevel` 和 `UWorld+0x1C8 Levels`，把 218 个 streamed level 里
**22,777 个能读到类的 actor** 全按类聚合，那五个扫描类命中数**都是 0**。
`tools/probe_objects.py` 再遍历 `GUObjectArray` 的 300,529 个活对象，
五个类**各只有 1 个实例**——就是 CDO（class default object）。
所以第一层结论是对的：**这几类在当前世界里确实没有实例**，`GetAllActorsOfClass`
本身没坏、world 没传错、扫描频率也没问题。问题出在更深一层，而且两层都得修。

**`GetAllActorsOfClass` 的原型对，但传参方式错了。** 修饰名
`...SAXPEBVUObject@@V?$TSubclassOf@VAActor@@@@AEAV?$TArray@PEAVAActor@@...@Z`
确实说第二参是 `TSubclassOf<AActor>` **按值**（8 字节，RCX/RDX/R8 三个寄存器）。
但函数体不信这个：`0x1446D43BD` 把 RDX 存进 `%r14`，紧接着
`0x1446D450F` 就是 `mov (%r14),%rbx` —— **解引用**。之后 `0x1446D4551`
又一次 `cmpq $0x0,(%r14)` 重读同一个位置。8 字节的结构体按值传，进门不该解引用。

真正的判据是调用点。`tools/find_callers.py` 扫出 28 个 `call`，取第一个
`0x144700675` 看上游：

```
144700668:  mov 0x68(%rsp),%rcx     # world context
14470066d:  lea 0x20(%rsp),%rdx     # <-- 类的地址，不是类
144700672:  mov %rsi,%r8            # TArray<AActor*>&
144700675:  call 0x1446d4370
```

`lea` 而不是 `mov`。调用方把**存放类指针的栈槽地址**放进 RDX。
所以 `TSubclassOf` 在这份二进制里是按引用走的，声明成 `const void*` 直接传
`UClass*`，引擎就会把类对象自己的 vtable 指针当成 `UClass*` 用：
非空 → 不早退 → 后面所有比较都是垃圾 → **返回空数组且绝不崩溃**。
和实测的「0 点、无异常」严丝合缝。

修法是让类值先落到内存里再传地址（`markers.cpp` 的 `gather()`）：

```cpp
const void* cls = uclass;
getAllActorsOfClass_(world, &cls, &actors);
```

**顺带补了区分两种 0 的日志。** 原来的 `marker scan #N: 0 within 400 m`
把「这个类没有实例」（raw=0）和「有实例但都在剔除半径外」（raw>0, kept=0）
印成同一句话，正是这次多绕了一圈的原因。现在每行带 `raw beacon= base= vehicle=
trident= sub=`，下次一看就知道该查类名还是该查半径。

**教训。** 修饰名给的是源码层的签名，编译器可以对它做 ABI 上的改动（这里是
`TSubclassOf` 的隐式引用传递）。**能当证据的只有调用点的指令。**
以后凡是给引擎函数写函数指针，先 `find_callers.py` 看一个真实调用方怎么摆寄存器，
再写 `using`。`verify_markers.py` 当时核对了前导码和 `GetActorLocation` 的
RCX/RDX 约定（那条是对的），唯独没核这一条。

## 根因：不是传参，是那五个类根本没有实例

上一节把 `TSubclassOf` 按引用传修的修法是对的，代码也确实是照着改的，但**修完之后
仍然一个点都没有**。因为那个 bug 只是让「查询本身返回空」，而**即使查询正常，结果也是
空**——五个 UClass 在当前世界里各只有 1 个实例，就是 CDO。

真正确凿的证据来自进程外普查（`tools/probe_marker_pick.py`，只读）：

| 类 | 实例数 |
|---|---|
| `UWEPingMarker` / `ASN2PossessableVehicle` / `ASN2Trident` / `ASN2SubmersibleActor` / `AUWESculpturalBaseActor` | 0（各只有一个 CDO） |
| `BP_Beacon_Scannable_C` | 7 |
| `BP_ScannerStationSignal_C` | 54 |
| `BP_NarrativeSignal_C` | 28 |
| `BP_BaseModule_PlatformCenter_01a_C` 等基地模块 | 528（37 个类） |

**游戏用的不是那几个 C++ 类，是蓝图类**：信标是 `BP_Beacon_Scannable_C`，基地是一堆
`BP_BaseModule_*`/`BP_BaseRoom_*` 模块拼出来的，救生舱是 `BP_StaticLifepod_Surface_C`。
而且世界里**一个载具实例都没有**（玩家没造之前就不存在），所以载具类名规则只能先按
`tadpole/trident/submersible/vehicle` 猜着写。

### 改法：不走类查询，直接走 actor 数组，按类名分类

`src/game/markers.cpp` 重写后不再调 `GetAllActorsOfClass`，改为遍历
`UWorld+0x1C8 Levels[] → ULevel+0xA0 Actors[]`，每个 actor 读 `+0x10` 拿 UClass、
`+0x18` 拿 FNameEntryId、`+0x1C0` 拿 RootComponent、`root+0x200+0x20` 拿世界坐标
（`FTransform` 在这版是 large-world-coordinates，`FQuat<double>` 占 32 字节，
translation 在 `+0x20`，读 `+0x10` 会得到 denormal）。

类名→kind 用 2048 槽线性探测表缓存（**每个类只解一次名字**，不是每个 actor 一次）。
名字靠新加的两个符号解：

- `RVA_FName_GetEntry` = `?GetEntry@FName@@SAPEBUFNameEntry@@UFNameEntryId@@@Z` = `0x015CE370`
- `RVA_FNameEntry_GetName` = `?GetName@FNameEntry@@QEBAXAEAY0EAA@_W@Z` = `0x015D11F0`

**一个必须写下来的坑：名字要从 `cls + 0x18` 读，不是 `actor + 0x18`。**
actor 自己的 FName 是实例标签（`BP_Beacon_Scannable_C_3`），带 `_数字` 后缀，
看起来很像对的、实际会把分类表打歪。第一版就是这么写的，靠
`tools/simulate_scan.py` 与 C++ 逐行对照才发现。

### 别的几处同类修正

- **数组满时的越界**：旧的 `gather()` 在 `written == room` 时仍 `return written`，
  调用方 `total += ...` 之后 `total` 就超过 `kMaxMarkers`，下一次 `out + total` 越界。
  现在 `publish()` 数组满时**替换最远的那个**并返回原 count，永不超容量——按数组顺序
  截断会把 20 米外的信标丢掉、留下 300 米外的基地。
- **聚类按种子不按质心**：基地模块用「离种子 40 m 内」归并，而不是「离当前质心 40 m」。
  质心会随加入的模块移动，一堵长墙会慢慢把质心拖过海床、吞掉隔壁基地。
  聚类还按 kind 分开，否则挨着基地的残骸内部件会被并进基地、把基地的点拖走。
- **噪声收紧**：救生舱里的床/储物柜/灯/制造机/终端都带 `lifepod` 字样且都挤在几米内，
  会把真正的那一个点埋掉，全部排除；残骸的 6 个内部件聚成 1 个点，不然是 6 个重叠环。

### 配置文件的往返 bug

`sn2minimap.json` 第 49 行报 `unsupported value`。原因是**写出去的和读回来的不是同一种语法**：
`configfile.cpp` 的 `appendColour()` 用 `appendKey()` 写 `"colBackground": #080A10D0,`
（裸的十六进制、不带引号），而 `json.cpp` 只认 JSON 的值类型。
模组给自己写的模板文件，自己读不回来——用户改的颜色下次启动会**静默退回默认值**。
现在解析器接受裸 `#RRGGBB`/`#RRGGBBAA`，存成字符串（正是颜色读取方期望的类型），
位数不对或非十六进制仍然报错。`tools/test_json.cpp` 补了对应断言。

### 验证方式（DLL 被游戏占用时也能验）

`tools/simulate_scan.py` 用 Python 逐行复现 `markers.cpp` 的算法，读同一份进程内存，
打印圆盘会画出的点。实测（pid 29900，玩家 `(-3372.0, 4332.3, 2.6)` m）：

```
raw counts: {'base': 458, 'beacon': 98}
clusters: 8  (bases=7, wrecks=1)
markers published: 56 / 96
  beacon       2.1 m   ( -337189.8,   433406.9,     144.4)
  beacon      74.8 m   ( -332771.8,   439177.4,    -756.0)
  base        81.3 m   ( -332558.4,   439819.0,    -818.2)
  ...
```

有了这个，改分类规则不必每次重开游戏：先 `tools/check_classify.py` 拿 356 个真实类名
过一遍规则，再 `simulate_scan.py` 看坐标，最后才构建部署。

## 下次开工的顺序

1. ~~静止帧标定北向~~ —— 已由行走实测确认 `-Y`，开关已删。
2. ~~`DisplaySize` 尺寸不对~~ —— 已绕过（改读窗口客户区）。仍不知 `*GImGui+0x08` 为何是空。
3. ~~进游戏复核圆盘~~ —— 已在 build 142521 上实测，见上一节：321.0° 与预测一致。
   若要再验，转几个方向各截一张，`measure_north.py <图> <罗盘度>` 逐张对。
4. ~~坐标行加上「朝向」或「已走距离」之类更有用的字段~~ —— 已加 `HDG` 行（罗盘度数 + 16 方位名），见上一节。
5. ~~标记层（信标、救生舱、基地）~~ —— 第二轮重写完成，见上一节。
   不再查 UClass，改为遍历 actor 数组按**蓝图类名**分类。`simulate_scan.py` 在真实
   进程内存上验证过（96 个点里发布 56 个），三个单测全过。
   实机已验证：`marker scan #11040: 59 shown, 59 in range within 400 m
   (actors=19916 rawBeacons=99 basePieces=459 bases=8 rawVehicles=7 vehicles=1 classes=380)`。

   载具类名是猜的（`tadpole`/`trident`/`submersible`/`vehicle`），当前世界 0 个实例，
   造一艘才知道对不对。救生舱同理（`BP_StaticLifepod_Surface_C`，未实测）。

6. **插件化改造** —— 已从 `tbs.dll` 代理迁到 SN2Loader 插件，**实机验证通过**：
   - `build/sn2-minimap.dll`（374272 B）+ 仓库根 `mod.json`
   - 部署目标改为 `mods/sn2-minimap/`（`tools/deploy.py`，双击 `deploy.bat` 亦可）
   - `tbs.dll` 代理、自带 MinHook、`smoke_test` 全部移除
   - 验证结果（PID 31164，21:59:57 启动）：

     ```
     [loader] plugin scan complete: 2 loaded, 0 failed, 0 rejected
     [loader] loader ready: 2 plugin(s), 17 command(s)
     [sn2-minimap] registered world tick callback
     [sn2-minimap] plugin ready: disc + markers + readout active
     [loader] marker scan #480: 59 shown, 59 in range within 400 m
              (actors=19820 rawBeacons=99 basePieces=459 bases=8 rawVehicles=7 vehicles=1 classes=358)
     [loader] player raw: X=-3371.8 Y=4333.5 Z=2.3 (m) fwd=(0.81 -0.59 0.00) heading=-36.1 deg
     ```

     标记数与旧代理版完全一致（59/99/459/8/7/1），说明搬迁没有改变行为。
   - 上一轮踩过的坑：`dwmapi.dll` 和 `mods/` 都落在游戏启动**之后**，
     加载器一次都没跑起来 —— 部署完必须确认游戏是重新启动的，不是旧进程
   - 遗留：主菜单阶段 `pawn ... has no usable location` → 坐标全零、`rawBeacons=0`。
     这是主菜单场景（`actors≈436 classes≈59`）的正常表现，进存档后立刻转真实值；
     以后看到「进游戏没标记」先确认 `actors` 是四位数而不是四百。

7. ~~之后是地形（PLAN.md §4.3 的 T1 方案：读 `LandscapeComponent` 高度图）~~
   —— **已落地，但走的不是 T1**：`ALandscapeProxy::GetHeightAtLocation` 在线采样。
   两条原计划（读高度图 / 射线网格）都被实测否掉，详见 PLAN.md §4.3 与下一节。

## 地形：为什么最后是「在线问引擎」，以及外圈为什么该是空的

`PLAN.md` §4.3 原来写了两条路，**都被实测堵死**，别再回头试：

- 读 `HeightmapTexture`（T1）：要 `ULandscapeInfo`/`ULandscapeComponent` 成员偏移，
  `LF_FIELDLIST` 解析器始终没跑通；且还要处理 mip、压缩格式、组件拼接。
- 射线网格（T2）：`UWorld::LineTraceSingleByChannel` RVA `0x04431800`，channel=0 恒
  `hit=false`，channel=3 时远程线程起不来 → `TypeError: cannot unpack non-iterable NoneType`。
- cooked collision heightfield：`probe_collision_heights.py` 报 `0 heightfield collision
  components seen`，`CachedHeightFieldSamples` 这个路径在本 build 不存在。

### 换成 `GetHeightAtLocation` 之后必须记住的三件事

1. **ABI 是隐藏出参形式**：`void f(this, TOptional<float>* out, const FVector* loc, int source)`
   —— `RCX=this, RDX=out, R8=location, R9d=source`。`TOptional<float>` 8 字节
   （`+0` float、`+4` uint8 isSet）。
2. **`source` 必须是 2**（`EHeightfieldSource::Complex`）。`1`（Simple）在 Test 配置下
   每个点都返回「未设置」，因为简单碰撞高度场没为这个配置构建。
3. **返回的已经是世界 Z**，不要再加 actor 的 Z。最早那版加了 landscape 根的 Z，
   用 408 个贴地 actor 一比就露馅（`median residual 0.0 m` 说明不该加）。

### 两个族不能用同一个高度值糊过去

```
terrain group 0: 4 proxies, comps=4, -296.2 m at the player
terrain group 1: 13 proxies, comps=1, -16.2 m at the player
```

对照 402 个贴地 actor：`comps=1` 族 `median 0.0 m / sd 13.3 m`（真海床），
`comps=4` 族 `median -272.9 m / sd 42.9 m` —— **差值不是常数**（`probe_family_delta.py`：
同一 XY 两族差 `min -306.5 max -170.3`），**不能平移补偿**。

但 `comps=1` 族只在玩家周围约 260 m 内回答（`probe_family_coverage.py`：57 个点上
`f1 17/57  f4 43/57`），而 280 m 外**没有任何贴地 actor** 可以用来判决深族对不对
（`probe_outer_anchors.py 280` → `0 anchors beyond 280 m`）。

所以定下的规则是：**问所有族、取最高的面**。俯视图该显示最上面的地板；近处浅族赢，
远处只剩深族、它给的超深值没有独立证据可反驳 —— 实测 250/400 m 档圆盘本体里的地形连续
无裂缝，只有最外圈（>400 m）留白。**留白是正确的，不是待修的 bug。**

### 一条容易误判的日志

主菜单自己的背景世界也会打印 `terrain group`/`terrain grid`，`fill stopped` 也会在菜单里
出现一次。所以「进没进存档」只能看 `world changed` + `player raw: X=...` 是否非零，
不能看地形那几行。`tools/enter_world.py` 就是按这条写的。

## 截图工具必须先声明 DPI 感知

`tools/capture_window.py` 原来不调 `SetProcessDpiAwareness`，于是在 150% 缩放的
Windows 上 `GetWindowRect` 报的是**虚拟化**坐标（1707x1067），而游戏实际跑在
2560x1600 —— `ImageGrab` 只截到屏幕左上角那 1707x1067 个**物理**像素。

后果是**右/下边缘锚定的 UI 完全拍不到**，看起来像「圆盘消失了」。查这个坑花了
一整轮：先怀疑 `painter.width()` 算错、把 `anchorRight` 改成 false 才发现圆盘好
好的在左上角，这才反推到是截图范围的问题。

现在脚本开头就调 `shcore.SetProcessDpiAwareness(2)`（回退 `user32.SetProcessDPIAware`），
`GetWindowRect` 报 2560x1600，截全屏正常。**以后凡是「UI 不见了」先量一下
`capture_full.png` 的尺寸是否等于 `GetSystemMetrics`**。

同时记下判定滤镜：`windows-dev` 这轮**不要**给圆盘加顶部留白 —— 我一度加了
`topMargin=72` 躲游戏自带的 `GPU/CPU/延迟` 状态条，用户明确说「可以不需要留白」，
已回退（`Config` 里没有 `topMargin` 字段，`layoutFor` 用 `r + cfg.margin`）。

## 部署时间必须早于进程启动，而不是「文件在就行」

插件版排查了一个假问题：游戏里确实出现了 59 个标记黄点，于是判断「标记层跑起来了」。
其实那是**旧 `tbs.dll` 代理版**画的。

判据是进程启动时刻 vs 文件落盘时刻：

```
游戏进程 PID 3080 启动于 19:59:13
dwmapi.dll（加载器）   21:00 落盘   <- 晚于启动
mods/（两个插件）      20:54 落盘   <- 晚于启动
logs/、config/         21:00 建目录，至今为空
```

`logs/` 空是决定性证据：加载器只要跑过就一定会写 `loader.log`。文件都在、游戏也在跑、
功能也看得见，但加载器从未加载。用 `Get-Process -Id <pid> | Select -ExpandProperty
Modules` 直接看已映射模块更快：那一刻 `dwmapi.dll` 的 `FileName` 是
`C:\windows\SYSTEM32\dwmapi.dll`（系统正版），不是游戏目录里那份代理。

**以后验证部署：先比 `(Get-Process).StartTime` 与目标文件的 `LastWriteTime`，再比
模块列表里的 `FileName`。** 只看「文件存在」和「功能有反应」会得出相反结论。

顺带两条清理规矩：
- 旧代理版的 `sn2minimap.json` 留在游戏根目录会被误当成现在生效的配置。插件版读的是
  `mods\sn2-minimap\sn2minimap.json`，根目录那份是孤儿，删掉。
- `tbs.dll` 被旧进程锁住时 `mv` 成 `tbs.dll.old` 可行、`rm` 不行。但**新版本根本不需
  要它**，所以正确的修法是删掉而不是改名留着。

## 标签聚类

`minimap.cpp` 的标签 pass 里加了一层聚类：已经放过标签的**锚点**（`slot.x/slot.y`，
不是被挪动后的文字框）距离小于 `kClusterPixels = 14.0f` 就跳过。原因是一艘蝌蚪号
带底盘会出 4 个几乎同点的标记，各印一个 `16m/15m/15m/13m`，在盘心叠成一梯子。
按距离升序排列后「先到先得」正好留下最近的、也就是玩家真正在看的那个数。


## 圆盘上的鼠标：判定必须在事件当刻

三个输入（点、滚轮、按住拖动）都走 `ui/mousehook.cpp` 的 `WH_MOUSE_LL` 钩子。
钩子在盘内 `return 1` 吞掉消息，盘外 `CallNextHookEx` 放行；`src/plugin.cpp` 每帧用
`minimapDiscGeometry()` 把当前圆（**屏幕**坐标）发布给钩子，所以「吞的范围」和
「画的范围」是同一份算术。

**教训一：判定不能在几帧之后重算。** `settingsTick` 曾经在收到 `pointer.wheel` 之后
自己判「地图可见 && 没被游戏抢走鼠标」就缩放，而钩子在**盘外也记了滚轮**（两个
`WM_MOUSEWHEEL` 分支各记一次），结果是「盘外滚轮也改档位」。把未吞键分支的记录删掉、
只让钩子在盘内记，缩放才和吞键同源。滚轮事件发生时指针在哪，只有钩子知道 —— 绘图时
再问一次指针位置，指针早就移开了。

**教训二：`PlayerState::heading` 是弧度。** `atan2(forward.Y, forward.X)` 的结果，
`map click` 那行日志最初把它按 `%.2f deg` 打出来，`-1.40 deg` 看着像角度，实际上
是 `-80.2°`。测试按「日志里的 deg」反推期望值时算出假 MISMATCH —— 投影本身是对的
（按弧度手算 `(83.6, 23.0)`，日志 `(83.7, 22.6)`）。现在日志已经乘 `180/π`。

**教训三：吞移动只在按住时。** 光标只是「停在盘上」就把 `WM_MOUSEMOVE` 吞掉，会让
玩家在盘上按住右键转视角时相机卡死 —— 比原来「拖地图会转视角」更糟。

**教训四：吞掉 `WM_MOUSEMOVE` 会冻结系统光标，于是「拖动」在别处看起来像「点击」。**
（2026-12-12，大地图插标记时撞上）钩子 `return 1` 之后消息到不了输入队列，
`GetCursorPos` 在整个按压期间一直返回**按下那一刻**的位置，抬起才跳到终点。
于是 `bigMapTick` 拿两帧光标算出的位移恒为 0，`moved <= kClickSlopPx` 永远成立 ——
**每次平移都插一个标记**。探针确认：不按压时 `mouse_event(MOUSEEVENTF_MOVE, 30,-15)`
光标走 96 px；按住后连续 12 次 MOVE，`GetCursorPos` 一动不动。

修法是「谁见过移动就用谁的坐标」：钩子在**所有** `WM_MOUSEMOVE`（吞不吞都算）里存
`info->pt` 和 `GetTickCount64()`，`mouseHookPoll` 只在**最近 250 ms 内**见过移动时才用钩子
坐标，否则退回 `GetCursorPos`。

**判据必须是「新鲜」而不是「正在吞」** —— 第一版写成了后者，照样失败：清掉 swallow 位的
正是判定点击的那一帧，那一帧读回的还是冻结的 `GetCursorPos`。而 250 ms 的窗口让钩子没装、
线程卡住时能自己退回系统光标，不会把指针永久冻在屏上。

顺带一条设计确认：大地图内按住拖动时相机也不转（`SetIgnoreLookInput` 同样生效），
所以「拖动期间光标不动」在画面上看不出来；它唯一的症状就是那一下多余的落点。

**视角门控**：`AController::SetIgnoreLookInput`（`0x045846B0`，只把 `+0x37a` 的计数器
加减一）能真正挡住 `AddYawInput`，因为 `IsLookInputIgnored()` 在它开头就被检查。
`WH_MOUSE_LL` 挡不住视角 —— 游戏读的是 raw input，比任何窗口消息都早。这个门控的
坑是它自己：安全网（`GetAsyncKeyState` 发现按键早抬起）如果在「按下」那一帧也触发，
就会把刚上的锁立刻解开，实测表现为「一点效果都没有」。修好之后 `control` 拖动
`+15.80°`、盘内拖动 `0.00°`。

**为什么反复误判「门控没生效」**（2026-12-11 结案，三段假证据全部来自测量方法）：

1. **测试脚本没有 DPI 感知。** 当时用一次性脚本量，进程是 DPI-unaware 的，
   `SetCursorPos(2384,176)` 落在缩放后的坐标上，按压根本没压到盘内 —— 于是钩子没吞、
   `SetIgnoreLookInput` 没调用、相机照转。`tools/_click.py` / `_focus.py` 里早就有
   `SetProcessDpiAwarenessContext(-4)`，绕开它们自己写脚本就会漏掉。
2. **读数取的是滑行之前的值。** `glide_to` 用相对移动，移动光标本身就在转视角，而
   `player raw:` 每 ~2 s 才打一行，按下前读到的航向是旧的，抬起后读到的那一行把
   「滑行造成的那次转动」算进了拖动里，量出 2.4° 的假泄漏。`test_looklock.py` 现在用
   `settle()`：连续两次采样相同才算稳定。
3. **相机真的会死，但和门控无关。** 窗口失活后 UE 不再把 look delta 喂给 controller，
   并且**不会自己恢复**；表现是键盘能走、鼠标完全不转。之前 `alt-tab` 往返一次即复现，
   点一下左键立刻恢复（也解释了 10:18:44 航向突然跳变）。这不是门控卡住，恰恰相反：
   门控状态一直是 0。所以测试必须先 `wake()` 证明「视角输入是活的」，再谈盘内。

**最终判据**（`tools/test_looklock.py`，一跑三行）：`wake` 航向必须动 → 盘内拖动
必须不动 → 盘外对照必须动。另外直接 `ReadProcessMemory` 读 `AController+0x37a`：
盘内拖动时该字节 = 1（锁着），盘外 = 0。2026-12-11 实机：
`wake +10.9°` / 盘内 `0.00°`（counter 1）/ 盘外 `+15.70°`（counter 0）→ PASS。

**测试脚本自身的坑**（`tools/test_map_click.py`）：
- `glide_to` 用相对移动，移动光标本身会转视角 → 点击前读到的航向已经过期。所以断言
  要拿**日志里和点击一起打出来的**航向和原点，而不是事先另读一次。
- `last_zoom()` 原来只读 16 KB 尾巴。缩放只在档位真的变化时才打一行，两次测试之间隔着
  上千行 `player raw`，于是读到 `None`，`after_out != None` 假失败。现在读 256 KB。


## 全屏大地图：为什么是「烤成调色板位图」而不是贴一张图

`M` 打开的全屏地图有三层：底图、wiki 的点、玩家自己。底图这一层踩的坑最多，
因为**绘制层根本没有纹理接口** —— `render/draw.h` 的 `Painter` 只声明矩形、圆、
线、文字，`ImDrawList::AddImage` 是刻意不碰的（那要管纹理的创建与释放，也就把
加载器的职责搬进了插件）。所以地图只能是「本来就能画出来的东西」。

### 2026-12-22 投影更正

以下旧记录中的 `pixelY` 拟合描述的是数据字段，其方向与 Wiki 标准地图的屏幕行号相反。
网站优先用 `gameToWikiLatLng(x, y)`，然后由 `createWikiCrs()` 投影到瓦片。
v0.5.2 统一采用左上角为最小 X、最小 Y 的北向上投影，移除了 Wiki 点位的单独镜像。
下文曾将底图上沿判为南方，并推断焦油平原残骸处缺图，两项结论均已撤回。
以 [验证记录](VALIDATION.md) 的四处地标和瓦片对照为准。

### 旧版 pixelX 和 pixelY 字段拟合

`tools/wikimap/markers.json` 的 8135 个点同时带世界坐标和 wiki 像素坐标，最小二乘
拟合出来的仿射是**纯轴对齐**的（交叉项 1e-9 量级，可以当零）：

```
pixelX =  0.017498779 * x  - 1.869e-09 * y + 6769.229
pixelY = -2.591e-10 * x  - 0.017498777 * y + 10431.721
worst residual 0.005 px   rms 0.003 px
x/y 尺度比 0.999999885  (格子是方的)
```

`0.0174987...` 的倒数就是 **57.147 cm/像素**，全图 11466.9 px 见方 = 327,680 cm。
这四个角（`kMapMinX = -386840`、`kMapMinY = 268460`、`kMapMaxX = -59160`、
`kMapMaxY = 596140`）写死在 `src/render/mapasset.h`，**所有**投影都过它们 ——
让它「大概对」比让它错得可复现更糟，所以这里不留任何再推导的分支。

y 轴是反的（世界 +Y 向北，图像 +Y 向下），这不是 bug，是拟合结果；`worldToScreenImpl`
一处处理，别在调用点各自取反。

### 文件格式：一格一个字节

源图是 wiki 的合成 webp。烤的流程（`tools/bake_map.py`）：

1. 解码，降采样成**六级** 128 / 256 / 512 / 1024 / 2048 / 4096；
2. 六级共用**一个 256 色调色板**，不是每级一套 —— 同一片水在两个层级是同一个索引，
   换级时接缝不会变成色阶；
3. 每级写出 `size*size` 个 `u8` 索引，块级 MSZIP 压缩（压不小的块原样存，
   判据是 `storedBytes == rawBytes`，精确比较不是启发式）；
4. 再带一张 456 个点的表（世界坐标 + 类别 + 名字 UTF-8）。

产出 `assets/sn2map.bin`，4.81 MB（v0.3.3 起）。运行时不解码任何东西，直接读字节。

第 6 级 4096 是 v0.3.1 加的：源图 5734 见方，原来的顶档 2048 只有 1.6 m/texel，
在 1.00 m/px 缩放下一个 8 px 色块要盖 8 m 地面却只能采到 1.6 m 的精度，近看糊成
马赛克。补到 4096 后是 0.8 m/texel，1.00 m/px 刚好 1:1，色块消失。代价是资产
1.13→3.08 MB、常驻内存 5.5→22 MB，矩形数几乎不变（同一缩放档 6299 vs 6185）。

调色板 v0.3.3 从 64 提到 256：源图有约 40 万种颜色，64 色会出色带断层。索引本来
就是一个字节，所以资产只多 192→768 字节的调色板。实测 1024² 上 MAE 从 **3.93**
降到 **2.00**。

### MSZIP 只能用 Windows 自己的压缩 API

这条是那天下午的主要花费。`zlib.compressobj(wbits=-15)` 拼进 MSZIP 帧的两种
写法（每块一个独立的 32 KB deflate 成员；一条流每块 `Z_SYNC_FLUSH`）都被
`CreateDecompressor` 以 **error 605** 拒绝。也就是说 python 写出来的帧，Windows
不认。于是烤图分成两个程序：python 负责它独占的 webp 解码，`tools/bake_compress.cpp`
负责 `Compress(COMPRESS_ALGORITHM_MSZIP, ...)`，运行时的读端再多依赖一个系统库
`cabinet.dll`（`CreateDecompressor` / `Decompress` 在里面，zlib 里没有）。

`bake_compress` 的 `--verify` 会逐块用**新建的解压器**解回来比对 —— 和运行时同一路径。
没有它，烤出垃圾也照样 exit 0。

### 一张面板画不完：16 位索引与 2D 合并

第一次实机的地图是**半张**：左半截黑、中间一条窄的有图、右上右下大片黑。这不是
采样错位，是 ImGui 的 `ImDrawList` 索引缓冲只有 16 位（16383 个四边形），超了之后
它**静默停止发几何**，不报错。所以：

- 加 `Painter::drawListStats()`，按 PDB 的布局读 `VtxBuffer.Size` / `IdxBuffer.Size` /
  `CmdBuffer.Size` / `_VtxCurrentIdx` / `Flags`（偏移 `+0x20/+0x10/+0x00/+0x34/+0x30`），
  面板开着时每 30 帧打一行。**「合并得太烂」和「几何被丢了」只有这行日志能分开** ——
  两者都表现为图上缺一块。
- 合并本身是 `src/ui/basemap.h` 的 `mergeRects()`：一个格子向右吃同色 run，然后
  整行往下扩，扩不动就落一个矩形。纯函数、无 ImGui、可单测。
- 预算 `kMaxBasemapRects = 12000`（`src/ui/bigmap.cpp`），不是 16383 —— 圆盘、标记、
  游戏自己的 HUD 和加载器都在同一个 draw list 里。
- 落不进预算就把块从 8 px 按 **1.5x** 逐级放粗（最多 6 次）。1.5 而不是 2：
  12 px 和 16 px 在海岸线上看得出来。第一次成功的块大小按 zoom 缓存
  （`BlockHint`），稳态不再重搜。
- **放不进去就整帧不画 + 一条 WARN**。画半张会被误读成采样 bug，空一帧不会。

实测（`tools/test_basemap_asset.cpp`，2560×1600 面板、真实 `sn2map.bin`）：

```
0.05 m/px:  1146 rects @ 8.0 px blocks   (1 attempt)
0.10 m/px:  5346 rects @ 8.0 px blocks   (1 attempt)
0.20 m/px:  6261 rects @ 18 px blocks    (3 attempts)
1.00 m/px:  6182 rects @ 18 px blocks    (3 attempts)
1.33 m/px: 11456 rects @ 12 px blocks    (2 attempts)   <- 最坏
3.00 m/px:  8863 rects @ 8.0 px blocks   (1 attempt)
```

两个数字值得记住：**裸 8 px 在 1.00 m/px 要 25669 个矩形**（预算的两倍多），所以
「固定块大小」这条路是死的，必须靠重试循环；而 1.33 m/px 反而比 1.00 更贵，因为
那一段的比例正好让每个格子的颜色都在边界上 —— 矩形数不是尺度的单调函数，
**不能用「放大就变便宜」来推**。

### 后续：16 位索引这条线在 v0.3.1 又炸了一次，而「分批」是死路

4096 档上线后，近看确实清楚了，但**放大到 0.33 m/px 附近整块面板撕裂**：左上角
三角色块、地图被拉成斜向条带、右下大片黑。日志一句话定案：

```
drawlist: vtx 74462 idx 133329 cmd 1 curidx 74462 flags 0x7
```

`vtx 74462 > 65535`。上一节写的「静默停止发几何」这次换了个表现（撕裂而不是缺块），
但根因同一个：单 draw command 的索引是 16 位。

**第一个想法（分批绘制）为什么不可行。** 直觉是「顶点超了就让 ImGui 切几个 draw
command」。翻 `AddDrawCmd` 的反汇编（RVA `0x05FDE7F0`）才发现它**只把
`_CmdHeader` 封口写进 `CmdBuffer`，不重置 `_VtxCurrentIdx`（+0x34）**。真正分批的是
`PrimReserve`（RVA `0x060937F0`）里的自救逻辑：溢出时判
`ImDrawListFlags_AllowVtxOffset`（`0x8`），置位才清零 `_VtxCurrentIdx` 并把
`vtx_count` 写进 `_CmdHeader.VtxOffset`。所以**手调 `AddDrawCmd` 一点用没有**。

那就置 `AllowVtxOffset`。改了 `Painter::beginFrame` 每帧置位，实机日志：

```
draw list flags 0x7 -> 0xF; io.BackendFlags 0x0 (RendererHasVtxOffset CLEAR)
```

`io.BackendFlags == 0x0` —— 游戏自己的 ImGui 后端**从来没声明
`ImGuiBackendFlags_RendererHasVtxOffset`**，渲染时直接忽略 `ImDrawCmd::VtxOffset`。
ImGui 确实切出了 2 个 command（`cmd 2 curidx 15446`），但第二个 command 的索引
`0..15446` 会指到顶点缓冲第 0..15446 个顶点（把面板左上角重画到别处），真正的后半段
`15446..80978` 无人引用 —— **比不修还难看**。

结论：**16 位索引无法表达 >65535 的绝对顶点下标，而后端又不接受 VtxOffset 间接层。
唯一的路是把单帧顶点压到 65535 以下。** 这条别再试第二遍。

**那就压预算，先量账。** 在 `bigMapDraw` 里按阶段读 `drawListStats().vertices`，
每换一次缩放打一行（2560×1600 面板实测）：

| 缩放 | 底图矩形 | 底图顶点 | wiki 顶点 | marks | status/bearing | 合计 |
|---|---|---|---|---|---|---|
| 1.21 m/px | 7814 | 31260 | 6064 | 162 | 5448 | 42934 |
| 0.84 m/px（近看带标签） | 3957 | 15832 | 29624 | 650 | 5484 | 51590 |
| 0.48 m/px | 4925 | 19704 | 27064 | 334 | 5464 | 52566 |
| 修复后 0.33 m/px | 5863 | 23456 | 24344 | 18 | 5404 | 53222 ✅ |
| 修复后 0.05 m/px（最远） | 3553 | 14216 | 5108 | 18 | 5388 | 24730 ✅ |

**最反直觉的一条：wiki 中文标签才是最大头**（40 个标签 ≈ 23912 顶点，比整张底图还贵），
不是底图矩形。`Painter::textCjk` 走 GDI 栅格化，每个水平像素 run 一个 `rectFilled`，
5 个汉字 13 px 就几百个 quad。

**改了两处**（`src/ui/bigmap.cpp`）：
1. 删掉 wiki 点的描边圆 `p.circle(sx, sy, 3.0f, 0xC0000000u, 1.0f)` —— 456 点 × 约 40 顶点
   ≈ 20000 顶点，占帧预算三分之一。填充圆（12 顶点）留着，辨识度没变。
2. 标签改成按剩余顶点发：`labelBudget = min(cfg.bigMapMaxLabels, painter.vertexHeadroom() / kLabelVertexCost)`，
   `kLabelVertexCost = 700`（一个 5 字标签的实测成本），`headroom <= 0` 时一个标签都不发。
   配套在 `Painter` 加了 `int vertexHeadroom() const`（`kMaxFrameVertices - VtxBuffer.Size`，
   `kMaxFrameVertices = 65535`）。

另外把 `kMaxBasemapRects` 12000 → 8000。它的注释改成实话：这个数不是「合并质量」的
旋钮，是**顶点预算的伪装** —— 12000 矩形 = 44140 顶点，已经吃掉 73%。

实机判据（不是看截图，是看日志）：`drawlist: vtx 53222 idx 88275 cmd 1 curidx 53222 flags 0x7`
—— 单 command、`flags 0x7`（没有 `AllowVtxOffset`）、顶点 53222 < 65535。截图
`tools/_fix1_small.png`（0.05 m/px）与 `_fix2_small.png`（0.19 m/px）撕裂完全消失，
底图完整，FPS 198 / 192 没掉。

### 合成用例抓不到的那一半

`tools/test_basemap.cpp` 用合成网格咬住合并的语义（全同色 = 1、棋盘 = 每格一个、
单个洞 = 4、对角线 = **22** —— 这个数最初写成 15，实测纠正）。但它咬不住真正的
失败面：矩形数是**这张栅格的色彩布局**的属性。所以 `test_basemap_asset.cpp`
用真实底图和真实面板尺寸再跑一遍，并断言三件事：能落进预算、每格恰好覆盖一次、
粗块必然更少。第二种断言（覆盖完整）是这里的重点 —— 合并少画一格和采样错位在
截图上长得一样。

### 鼠标：面板是一个「装得下矩形的圆」

鼠标钩子只会一个圆（`mouseHookSetConsumeDisc`）。大地图是矩形，所以发布的是
**包含该矩形的最小圆**（半对角）。这样四个角外侧的弧里也会吞掉拖动 —— 那是
愿意付的代价：`M` 一下就能出来，而「从面板上开始拖却转了视角」是静默的。

### 键位

`M` 开大地图，**隐藏圆盘改到 `Shift+M`**。一个键同时干两件不相干的事是掷硬币。
地图开着时它独占键盘和滚轮（`C` 居中到玩家，拖拽平移，滚轮缩放），因为圆盘
这时根本没画在屏上，让它偷偷改自己的缩放档是改一个看不见的东西。

## 玩家自己的标记：一行一条，存档名写在头上

`M` 打开后点一下就落一个点，再点同一个点是**选中**它（半径 `bigMapMarkHitPx`，默认 12 px，
单位是像素不是米 —— 标记是靠把光标放上去来挑的，所以命中范围该跟屏幕走，不跟距离走）。
选中后 `R` 循环 12 个预设名、`F` 循环 8 个颜色、`Delete` 删除、`Esc` 只清选中不关图。
标记圆点 `kUserMarkDotPx = 8` px（原来 5 px，用户报「太小了」后放大；命中半径独立，仍是 12 px）。

### 坐标点管理列表（`L`）

大地图内按 `L` 开关右侧 460 px 宽（最多占面板一半）的列表：标题显示总数，每行画色点、
`#编号 名字 x,y`（米）和一个「删除」按钮，超出可视行数一页最多 15 行并显示 `a-b / n`。
列表和大地图地点标签的字号统一为 `kMarkListFontScale` / `kMapLabelScale` = 1.7×
（13 px→约 22 px，对齐右下角「实验性版本」的 22 px 字高；行高 38、表头 40、页脚 46、
删除按钮宽 70、清空按钮宽 220，均按 1.7× 文本重新定过）。
点行选中（同步地图上的选中态并打日志 `marks: selected #i (list)`），点「删除」直接
`userMarks().remove(index)`。底部「清空全部 (n)」是两段确认：第一次点击武装并把
`markListClearUntil` 设为 `now + 3000` ms，3 秒内再点才调 `userMarks().clear()`，
期间文字变「确认清空」，点列表别处或关闭列表会取消武装。

点击归属：`markListOpen` 时按下若落在列表矩形内，`bigMapTick` 置 `clickListOwned=true`
且不启动拖拽；释放时置 `clickPending=true, clickFromList=true`，`bigMapConsumeClick`
据此把这次点击整笔交给列表（即使松开时光标已飘出列外），不再落到地图上插标记。列表上
的滚轮只滚列表、不缩放地图。`Esc` 在有选中或列表打开时同时清选中并关列表。

测试：`tools/test_usermarks.cpp` 新增 `clear()` 块（清空后文件仅剩头行、重载 0 条、空表
再清返回 0）；`ctest` 12/12 通过。

### 为什么不是一条 JSON 数组

`util/json.h` 只读一个扁平对象，而这里是一个列表。更重要的原因是**崩溃时想留住已经写下的**：
写成「一行一个对象」，文件被截断在任何位置，截断点以上的每一条都还是完整可读的。读回时
接受的就是这个形状 —— 见 `src/ui/usermarks.cpp` 和 `tools/test_usermarks.cpp`。

实测文件（`<Win64>/mods/sn2-minimap/markers_savegame_0.json`）：

```
{"v":1,"save":"savegame_0"}
{"x":-373050.11,"y":464661.87,"z":-716.00,"label":0,"colour":0}
```

第一行是头：`v` 是格式版本，`save` 是它属于哪个存档。**首条标记落盘时头和标记一起写出**，
所以「从无到有」会让文件从不存在直接变成 2 行 —— 这是对的，不是多写了一条。

`label`/`colour` 存的是**下标**，不是字符串。名字只能追加不能重排，否则每个老文件都会
给标记改一遍名。本模组不建 ImGui 窗口（见《全屏大地图》），没有地方打字，所以标记名
只能从预设里挑。

### 存档 id 是怎么认出来的

「最新 mtime 的 `savegame_*.sav`」在 `Saved/SaveGames` 下走一遍目录，取文件名 stem。
PDB 里没有能直接读出存档 GUID 的符号（`UUWESaveGame*` 一族都不可用），所以只能这么猜。

猜错的代价是**静默的**：写进另一个存档的标记，在重载之前和写对的完全一样。所以
状态条右侧一直挂着 `save savegame_0`。认错了就改配置里的 `marksSaveId` ——
**一旦钉住就永不重探**，目录遍历不许覆盖配置文件说的话。

### 键位

`M` 开大地图，**隐藏圆盘改到 `Shift+M`**。一个键同时干两件不相干的事是掷硬币。
地图开着时它独占键盘和滚轮（`C` 居中到玩家，拖拽平移，滚轮缩放），因为圆盘
这时根本没画在屏上，让它偷偷改自己的缩放档是改一个看不见的东西。

## 全屏地图对不上 wiki：不是南北，是红蓝

玩家报「全屏地图对不上 wiki」。第一反应是方向 —— 这张图此前确实南北颠倒过一次。但两个
硬判据证明方向一直是对的，真正的错是把红和蓝画反了。

### 判据一：底图的像素必须逐字节等于调色板里的某个颜色

底图是不透明的矩形，每块填一个精确的调色板项，没有渐变、没有 alpha 混合。所以游戏截图里
底图的像素必须**等于**调色板里的某一项，不是「接近」。`tools/verify_basemap.py` 拿
`assets/sn2map.bin` 的调色板做集合，在底图方块内抽 430336 像素：

- 按 ImGui 的 `0xAABBGGRR` 解 → 精确命中 **424339（98.61%）**
- 按 R,G,B 顺序解 → 精确命中 **0（0.00%）**

修之前这两个数正好反过来（0.00% / 98.04%）。这个判据不需要裁剪对齐、不需要缩放、不依赖
wiki 图的任何性质，只有「是」和「不是」两种结果。

### 判据二：行序

`tools/verify_rows.py` 把 rung 1（256 px，一格 1280 cm）的每个 texel 中心反投到屏幕，读那
一个像素：按代码的行序 54.13%，反过来 2.50%。剩下 43% 落在两种都不是，那是 8 px 绘制块
与 12.8 px texel 错位造成的边缘，不是方向问题。

### 根因

`src/render/mapasset.cpp` 的 `MapAsset::paletteColour`：文件里存的是 R,G,B，而 ImGui 的
颜色是 `0xAABBGGRR`（低字节是红）。原代码把 `rgb[0]`（红）放进 bit16、`rgb[2]`（蓝）
放进低字节，红蓝互换。wiki 的蓝白水域因此在游戏里变成米黄，米黄陆地变成蓝绿 —— 这才是
「对不上 wiki」的主因。

### 我判错的那一次（保留，作为教训）

上一轮我判「底图上下颠倒」，依据是 markers.json 的经纬度：`corr(pixelY, mercatorY) = -1.0000`，
推出图像顶行是南方；而 `sample` 的 `fy = (kMapMaxY - yCm) / cellCm` 把最大 Y（南端）送到
row 0。这两句话都成立，**结论却错** —— 因为它们并不矛盾：图像顶行是南，row 0 也是南，
`sample` 本来就是对的。我把「图像是 south-up」直接读成了「sample 假设 north-up」，中间
少了一步核对。

教训：**相关性能证明「谁是北」，不能证明「代码把北画在哪」**。要判代码，得拿代码的输出和
像素比，那就是判据一、二在做的事。这也是《worldToDisc 把 ahead 和 right 两轴写反》的同一条：
自洽性检查验不出方向错，因为错的变换和它的逆变换永远互相自洽。

## 同一个红蓝错，纹理路径又犯了一次

上一节修的是 `MapAsset::paletteColour`（矩形退路）。但 v0.3.2 把底图改成 `AddImage`
纹理之后，颜色又不对了 —— 而且**同一个错误犯在了另一条路上**。

`src/render/texture.cpp` 把 8 位索引展开成 BGRA 的那段，原文是：

```cpp
out[0] = rgb[0];  // 注释写着 "the same flip paletteColour does"
out[1] = rgb[1];
out[2] = rgb[2];
```

**注释是错的**。`paletteColour` 手工拼的是 `0xFF000000u | (rgb[2] << 16) | (rgb[1] << 8) | rgb[0]`，
红在低字节 —— 那才是对的。这里按原序写进去，等于把红蓝又换回来一次。表现和上一节一模一样：
wiki 的米黄沙地变成淡蓝、深蓝海洋变成褐色。

### 为什么上一节的判据没兜住它

`tools/verify_basemap.py` 检查的是**矩形路径**：它断言底图像素逐字节等于调色板某一项。
纹理路径的像素经过采样和插值，本来就不该逐字节相等，那条判据管不到它。而纹理刚上线时
「看起来还行」是因为**整张图都偏色**，没有正确样本作对照，眼睛分不出。

### 这次的判据：按世界坐标逐像素对齐源图，量 MAE

不用看图。把游戏截图按 `(kMapMinX, kMapMaxX, kMapMinY, kMapMaxY)` 与 `kMapExtentCm`
反投到 `tools/wikimap/simple.webp` 的像素坐标，双线性采样，逐点算平均绝对通道误差：

| 假设 | MAE（2485 个对齐采样点） |
|---|---|
| 原样比较 | **32.80** |
| 红蓝交换后比较 | **10.66** |

一个数字就判完了。修完再对齐（2889 点）：MAE **10.00**，分通道线性拟合
`game = 0.975·src + 0.7`（R，corr 0.971）、`0.976·src + 1.4`（G，0.954）、
`0.933·src + 7.1`（B，0.926），gamma 指数 1.037 / 0.994 / 0.937 —— 色彩空间已经一致，
剩下的 10 是 256 色量化加 mip 采样，不是偏色。

顺带用调色板均值做了交叉验证：`assets/sn2map.bin` 的三字节均值 `[94.6, 112.9, 115.1]`，
源图 RGB 均值 `(93, 112, 116)` —— **文件本身按 R,G,B 存，没写错**，错的只在展开那一步。

### 教训：同一个 bug 会在第二条路径上重演

矩形路径修好之后，纹理路径是**新写的**，写的人（我）抄了 `paletteColour` 的语义，
却抄错了实现，还把「一样」写进了注释。**注释不能当证据** —— 判据必须是数出来的像素，
而且每条绘制路径都要有自己的判据。`verify_basemap.py` 只覆盖矩形，纹理路径从上线到
被发现，中间隔了一次发版。

### 顺带：量化方案测过了，不动

既然在查颜色，就把「要不要换色深」一次量完（1024²，Pillow）：

| 方案 | MAE | 唯一色数 | 4096² 资产（zlib -9） |
|---|---|---|---|
| 256 色 MEDIANCUT | **2.00** | 256 | 3,284,800 B |
| RGB565 | 2.77 | 5202 | 6,588,519 B |
| RGB24 | 0 | — | 15,130,375 B |

**RGB565 更贵还更不准，直接否掉**。真彩色 4096² 要 15 MB 资产加 67 MB 显存，代价不成比例。
所以维持 256 色 + 4096 级。

## 圆盘上的「黑块」不是没渲染，是深水本来就黑

玩家报「小地图只有一部分区块渲染，其他是黑的」。查法是把圆盘内的像素做直方图，
跟底盘背景色 `0xD0100A08`（即 RGB 16,10,8）比：

- 圆内 76425 像素，**匹配底盘背景的 = 0（0.0%）**。一个「没渲染」的格子都没有。
- 前几名全是深度色带色：`(17,42,78)` 29.6%、`(17,43,79)` 8.7%、`(16,40,75)` 6.6%……
- 按 `kDepthStops` 反推：`(17,42,78)` ≈ 250–280 m，`(51,146,163)` ≈ 35–40 m。
- 同一时刻日志：`terrain grid: here -282.4 m`。**玩家就浮在 282 m 深的海底上方**，圆盘画的是真地形。

问题在配色：色带末端 150 m `0x1B4A78` → 320 m `0x0E2447` → 700 m `0x040A18`，
再乘 0.92 的透明度，深水段的亮度 luma 只有 **33**，人眼直接读成「黑的、没画」。
提亮深端后（320 m `0x14406B`、700 m `0x0E2E52`），同一位置 luma 分位数
`p01 99.1 / p50 121.7`，`below luma 30 = 0.0%`。

教训：**「看起来没渲染」和「渲染了但是黑色」在截图上是同一件事**，必须拿背景色去数像素，
不能靠眼睛判。这条也说明色带的末端值不是随便挑的：它同时是「最深的水」和「底盘的备用色」，
两者必须能分开。


## 洞穴层不是没做，是问不出来

v0.3 原计划「洞穴层 Z 切片」。动手前先做了探针，结论是这条路根本不存在。

想法很自然：`LandscapeProxy::GetHeightAtLocation` 接受一个 `FVector location`，
那就把 `Z` 填成想要的高度，问「从 -300 m 往上打，第一个面在哪」。如果真能这样问，
一个位置问三次就是三层地形。

`tools/probe_zslice.py` 实测：**`location.Z` 被完全忽略**。

- comps=4 族：z=0 与 z=-60000 cm 都返回 `-282.1 m`，一字不差。
- comps=1 族：两种 z 都返回 `-45.2 m`。
- `source` 参数只有 `=2`（Complex）有返回值，0/1/3 全是空。

也就是说这个函数答的是「这个 XY 上最高的面」，Z 只是个不参与计算的字段。
第一层之外的数据在客户端**不存在**，不是访问方式不对。

所以「洞穴层」没有折中实现，只有三种选择：假装画（错）、不画（缺功能）、
或者画一件真的知道的事。选了第三种。

### 头顶警示：把「不知道」变成一句确定的真话

既然只有最上面那层，那么站在悬垂下面时，圆盘画的是悬垂，和开阔浅滩**像素级相同**。
这是地图在骗人 —— 它没说自己不知道。

改动只有两个纯函数（`src/render/ceiling.h`）：

```cpp
inline bool ceilingOverhead(float surfaceZCm, double playerZCm, float warnMetres) {
    if (!(warnMetres > 0.0f) || !std::isfinite(surfaceZCm)) return false;
    const double riseCm = static_cast<double>(surfaceZCm) - playerZCm;
    return riseCm > static_cast<double>(warnMetres) * 100.0;
}
```

严格大于：刚好等于阈值是个能游过去的台阶，不算头顶。NaN 不是天花板 —— 网格是从玩家
向外填的，新世界里几乎每格都是 NaN，如果 NaN 算「头顶」，开局整张盘会是琥珀色。

叠色而不是替换（`tintTowards`，保留 base 的 alpha）：悬垂下面的水深仍然是玩家最想读的
信息，把深度色带盖掉等于为了报一个警告而毁掉地图本身。

### 一个容易漏的细节：警示块不能和非警示块合并

`terrain_draw.cpp` 是按屏幕 4 px 块横向量化、把同深度带的相邻块合并成一个矩形来画的
（为了压 draw call）。如果只按深度带合并，一块警示和一块非警示会并进同一个矩形，
叠色就漫过了悬垂边界 —— 画出来的边缘是错的，而且错得看不出来（只是一片琥珀多了几像素）。

所以 run 的合并条件从 `thisBand == runBand` 变成 `thisBand == runBand && thisCeiling == runCeiling`。
代价是悬垂边界处多几个矩形，值得。

### 判据：数琥珀像素，不是看截图

第一版实机验证只看了截图，觉得「有点黄，应该是生效了」。这种判断在这个项目上错过两次
（深度色带的「黑块」、大地图的南北），所以改成数像素：以圆心为心、半径 160 取圆内像素，
判琥珀用 `r > b + 40 && r > 120`。深度色带全是青蓝系（最亮的 `0x6FD6C8` 也是 r < b），
不可能产生 r > b+40 的像素，所以差值就是警示层本身。

但这个数字**必须连同玩家坐标一起记，否则毫无意义**。同一条命令，两分钟内：

| 位置 | 头顶有地形的格 | 琥珀像素 |
|---|---|---|
| 浅水开阔处（X -3387.6 Y 4341.7 Z -16.9） | 0.7% | 156 = 0.19% |
| 悬垂岩架下（X -3381.4 Y 4337.9 Z -19.7） | 13.1% | 14709 = 18.30% |

位置只差 6 m，比例差 96 倍。**「打开就是 N%」这种说法在这个功能上不成立** —— 玩家游两米
结论就变了。早先记过 10.71% / 0.41% 一组数，那是在两个不同位置拍的，已作废。

### 判据的判据：对照组必须在同一帧的同一个位置

量叠色强度时连错两次，都是同一个错：把「玩家游走了」当成「参数生效了」。

- 第一次：48% 那张拍于 17:13:41（Z -46.6），0.55% 那张拍于 17:14:0x（Z -6.2）。玩家的头
  从岩架下浮到了开阔水面，头顶地形从 19.4% 掉到 0.7%，跟 tint 没关系。
- 第二次：换到 0.75 后先拍了 0.19%，以为 0.75 比 0.55 还弱，实际是那两分钟玩家一直在
  开阔处。

正确做法是**一次改一个数、每次改完等配置热重载完再拍、并且拍之前先看日志确认
`player raw` 的 X/Y/Z 没变**。最终这组数是这么拿到的：位置固定在 X -3381.4 Y 4337.9
Z -19.7（悬垂岩架下，13.1% 的格头顶有地形），只改 `ceilingWarnTint`：

| tint | 圆盘琥珀占比 | 主色 |
|---|---|---|
| 0.55 | 18.30% | (164,171,104) —— 与青绿浅滩亮度接近，像脏了一块 |
| 0.75 | 18.34% | (196,167,79) —— 明确是另一层，底下深度色带仍可读 |
| 1.00 | 18.34% | (237,164,46) —— 水深完全被盖住 |

覆盖率三档几乎不变（18.30 / 18.34 / 18.34），说明改的只是颜色不是面积，这正是对照该有的样子。
默认值据此定为 0.75。

## 地形填充走满之后不会重启：一个「看起来像加载半径」的 bug

2026-12-12 修。用户报「进存档后只加载当前区块附近的小地图，其他地区显示黑色」。

### 环形填充有两条结束路径，只有一条置了标志

`src/game/terrain.cpp` 的填充是环形、由内向外、每帧花一个有界时间片：

```cpp
while (spent < budget_) {
    if (windowHalf_ > maxRing || fillExhausted_) break;   // 唯一出口
    ...
    if (cursorCol_ >= cells) {                            // 一整环填完
        if (ring > 0 && ringProbed_ > 0 && ringMissed_ * 10 >= ringProbed_ * 9) {
            fillExhausted_ = true;                        // 路径一：整环空
            break;
        }
        cursorCol_ = 0; ++windowHalf_; ...; continue;      // 路径二：往下一环
    }
}
```

- **路径一（futility 停）** 置了 `fillExhausted_`，而 `moved && fillExhausted_` 会重置它 —— 通。
- **路径二（走满停）** 是循环自己的守卫 `windowHalf_ > maxRing`（64 > 63），**什么都不置**。

于是站着不动足够久（128 环填满，16129 格）之后，这个窗口被永久钉死：之后玩家走进的格
一律以 NaN 发布，圆盘在那里露底盘背景色。因为「走开的方向先变空」，
看起来像一个**加载半径**，而不是一个 bug —— 这是它活了这么久的原因。

### 三条咬合的证据

1. 日志 `#1620/#1680/#1740/#1800` 全是 `16129 samples` 不再增长，而
   `1 + 8*(1+2+...+63) = 16129` 恰好是整网格。
2. 同批日志 `here nan m` —— 玩家自己那一格的 tag 对不上，说明它从未被填过。
3. 暗区是**方位性**的（S 1.3% / SW 0.4% 亮、E 92.6% 暗），不是同心环 ——
   玩家从 X -2929 Y 4794 走到 X -3251 Y 4256（北 = -Y，向北 538 m），数据留在南边。

第 3 条最有用：**同心环 = 采样半径问题，方位性 = 数据过期问题**。这个区分省掉了
一大段往「格太小 / 时间片不够」方向的瞎猜。

### 修法与它的一个配套细节

判定抽成纯函数，两条结束路径都认：

```cpp
inline bool terrainFillRestart(bool moved, bool fillExhausted, int windowHalf) {
    if (!moved) return false;
    return fillExhausted || windowHalf > kTerrainHalf - 1;
}
```

配套的一处同样重要：`++spent` 从「取格之后」移到「tag 比较之后」。重启后的第一趟要
重读全部 16129 格，按 tag 跳过是纯比较；若也计入预算，64 次的预算意味着玩家要游
4 秒才尝试到第一个新样本。

### 实机判据：`samples` 在涨、`here` 不是 nan

- 修前：`#1620/#1680/#1740/#1800: 64 ring, 16129 samples ... here nan m`
- 修后：`#180: 0 ring, 16510 samples ... here -31.5 m`、`#240: 0 ring, 20827 samples ... here -301.3 m`

`0 ring` 说明 `windowHalf_` 回到了 0，`samples` 超过 16129 说明新格真的采到了。
圆盘侧的判据仍然是数像素：圆内匹配底盘背景色 `(16,10,8)`（容差 6）或 luma < 30 的
像素数，修后 **0 / 80379 = 0.0%**。

### 另一件事：大地图的「黑」不是这个

大地图不画实时地形，它画的是离线烘焙的 wiki 位图，只覆盖
`kMapMinX..kMapMaxX / kMapMinY..kMapMaxY`（3277 m 见方）。而大地图视野最宽 7392 m，
所以拉远时四周必然是面板背景色。这不是没加载完，是那里本来就没有图 ——
要补只能往里叠实时地形色带，那是另一个功能。


## 底图改成纹理绘制：三个坑，最后一个会崩

大地图底图原来靠「同色合并矩形」画，一个 18 px 的块只采一次样，而底图最细有
1.6 m 的细节 —— 放大后是马赛克，用户直接指出「清晰度过低」。真正的问题不在算法，
在预算：`kMaxBasemapRects = 8000` 逼块大小放粗到 18 px，而 456 个 wiki 点加标签
吃掉 32884 顶点，比整个底图（24852）还多。所以正确的解法不是继续压预算，是
**让底图不再花顶点**：`ImDrawList::AddImage` 一个 quad 4 顶点，整张图一次 draw call。

落地后整帧顶点 52130 → 11566，索引 92475 → 33057，清晰度到 texel 级（2048×2048
BGRA，1.6 m/texel）。

### 坑一：`FName` 在两个 API 里的传值方式相反

- `UTexture2D::CreateTransient(int W, int H, EPixelFormat, FName Name, TArrayView<const uint8>)`
  —— `FName` **按值**。它 8 字节、trivially copyable，MSVC 直接放寄存器（`mov %r9,%rbx`）。
- `FImGuiModule::RegisterTexture(const FName& Name, UTexture*, bool)`
  —— `FName` **按引用**，反汇编里明确 `mov (%rbx),%rax` 解引用读 8 字节。

把前者也按指针传会怎样：`CreateTransient` 把栈地址当成 `FName` 的 8 字节内容写进
`UTexture2D::Name`，然后 `UpdateResourceWithParams → CreateResource →
FTexture2DResource → GetInitialMipData → UObjectBaseUtility::GetPathName →
FName::AppendString → FNameEntry::AppendNameToString` 一路读下去，崩在
`EXCEPTION_ACCESS_VIOLATION reading address 0x000000000001a170`。
**两个 API 长得像不代表签名一样，反汇编是唯一可信的来源。**

### 坑二：`ImTextureID` 是纹理表的下标，不是 `UTexture*`

第一次把 `reinterpret_cast<std::uint64_t>(texture)` 当 id 传进 `AddImage`，
面板整块纯品红 `(255,0,255)` —— 那是标准缺纹理占位色。

`FImGuiModule::ReleaseTexture` 的反汇编给出答案：

```
movslq 0x8(%rdx),%rax     ; handle.TextureId
cmp    $0xffffffff,%eax   ; -1 = 无效
cmp    0x638(%rbx),%eax   ; 与元素数比较，越界检查
imul   $0xd0,%rax,%rcx    ; 0xD0 步长的数组下标
```

`FindTextureHandle` 同样：`mov 0x630(%r9),%r10` 取数组首址、`movslq 0x638(%r9),%rax`
取元素数、`imul $0xd0` 步长线性扫描比对 `Name`。所以 id 是**这张表里的索引**（实测
拿到的是 2），指针传进去远超表长，采样自然失败。

### 坑三（会崩）：造出来的 `UTexture` 必须钉进 root set

前两个坑修完后画面还是纯白 `(255,255,255)`（UE 默认纹理色），并且**约三分钟后崩**。
崩栈（`Saved/Logs/Subnautica2.log:2821` 起）：

```
FName::ToString() [UnrealNames.cpp:3549]
  ← FSlateRHIResourceManager::GetShaderResource() [SlateRHIResourceManager.cpp:641]
  ← FSlateShaderResourceManager::GetResourceHandle()
  ← FSlateRHIRenderer::GetResourceHandle() [SlateRHIRenderer.cpp:1422]
  ← FTextureManager::FTextureEntry::GetResourceHandle() [TextureManager.cpp:164]
  ← SImGuiWidget::OnPaint() [SImGuiWidget.cpp:709]
```

纹理表 `FTextureManager::TextureResources` 只存裸指针，而 `CreateTransient` 造出的
`UTexture` 没有任何引用 —— 是 GC 眼里的垃圾。回收之后指针悬空，下一次
`OnPaint` 摸到它就读野 `FName`。

修法：`UObjectBaseUtility::SetInternalFlags(tex, RootSet)`（`EInternalObjectFlags::RootSet
= 0x40000000`），在 `RegisterTexture` **之前**调用。加完这行，画面立刻正常且能连续
跑 6 分钟以上不掉。

「先白屏、再崩溃」这两个症状要一起看：白屏是资源还没建好，崩溃是它已经被拆了，
**中间那三分钟是 GC 周期**。只盯白屏会以为是上传没成功。

### 退路保留

`Painter::addImage_` 故意**不**加入 `init()` 的 `ok` 判定。符号解析失败只是退回矩形
路径（画面变糙但不空），不会让整个绘制层拒绝初始化。`drawBasemap` 先试
`drawBasemapTextured`，返回 false 才走原来的合并矩形。

## 大地图拖不动：钩子把移动吞了

用户报的是三个症状：拖不动、拖动时画面轻微跳动、偶尔插出一个标记。日志显示它们
是同一个原因。

钩子（`src/ui/mousehook.cpp`）为了在面板上接管鼠标，吞掉了 `WM_LBUTTONDOWN`。
当时顺手也吞了 `WM_MOUSEMOVE` —— 想法是「既然按下了，移动也别漏给游戏」。但
WH_MOUSE_LL 吞掉移动事件后，**系统光标就冻结在按下点**，而钩子回调里
`MSLLHOOKSTRUCT::pt` 在吞状态下只反映「冻结点 + 本次单帧那一点点相对位移」，
不是累积位置。

于是：慢速拖动每帧位移只有几 px，pt 在按下点附近 ±20 来回抖（实测 press #22
拖了 6 秒，delta 全程 `(15,-6) (11,1) (5,4) (0,3) (-9,-1) (-14,-1)`）；快速甩时
单帧位移大，pt 偶尔接近真实点（press #21 拖动期间只读到 `(-2,-4)`，松手却报出
`moved (273, 33)`）。三个症状分别是：

- **拖不动** —— centre 用错误坐标算，每次只挪几十厘米；
- **跳动** —— delta 正负来回跳，地图跟着弹；
- **误插标记** —— 松手那一帧 delta ≈ 0，被 `kClickSlopPx = 2.0f` 判成点击。

修法不是改拖动算法，是**不吞移动**：只保留按下/抬起/滚轮的吞，`WM_MOUSEMOVE`
一律放行。移动放行后系统光标正常走，`GetCursorPos` 和 pt 都是真值。随之删掉了
`g_hookCursorX/Y/Ms/Valid` 四个原子、`kHookCursorFreshMs = 250` 的新鲜窗口、
poll 里的回退分支 —— 这些全是为了给「被冻结的坐标」打补丁，源头修掉就没用了。

「拖地图时视角跟着转」由既有的 `SetIgnoreLookInput` 门控覆盖（日志
`gate: drag began` → `look input locked` → `drag ended` → `look input unlocked`
成对无遗漏），不需要靠吞移动来挡。

### 教训：脚本测不出这个问题

`tools/_drag2.py` 用 SendInput 绝对移动、单次位移 300 px，pt 恰好能反映出真实
位置，所以脚本一路「没问题」，用户手动就坏。**脚本与真实鼠标有系统性差异时，
脚本的绿是假的。** 后来补的 `tools/_drag5.py`（100 步、每步 1/100 位移、
每步 sleep 0.02）才复现出慢拖场景。

```
SetCursorPos(x0, y0) → mouse_event(0x0002) → 100 × (SetCursorPos + sleep 0.02) → mouse_event(0x0004)
```


### 教训：字号放大后整帧撕裂（2026-12-16）

大地图 / 标记列表字号从 13 px 放大到 1.7×（22 px）后，画面出现灰色大三角和横向拖影。
根因是 CJK 走 GDI 位图、每个水平像素 run 发一个矩形（4 顶点），成本按面积涨：
13 px 时 700 顶点/4 字标签，22 px 时实测 ~2030；40 个标签直接爆 65535 的 16 位索引上限。
另有大图之后游戏 HUD/loader 还要画 14k–15.7k 顶点（日志 `drawlist: vtx` 与大图 total 差值）。

修法：
- `src/ui/bigmap.cpp` 常量 `kHudVertexReserve = 16000`，标签预算 = `(headroom - 保留) / (700 * scale²)`，
  每个标签画前再按 `textCjkVertexEstimate()` 复核；
- `src/render/draw.cpp` `Painter::textCjkVertexEstimate()` + `textCjk()` 入口硬守卫，
  headroom 不够就整段丢字，绝不越过 65535（溢出是静默的，只表现为花屏）；
- 保留 1.7× 字号，同时显示的标签数随预算自动减少。

### v0.4.0 的两项（2026-12-17）

**DPI 适配**
- `Config::uiScale`（默认 0）：0 = 自动跟随游戏窗口 DPI（`GetDpiForWindow`，取不到回退
  `GetDpiForSystem`，再取不到按 1.0），正数 = 固定系数；上限 4.0。
- `ui/gamewindow.cpp` 的 `resolveUiScale(cfg.uiScale)` 是唯一入口，圆盘 (`ui/minimap.cpp`)
  与大地图 (`ui/bigmap.cpp`) 的所有像素常量都乘它：圆盘尺寸/margin/线宽/字号/读数字号、
  大地图面板 margin/字号/标记半径/列表行列与按钮/命中半径 `bigMapMarkHitPx`/拖拽判定
  `kClickSlopPx`，以及 `minimapDiscGeometry`/`bigMapPanelRect` 给鼠标钩子的吞点击区域。
- 画与命中区域走同一套缩放，两处不会各说各话。

**性能面板（`F3`）**
- `src/ui/perfpanel.cpp`：`perfPanelSample` 每帧记录绘制回调耗时（QPC，指数平滑）与
  帧间隔，`perfPanelDraw` 在左下角画三行：draw 耗时 / frame 间隔 / fps、
  drawlist 的 `vtx idx cmd` 与 `vertexHeadroom()`、当前 `uiScale`（auto/locked）。
- 顶点余量 < 500 时不画面板，避免面板本身把帧顶过 65535。
- `showPerf` 配置键设启动默认值，`F3` 运行时切换（仅在游戏前台）。
- 面板含 ASCII 文本，走游戏原生字体；不进 HUD 预留的 16000 顶点，但画在最后，
  其顶点会计入当帧统计。

## 2026-12-17 收尾：四个 bug 的进度（下次开工从这里接）

用户在 v0.4.0 后报的四个问题，目前只做了调查、**没有改代码**（HEAD `4d98cf0`，工作区干净）。

1. **大地图上下镜像（南在上）** —— 有实机证据。
   - 用户截图（游戏内大地图）与 wiki 网站地图上下相反：游戏里沙地在左上、粉橙树在右下；
     wiki 是沙地左下、雪原中上、树右上。游戏里一屏看是「南北颠倒」，需与 wiki 对齐。
   - 代码现状：`src/ui/mapprojection.h` 与 `bigmap.cpp` 的纹理 UV 都按 north=-Y、
     屏幕 Y 向下推算，理论上是 north-up；`mapasset.cpp` 的 `sample()` 是
     `fy=(kMapMaxY-yCm)/cellCm`（row0=南，纹理最后一行=北），`bake_map.py` 不翻转。
     所以要么纹理/画法上还多一次翻转，要么「north=-Y」本身不对。
   - 待办：先修 `tools/test_orientation.py`（实机 up probe 上次得到 0/1 未通过）；
     确认后改一处：翻转底图行序（bake 或 `basemap` 的 v0/v1 交换），并同步
     `basemapScreenToWorld` 的点击命中，画和点必须一起改。
   - `_probe_updown.py` 的深度-亮度相关法**不能判方向**（direct r=-0.163、flipped -0.178，
     浅水 137.6/139.9，深水 105.1/107.3，两边几乎一样），别再用它。
2. **焦油平原缺块** —— 待查。
   - 用户图里缺的是中南区（雪原/发光区一带）矩形拼块；当前 `assets/sn2map.bin` 来自
     `tools/wikimap/simple.webp`（5734² 单张静态图）bake，没有 HD 瓦片拼接。
   - `tools/wikimap/out/cal-hd.json` 里有瓦片源 `https://tiles.map.subnauticawiki.com/{z}/{x}/{y}.webp`
     （minZoom 8、maxZoom 14、initialZoom 9.5，webMercatorPixels zoom15、canvas 原点
     (4161536,4161536)、worldBounds game xMin -430000 yMin 259999.67 xMax -30000 yMax 555000.33、
     maskBBox x6164 y13433 w34688 h15661、imageScale .9446、imageOffset y8987，
     参考点 lifepod gameX -337109 gameY 433224）。`tools/` 下还没有抓瓦片的脚本。
   - 待办：确认缺块是 simple.webp 本身没这块还是掩膜/量化丢了；需要的话写瓦片抓取拼接脚本，
     按 cal-hd 投影对齐后重烤 `assets/sn2map.bin`。
3. **不显示队友** —— 原因明确、改动小。
   - `src/ui/config.h:176` `bool showTeammates = false;` 默认关闭；`markers.cpp`
     的 `classifyClassName` 按类名含 `playercharacter`/`basecharacter` 归为
     `MarkerKind::Teammate`，`markers.cpp` 用 `isLocalPlayerActor` 排除本地 pawn。
   - `bigmap.cpp:734` / `minimap.cpp:436` 都按 `cfg.showTeammates` 过滤。
   - 待办：默认改 true（或在配置里打开），实机用 sn2-lan 联机确认另一个玩家出现。
4. **联机他人小地图黑盘** —— 无根因，待复现。
   - 已知：`src/game/game.cpp` 的 `GameReader::refresh()` 要同时拿到
     `World`、`PlayerController`、`PlayerPawn`（任一为空则 `snapshot_.valid=false`）；
     2 秒日志打 `player raw: X=... Y=... Z=... heading=`。
   - 待办：要一份他人视角的日志（`player raw` 与 `invalid` 状态、世界指针是否拿到、
     地形 `samples`/`here` 是否在涨），没有日志没法定位。

环境：游戏当前在前台时可跑实机探针（但先确认游戏窗口焦点）；Python 不在 PATH，用
`C:/Users/HP/.dsh/dsh-runtimes/dsh-primary-runtime/dependencies/python/python.exe`。

## 2026-12-18 处理结果（四个 bug 的收尾）

- **大地图上下镜像 → 改为 south-up（南在上）**，与 wiki 图展示方向一致。
  - `src/ui/mapprojection.h` 两个方向 Y 符号取反：`mapWorldToScreen` 用
    `screenCy - (yCm - centreY) * pxPerCm`，`mapScreenToWorld` 用
    `centreY - (screenY - screenCy) * cmPerPx`（画和点击共用，不会各说各话）。
  - `src/ui/bigmap.cpp` 纹理 UV：屏幕裁剪矩形的 Y 上下界先 `min/max` 归一
    （south-up 下 `kMapMinY` 在屏幕下方），`v = (kMapMaxY - wy) / kMapExtentCm`
    不再交换；`drawPlayer` 箭头三处 `sin` 取负；拖动 `centreY` 改 `+`。
  - `src/ui/basemapgrid.h` 的 `basemapScreenToWorld` 走 `mapScreenToWorld` 自动跟随；
    `tools/test_geom.cpp`、`tools/test_orientation.py` 断言改成「上方 = 南方」。
  - `README.md` / 源码注释同步写 south-up。
- **零坐标 bug**：`src/game/game.cpp` `refresh()` 在读取 location 后，全零向量直接
  `snapshot_.valid = false; return;`（出生中/菜单关卡的 pawn 没有根组件，
  `GetPawnViewLocation` 也返回 0，会画出空图 + "深度 -0 米"）；`depth == 0.0f` 时赋
  `0.0f` 去符号位避免 "-0"。
- **焦油平原缺块 → 上游源数据空洞，不是本模组拼图/坐标 bug**（实测结论）：
  - 三源（wiki HD 瓦片 `tiles.map.subnauticawiki.com`、subnautica2.gg、wiki sd-tiles
    `assets/sd-tiles/SN2_EA_Map_Tile_{z}_{x}_{y}.png`）在焦油平原残骸
    `ea2-tar-flats-wreck-1`（x -264313, y 363817；像素 (2144,4065) / z3 拼图
    (1531,2904)）处均为透明/空洞；原始 `simple.webp` 在该处是均匀灰蓝平涂
    RGB(75,103,104)。`_sd_mosaic_z3.png` 与 `simple.webp` 对齐 MAE 16.26、vflip 55.9 /
    hflip 54.2，证明两者同取向（south-up）；z3 缺 (2..7,7) 瓦片。
  - 同区域 `sd-tiles` 相对 `simple.webp` 有更细地形纹理（整体覆盖约 43%），若后续
    想换底图源可评估，但空洞仍在，无法靠换源补全。
- **验证**：`build/ninja` 无改动可编，`ctest` 12/12 通过；`tools/deploy.py` 已把
  dll + mod.json + sn2map.bin 部署到
  `d:\steam\steamapps\common\Subnautica2\Subnautica2\Binaries\Win64\mods\sn2-minimap`。
  实机截图核对需游戏启动、用户把游戏放前台后跑 `tools/_keyandshot.py`（按 M 开图）。
- **未做/待用户**：south-up 修改尚未 git commit；`showTeammates` 仍默认 false；
  联机他人黑盘仍缺他人视角日志。
- 临时物（未跟踪）：`tools/_docmedia/`（用户问题 docx 解包图）、`tools/wikimap/_sd/`、
  `_site_simple.webp`、`_tiles/`、`_tiles2/`。


## 2026-12-19 当前状态交接（推送到 GitHub 前）

- **已完成并提交**：大地图改为 south-up（`src/ui/mapprojection.h` 双向 Y 取反、
  `src/ui/bigmap.cpp` 纹理 UV 与拖动/箭头跟随）、零坐标保护（`src/game/game.cpp`）、
  相关测试与 README/NOTES 记录；远端此前只有到 v0.4.0 的旧线，本地三项新提交已
  rebase 到 `origin/main` 之上（内容与 rebase 前逐字节一致）。
- **实机核验**（2026-12-19）：游戏内大地图底图与 `simple.webp` 同向（south-up）；
  实机检测到的点位簇与当前 south-up 投影中位误差 5.9 px、与上下镜像投影 273.6 px
  —— 点位与已翻转底图彼此一致，但用户最新要求「点位跟地图一样上下镜像即可」
  （m07639），具体口径（只镜像 wiki 点位还是含用户标记/玩家）尚待确认，未改代码。
- **docx 需求**：`地图.docx` 文字「坐标点应放在下图中框选位置」「只需要映射位置即可」，
  即 wiki 红框区域内的坐标点需映射到游戏大地图对应地形上（对比图见
  `_mapdoc_images/img0.png` 游戏截图、`img1.png` wiki 截图）。
- **仍未做**：`showTeammates` 默认仍为 false；联机他人小地图黑盘缺他人视角日志；
  焦油平原缺块为上游源数据空洞（三源同点位均透明/平涂），无法靠换源补全。
- **未跟踪临时物（未提交）**：`tools/_docmedia/`、`tools/wikimap/_sd/`、
  `tools/wikimap/_site_simple.webp`、`tools/wikimap/_tiles/`、`tools/wikimap/_tiles2/`。

## 2026-12-19 v0.4.1（点位镜像、小地图倍率、未进世界隐藏）

- **大地图 wiki 点位 Y 镜像**：`src/ui/bigmap.cpp` 新增 `mirroredWikiY(y) = kMapMinY + kMapMaxY - y`，
  `drawWikiPoints()` 用它把 wiki 点位绕地图水平中线翻转后再投影（只翻 wiki 点位；用户标记、玩家箭头、
  轨迹、点击命中仍走真实世界 Y）。数据文件 `assets/sn2map.bin` 不改。
- **小地图独立倍率**：`src/ui/config.h` 新增 `float minimapScale = 1.25f`（配置键同名，限制 0.5–3.0）；
  `src/ui/minimap.cpp` 的 `layoutFor()` 改用它，不再乘 DPI。320 px × 1.25 = 400 px（0.3.4 的 320 太小、
  0.4.0 的 144 DPI 下 480 太大）。全屏地图与性能面板仍各自用 `resolveUiScale`。
- **主界面隐藏小地图**：`minimapDraw()` 在 `!player.valid` 时直接 return（删掉原来的「无世界」占位圆盘）；
  `src/plugin.cpp` 里登记鼠标吞点击区域时也要求 `g_reader.player().valid`，避免主界面吞点击。进世界后自动恢复。
- **验证**：`cmake --build build`、`ctest --test-dir build` 12/12 passed；已部署 DLL（hash 见 release）。
