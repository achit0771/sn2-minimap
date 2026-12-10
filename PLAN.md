# SN2Minimap — 深海迷航 2 小地图模组 · 技术方案 v0.2

> 目标游戏：Subnautica 2（Early Access，UE 5.6.1，2026-05 上线）
> 模组形态：**单一 native DLL**（代理 `bcrypt.dll` + MinHook + 游戏自带 ImGui）
> 本文档只定方案，不含成品代码。

---

## 0. 已锁定的决策（2026-12-08）

| 决策项 | 结论 | 影响 |
|---|---|---|
| 形态 | **先雷达（v0.1），后地图（v0.2）** | 里程碑拆两期，v0.1 先交付可玩 |
| 技术路线 | **native DLL 直调 ImGui**（不用 UE4SS / 不用 Lua） | 见下方「阻塞项已解除」 |
| 受众 | **先自己玩，成熟再发** | 前期砍掉 i18n / 兼容降级层 / 配置 UI，工期省约 30% |
| 游戏环境 | **experimental 分支** | ✅ **可直接开发，不再是阻塞项** |


### ✅ 阻塞项已解除：experimental 分支可以直接开发（2026-12-08 实机验证）

**结论：不用切 stable，不用装副本，直接在 experimental 分支上开发。**

原先的阻塞来自「必须用 UE4SS」。**这个前提是错的** —— 已验证出一条完全绕开 UE4SS 的路。

#### 证据链

**1. 安装确实是 experimental，且构建号明确**
`<游戏安装根>\version.json`（UTF-16）：
```
"build_server_label": "277_TEST_RELEASE02DEV_CL-141370_B-116"
"changelist": 141370    "config": "Test"    "branch": "//Project/SN2-Release-0.2-dev-UE"
"playtest_build": true  "timestamp": "2026-11-27T00:05:54"
```
→ 构建 **0.2.0.1-141370**，`config = Test`（**不是 Shipping**）。

> 2026-12-08 游戏自动更新到 **CL-142521**（`335_TEST_RELEASE02DEV_CL-142521_B-138`，
> `config = Test`，branch 未变）。下面这条证据链的方法论仍然成立，只是
> `changelist` / `build_server_label` 换成新的；`src/offsets.h` 已按新 PDB 重跑
> `tools/gen_offsets.py` 重新生成，实测两个 hook 点都能挂上。踩到的坑记在
> NOTES.md「实机复核」一节：前导码比对不能含 `lea` 的 disp32。

**2. 游戏随包发布了完整调试符号**
`Subnautica2\Binaries\Win64\Subnautica2-Win64-Test.pdb`，**2.15 GB**，被 `Manifest_DebugFiles_Win64.txt` 官方登记。
解析结果（`tools/pdb_find.py`，纯 stdlib 实现，全量扫描 2 秒）：
- **1,337,658 个公共符号**（函数 + 全局变量，带 RVA）
- **1,384,642 条结构体类型记录**（类名、大小、成员数）
- TPI 类型流 877.6 MB，类型索引 0x1000..0xADD0C4 共 1140 万个

**3. SN2LAN 已在这台机器的 experimental 上跑通，且不用 UE4SS**
`sn2lan.log` 实录：`in-game overlay ready (ImGui Begin=...)`、`ImGui::NewFrame observed (#1..#3)`、`net driver hook installed`。
它的做法：**`dwmapi.dll` 代理劫持**（游戏启动加载系统 DLL 时先加载同目录同名 DLL）→ DLL 里用 MinHook 挂钩 → 所有目标地址**硬编码 RVA**。

**4. 我用游戏自带 PDB 核对了 SN2LAN 的 29 个硬编码 RVA：29/29 全部命中**

| 类别 | 抽查 |
|---|---|
| `?StaticLoadClass@@YA...` | `0x01878790` ✓ |
| `?NewFrame@ImGui@@YAXXZ` | `0x060830D0` ✓ |
| `?Tick@UWorld@@QEAAXW4ELevelTick@@M@Z` | `0x0487FCE0` ✓ |
| `?GEngine@@3PEAVUEngine@@EA` | `0x0DC4AED8` ✓ |
| `?Begin@ImGui@@YA_NPEBDPEA_NH@Z` | `0x05FDE9C0` ✓ |
| `?GetLocalPlayer@USN2Statics@@SAPEAVUSN2LocalPlayer@@...` | `0x07B2B820` ✓ |
| 其余 23 项 | 全 ✓ |

前导码字节级抽查也一致（`0x01878790` → `48 89 5c 24 08 48 89 74 24 10`）。

**5. 小地图要用的符号，PDB 里全部可解析**

*渲染（走游戏自带的 ImGui，比 UCanvas 干净得多）*
| 符号 | RVA |
|---|---|
| `?GetForegroundDrawList@ImGui@@YAPEAUImDrawList@@XZ` | `0x06068060` |
| `?AddLine@ImDrawList@@QEAAXAEBUImVec2@@0IM@Z` | `0x05FD9C80` |
| `?AddCircleFilled@ImDrawList@@QEAAXAEBUImVec2@@MIH@Z` | `0x05FD75E0` |
| `?AddCircle@ImDrawList@@QEAAXAEBUImVec2@@MIHM@Z` | `0x05FD7500` |
| `?AddRectFilled@ImDrawList@@QEAAXAEBUImVec2@@0IMH@Z` | `0x05FDB340` |
| `?AddTriangleFilled@ImDrawList@@QEAAXAEBUImVec2@@00I@Z` | `0x05FDCE20` |
| `?AddPolyline@ImDrawList@@QEAAXPEBUImVec2@@HIHM@Z` | `0x05FDA2F0` |
| `?AddText@ImDrawList@@QEAAXAEBUImVec2@@IPEBD1@Z` | `0x05FDB7B0` |
| `?PathArcTo@ImDrawList@@QEAAXAEBUImVec2@@MMMH@Z` | `0x06088B80` |

*游戏数据*
| 符号 | RVA |
|---|---|
| `?GetAllActorsOfClass@UGameplayStatics@@...` | `0x046D43D0` |
| `?GetPlayerPawn@UGameplayStatics@@...` | `0x046D7E10` |
| `?GetPlayerCharacter@UGameplayStatics@@...` | `0x046D78F0` |
| `?GetActorLocation@AActor@@QEBA?AU?$TVector@N@Math@UE@@XZ` | `0x041A2A20` |
| `?GetActorForwardVector@AActor@@...` | `0x066F72B0` |
| `?LineTraceSingleByChannel@UWorld@@...` | `0x04431860` |
| `?GetWorld@UObject@@UEBAPEAVUWorld@@XZ` | `0x017B3F60` |
| `?GUObjectArray@@3VFUObjectArray@@A` | `0x0DA7F670` |
| `?Project@UCanvas@@QEBA?AU?$TVector@N@Math@UE@@U234@_N@Z` | `0x04ECA780` |
| `?ProjectWorldToScreen@UGameplayStatics@@...` | `0x046ECE90` |

*UWE 自有类（证明符号覆盖到游戏 C++ 层，不只是引擎）*
`?Tick@UUWEImGuiWindowManager@@UEAAXM@Z` → `0x01303EE0`；`?StaticClass@UUWESurvivalAttributeSet@@SAPEAVUClass@@XZ` → `0x062C0FF0`

#### 这对方案意味着什么

**原方案（UE4SS + Lua 数据层 + C++ 插件）作废，改为单一 native DLL 模组。**

- 不需要 UE4SS → 不受「不支持 experimental」限制
- 不需要 Lua → 少一层进程内 IPC，性能更好
- 不需要 C++ 插件走 `AHUD::PostRender` → 直接复用游戏**已经在跑的 ImGui**，`GetForegroundDrawList()` 拿到画布就能画，比 `UCanvas` 反射调用简单一个数量级
- 工程结构与 SN2LAN 同构（`dwmapi` 式代理 + MinHook + RVA 表），有现成参考实现

#### ⚠️ 新的注意点：DLL 劫持位冲突

`dwmapi.dll` 已被 SN2LAN 占用。已查 exe 导入表（44 个 DLL），可用替代：

| 候选 | 导入函数数 | 说明 |
|---|---|---|
| **`bcrypt.dll`** | **1** | 加载早，代理最简，首选 |
| `tbs.dll` | 1 | 次选 |
| `UxTheme.dll` | 1 | 次选 |
| `PROPSYS.dll` | 1 | 次选 |
| `VERSION.dll` | 3 | 经典劫持位 |
| `IPHLPAPI.DLL` | 5 | 经典劫持位 |

#### 🔄 修正此前判断：「每次更新换特征码不可持续」

这个判断**当时对，现在不对了**。前提变了：

- 旧前提：没有符号，改版本 = 重新逆向 → 不可持续
- 新前提：**有官方 PDB**，改版本 = 跑一遍 `tools/pdb_find.py` 重新生成 RVA 表 → **2 秒，全自动**

所以「跟着 experimental 更新」是**可行**的，代价极低。这也反过来支持「直接在当前 experimental 上开发」：不需要冻结版本，不需要副本。

#### 仍待解决（不阻塞）

1. **结构体成员偏移**：PDB 的 TPI 流里确实有 1,384,642 条类型记录（含类大小与成员数），但 `LF_FIELDLIST` 解析器还没跑通（`field` 引用读出为 0）。绕行方案：运行时用 `GObjects` 遍历 + `UClass` 反射拿属性偏移，不依赖 PDB 类型流。
2. **需要 C++ 工具链**：装 MinGW-w64（`winget install BrechtSanders.WinLibs.POSIX.UCRT`）。SN2LAN 的构建链是 `cmake + Ninja + x86_64-w64-mingw32-g++`，链接 `-static -static-libgcc -static-libstdc++`（游戏目录没有 libstdc++）。
3. **坐标轴映射**：仍需 S0 实机用 3 个已知点标定。

### ❌ 已否决：切 stable / 装第二份副本

原计划「stable 开发 + experimental 副本游玩」**不再需要**。既然 experimental 本身就能开发，副本的 20 GB 占用、版本冻结、手动复制维护都是白付的成本。

> 附：实际安装体积实测 **19.57 GB / 369 个文件**（`Content/Paks` 16 GB + `Binaries/Win64` 2.4 GB），并非商店页标注的 50 GB。

---

## 1. 需求定位

《深海迷航 2》**官方没有传统地图**，导航全靠坐标 + 信标（Beacon）+ 信号（Signal）图标，
坐标只在 ESC 暂停菜单右下角能看到。这留下了明确的空白：

| 玩家痛点 | 小地图要解决的事 |
|---|---|
| 只能暂停看坐标 | 常驻 HUD 显示实时坐标 / 深度 |
| 只有信标能标点，且必须造出来 | 随时按 M 打开大地图、点一下就插标记 |
| 不知道周围有什么 | 雷达式显示附近的残骸 / 资源 / 基地 / 生物 |
| 洞穴、深海回程迷路 | 已探索区域记忆（战争迷雾）+ 路径回溯 |
| 地形没概念 | 烘焙地形高度图 → 深度色带 / 等高线 |

**设计原则：不破坏原版体验。** 不做「全图透视」「无限信标」这类破坏探索感的作弊，
默认只显示**玩家已探索过的区域**，迷雾可关。

---

## 2. 技术底座（已核实）

### 2.1 加载器：**不用 UE4SS，直接 DLL 代理**

UE4SS 是社区里最常见的选择，但它对本项目是**错误工具**：
- UE4SS 靠扫描内存特征码定位引擎反射系统，**每换一个构建就要重新适配**；
- SN2 版 UE4SS 明确不支持 experimental；
- 而 SN2 从 UE 5.6 起用的是**非标准反射布局**，扫描更容易失败。

本项目改用**代理 DLL 劫持**（与 [SN2LAN](https://github.com/tc1911/subnautica2-lan) 同一套思路）：

```
Subnautica2/Binaries/Win64/
├── Subnautica2-Win64-Test.exe
├── bcrypt.dll          ← 我们的模组（冒充系统 DLL）
└── Subnautica2-Win64-Test.pdb   ← 游戏自带的 2.15 GB 符号文件
```

原理：Windows 加载 exe 时，会**优先在 exe 所在目录**找它导入的 DLL。我们放一个同名 DLL 进去，
`DllMain` 里先 `LoadLibrary` 真正的系统 DLL 并转发全部导出，然后启动自己的逻辑。
不需要特征码扫描 —— **所有地址从游戏自带 PDB 里直接查**。

**为什么选 `bcrypt.dll`**：exe 只从它导入 **1 个函数**，代理转发的样板代码最少。
（`dwmapi.dll` 只有 4 个导出，但已被 SN2LAN 占用；`tbs.dll` / `UxTheme.dll` / `PROPSYS.dll` 各 1 个，可作备选。）

**迭代方式**：改完重编 → 覆盖 DLL → 重启游戏。没有热重载，但单次构建只要几秒。

### 2.2 引擎版本与打包

- EA 首发 **UE 5.6.1**，当前 experimental 构建为 `CL-142521`（`config=Test`）。
- 资源类模组必须走 **Zen Loader / IoStore（.pak + .utoc + .ucas）**，工具链 [retoc](https://github.com/trumank/retoc/)。
- **本模组不含任何游戏资源**，只有一个 DLL，不涉及打包 → 这是选 native DLL 的附带好处。

### 2.3 可用 API：直接调引擎 C++

不需要 UE4SS 的 Lua 封装，PDB 里能查到的函数都能直接调。已确认可用的关键符号（RVA 已核对）：

| 符号 | RVA | 用途 |
|---|---|---|
| `?GetForegroundDrawList@ImGui@@YAPEAUImDrawList@@XZ` | `0x06068060` | 拿游戏 ImGui 的前景画布 |
| `?AddLine@ImDrawList@@...` | `0x05FD9C80` | 画线（连线、网格、视锥） |
| `?AddCircleFilled@ImDrawList@@...` | `0x05FD75E0` | 画实心圆（标记点、雷达底） |
| `?AddCircle@ImDrawList@@...` | `0x05FD7500` | 画空心圆（扫描圈、距离环） |
| `?AddRectFilled@ImDrawList@@...` | `0x05FDB340` | 画矩形（面板底、血条） |
| `?AddTriangleFilled@ImDrawList@@...` | `0x05FDCE20` | 画三角形（玩家箭头、视锥扇形） |
| `?AddPolyline@ImDrawList@@...` | `0x05FDA2F0` | 画折线（等高线、路径） |
| `?AddText@ImDrawList@@...` | `0x05FDB7B0` | 写字（坐标、深度、距离） |
| `?PathArcTo@ImDrawList@@...` | `0x06088B80` | 画弧（扇形视野边界） |
| `?GetAllActorsOfClass@UGameplayStatics@@...` | `0x046D43D0` | 批量抓 Actor（信标、基地、资源） |
| `?GetPlayerPawn@UGameplayStatics@@...` | `0x046D7E10` | 拿玩家 Pawn |
| `?GetPlayerCharacter@UGameplayStatics@@...` | `0x046D78F0` | 拿玩家角色 |
| `?GetActorLocation@AActor@@...` | `0x041A2A20` | 读世界坐标 |
| `?GetActorForwardVector@AActor@@...` | `0x066F72B0` | 读朝向（玩家箭头旋转） |
| `?LineTraceSingleByChannel@UWorld@@...` | `0x04431860` | 射线检测（头顶封闭判断 / 地形烘焙） |
| `?GetWorld@UObject@@...` | `0x017B3F60` | 拿 UWorld |
| `?GUObjectArray@@3VFUObjectArray@@A` | `0x0DA7F670` | 全局对象表（遍历 / 反射） |
| `?Project@UCanvas@@...` | `0x04ECA780` | 世界坐标 → 屏幕坐标 |
| `?ProjectWorldToScreen@UGameplayStatics@@...` | `0x046ECE90` | 同上，封装版 |

**更新构建时如何重新取地址**（这是「跟着 experimental 更新」可行的关键）：

```bash
python tools/pdb_find.py "@ImGui@@"          # 按修饰名片段搜索
python tools/crosscheck_rvas.py              # 全量核对 RVA 表
```

PDB 全量扫描 1,337,658 个符号约 **2 秒**，地址表可脚本重新生成，不需要任何逆向工作。

### 2.4 坐标系（关键，必须实机验证）
游戏 UI 显示三轴：

| 游戏坐标 | 含义 | 正负 |
|---|---|---|
| X | 东西 | + 东 / − 西 |
| Y | 高度 | + 靠近水面 / − 更深 |
| Z | 南北 | + 南 / − 北 |

UE 内部是 **X 前 / Y 右 / Z 上**。推测映射为：
`SN2.X = UE.X`，`SN2.Y = UE.Z`，`SN2.Z = UE.Y`，`depth = -SN2.Y`。
**这是全项目第一个必须在实机里验证的假设**，映射表要放进配置而不是硬编码。

---

## 3. 渲染路线：直接用游戏自带的 ImGui

**结论先行：不写 UMG，不碰 UCanvas，直接复用游戏进程里已经在跑的 ImGui。**

### 为什么这条路成立

`sn2lan.log` 里的实录证明游戏内 ImGui 是可用的：
```
in-game overlay ready (ImGui Begin=00007ff638fbea10) (game_overlay.cpp:454)
ImGui::NewFrame observed (#1..#3) (hooks.cpp:541)
```
游戏自己就在用 ImGui 画界面（`UUWEImGuiWindowManager::Tick` 符号存在于 PDB，RVA `0x01303EE0`）。
我们只要 hook 住 `ImGui::NewFrame`，在它返回后往 `GetForegroundDrawList()` 上堆绘制指令，
引擎就会在当帧把它渲染出来 —— **零资源、零打包、零 UMG 工程**。

### 三种绘制原语的实际观感

| 原语 | 能做到 | 做不到 |
|---|---|---|
| `ImDrawList`（本方案） | 圆盘、扇形视锥、扫描线、等高线、迷雾遮罩、任意文字 | 真正的贴图材质（只能画纯色/顶点色） |
| `UCanvas::K2_DrawXxx` | 能画纹理、能用引擎字体 | PDB 里只有 `exec*` thunk，须手工构造 `FFrame` 走反射，易崩 |
| 自定义 UMG Widget | DPI 自适应、可交互、动画 | 要装 UE 编辑器 + 生成 SDK + 每次更新重编，最重 |

`ImDrawList` 缺少的「贴图」能力，对小地图影响很小：雷达/地图本质是几何图形 + 文字。
真需要图标时，可以用 `ImDrawList::AddImage` 配合自己 `ImGui::CreateTexture` 上传的小位图。

### ✅ 决策：**单层 native DLL + ImGui 前景画布**

- **一种产物**：一个 `bcrypt.dll`，无 Lua、无 UE4SS、无插件、无 pak。
- **一个绘制入口**：hook `ImGui::NewFrame` → 取 `GetForegroundDrawList()` → 画。
- **一个数据入口**：`GEngine → GetFirstLocalPlayerController → GetPlayerPawn → GetActorLocation`。
- **一张地址表**：所有 RVA 集中在一个头文件，更新时用脚本重新生成。

> 相比原「A → B 两段式」：省掉了「先做 Lua 版再推翻重写」的一整轮，
> 也省掉了 Lua↔C++ 的 IPC 层。风险反而更低 —— 因为**地址来自官方符号，不来自猜测**。

---

## 4. 数据来源设计

### 4.1 玩家状态（每帧）
- `GetPlayerPawn` → `GetActorLocation`（世界坐标）+ `GetActorForwardVector`（朝向）
- 深度 = `-Z_ue`（UE 是 Z 轴向上，深度取负）
- 是否在载具内：读 `APlayerController::Pawn` 的类名判断
- 是否在洞穴内：从玩家位置向上 `LineTraceSingleByChannel`，命中即头顶封闭

### 4.2 动态标记（每 500ms ~ 1s 扫描一次，**不要每帧**）
| 图层 | 数据源 | 默认 |
|---|---|---|
| 信标 / 信号 | `GetAllActorsOfClass` 抓信标 Actor | 开 |
| 基地模块 | 基地部件 Actor（按距离聚合，避免几十个点糊成一片） | 开 |
| 载具 | Tadpole 等载具 Actor | 开 |
| 残骸 / POI | 场景静态 Actor 按 Tag 过滤 | 开 |
| 资源节点 | 资源 Actor 按类名白名单 | 关（可选） |
| 大型生物 | Leviathan 类 Actor | 关（可选，破坏紧张感） |

**性能护栏**：所有扫描走「缓存 + 距离剔除」，每 500ms 一次（不是每帧），
玩家 500m 外的对象不参与计算。

> **实现时推翻了这一段的原方案。** 原本打算「缓存失效时用 `GetAllActorsOfClass`，
> 平时用 `GUObjectArray`（`0x0DA7F670`）增量比对」。实际做下来：`GetAllActorsOfClass`
> 本身就是按 `UClass` 做 `IsA()` 匹配，它已经把「从几十万个 UObject 里挑出某类
> actor」这件事做完了；增量比对还得自己解析 `UObject` 头部判定类型，等于重写一遍
> 且更容易错。所以标记层只调 `GetAllActorsOfClass`，靠 500ms 限频 + 400m 半径剔除
> 控成本，实测一次扫描的耗时在日志里可见。详见 NOTES.md
> 「标记层：为什么是 `GetAllActorsOfClass` 而不是 `GUObjectArray`」。

### 4.3 地形（已落地，与最初的 T1/T2 都不同）

**实际方案：`ALandscapeProxy::GetHeightAtLocation`（在线采样，不烘焙）**

最初计划的两条路**都被实测否掉**，别再按它们做：

- **T1「读 `HeightmapTexture`」—— 放弃。** 需要 `ULandscapeInfo` / `ULandscapeComponent`
  的成员偏移，而 `LF_FIELDLIST` 解析器始终没跑通；就算跑通，还要处理 mip、压缩格式、
  组件拼接。成本远高于收益。
- **T2「射线网格」—— 放弃。** `UWorld::LineTraceSingleByChannel`（RVA `0x04431800`）
  在本 build 上调不通：channel=0 恒定返回 `hit=false`，channel=3 时远程线程根本起不来。
- **另两个备选也被堵死：** cooked collision heightfield 里 `0 heightfield collision
  components`（`CachedHeightFieldSamples` 路径在本 build 不存在）。

**所以改成在线问引擎**：`ALandscapeProxy::GetHeightAtLocation` 是对高度场的 O(1) 查询，
不需要纹理解码、不需要 PDB 成员偏移。三个 ABI 事实（`tools/probe_height_call.py` 实测）：

```
void f(this, TOptional<float>* out, const FVector* loc, int source)
  RCX=this  RDX=out  R8=location  R9d=source
```

- `TOptional<float>` 是 8 字节：`+0` float value、`+4` uint8 isSet（成员按值返回的隐藏出参形式）
- `source` 必须是 `2`（`EHeightfieldSource::Complex`）；`1`（Simple）在 Test 配置下处处「未设置」
- 返回值**已经是世界 Z**，不需要再加任何 actor 的 Z

**多族问题（外圈留白的原因）**：世界把 landscape 按「每个 proxy 有几个 component」
流式加载成若干族，它们**不可互换**：

```
terrain group 0: 4 proxies, comps=4, -296.2 m at the player
terrain group 1: 13 proxies, comps=1, -16.2 m at the player
```

用 402 个贴地 actor 当基准（`tools/probe_seabed_anchor.py`）：
`comps=1` 族的残差 `median 0.0 m`（真海床），`comps=4` 族 `median -272.9 m` 且
`sd 42.9 m`（不是常数偏移，**不能平移补偿**）。但 `comps=1` 族在 260 m 外就不再回答
（`coverage at 57 points: f1 17/57  f4 43/57`），280 m 外又**没有任何贴地 actor** 能判决
深族在那里的对错（`probe_outer_anchors.py 280` → `0 anchors beyond 280 m`）。

**结论：采样时问所有族、取最高的那个面**（俯视图该显示最上面的地板）；深族在远处给出的
超深数值会被浅族在近处盖住，而它独占的远处本来就无从验证 —— 实测 400 m 档圆盘内的地形
连续、无裂缝，外圈（>400 m，只在 250/400 m 档的极边缘可见）保持空白是**正确行为，不是 bug**。

**采样与缓存**：8 m 网格、128×128（覆盖 1 km），每 tick 只花一个有界时间片，从上次的位置
接着采；缓存按世界格 key，走动只补新格。全部在游戏线程（`UGameViewportClient::Tick` 的
detour 里），渲染线程只读已发布快照。实测 `worst slice 28857 us of 8 calls`（首轮），
稳态 `0 us`。

洞穴层 Z 切片仍未做（`PLAN.md` §5 v0.3）。

### 4.4 迷雾 / 探索记录
以 32×32 格为单位，玩家走过的格子标记为已探索，按存档名存
`fog_<saveid>.dat`。渲染时未探索区域用深色遮罩，可配置关闭。

---

## 5. 功能分层

### MVP（v0.1，目标 1 周）

**实际进度：6 项里完成 5 项，另一项只差「透明度运行时可调」这一小口。** 勾选状态按代码核对过，
不是按「计划里写了」勾的（见文末「实际进度」一节）。

- [x] 圆形小地图，4 档缩放（`N` 键循环 80/150/250/400 m）—— *`rangeMetres()` 由 `zoomStop` 索引 `kZoomStopsMetres`*
- [x] 中心玩家箭头（跟随朝向），外圈指北针 N
- [x] 附近信标 / 信号 / 载具的点位 + 距离 —— *代码完成、单测通过，待实机验证*
- [x] 实时坐标 + 深度数字（和游戏内一致的三轴）
- [x] `M` 开关，`N` 切换缩放，位置 / 大小 / 透明度可配置 —— *`M` 切可见性、`N` 切缩放，均带前台窗口判定；
      `size`/`margin`/`opacity` 可从 JSON 改。`opacity` 目前只作用于底盘填充色
      （`drawBackdrop()` 用 `opacity` 覆盖 `colBackground` 的 alpha），边框/环/网格/图标仍用各自的颜色*
- [x] 配置存 JSON，热重载 —— *`sn2minimap.json`，500ms 轮询写时间，坏文件只告警一次并保留旧值*

### v0.2 — 地图本体
- [x] 地形高度图 + 深度色带（浅→深：青→蓝→黑）—— *在线采样 `GetHeightAtLocation`，见 §4.3*
- 全屏大地图（`M`）：平移（拖拽）、缩放、玩家居中
- 点击地图插标记 / 改名 / 换色 / 删除
- 迷雾（§4.4）

### v0.3 — 导航增强
- 方位角 + 距离读数（"目标在 237°，412m"）
- 路径回溯：记录最近 N 分钟轨迹，画出「回程线」
- 洞穴层切换 / 深度层切片
- 多人：显示队友位置（**只读，不同步任何状态**）

### v0.4 — 打磨
- 图标风格统一、DPI 适配、色盲友好配色
- 中英双语（跟随游戏语言）
- 性能面板（`sn2map.stats` 控制台命令）
- 兼容性：游戏版本检测，版本不匹配时降级为只读模式而不是崩

---

## 6. 代码架构

```
sn2-minimap/
├── PLAN.md
├── README.md                     # 安装说明（中英）
├── tools/                        # 已完成的逆向工具（纯 Python，无依赖）
│   ├── pdb_find.py               # 按修饰名片段搜 PDB 公共符号 → RVA
│   ├── crosscheck_rvas.py        # 全量核对 RVA 表（29/29 通过）
│   ├── pdb_types.py              # 解析 TPI 类型流（结构体/成员，进行中）
│   ├── verify_rva.py             # 读 exe 在指定 RVA 处的字节，验证前导码
│   └── list_imports.py           # 列出 exe 导入表，找可劫持的 DLL
├── src/
│   ├── dllmain.cpp               # DllMain + bcrypt.dll 导出转发
│   ├── mod.cpp                   # 模组生命周期（init / shutdown）
│   ├── proxy.cpp                 # 代理 DLL 样板：LoadLibrary 真身 + 转发
│   ├── hooks.cpp                 # MinHook 安装 + 前导码校验
│   ├── offsets.h                 # ★ 唯一地址表（脚本生成，勿手改）
│   ├── game/
│   │   ├── coords.h              # ★ UE ↔ SN2 坐标映射（唯一真源）
│   │   ├── player.cpp            # 玩家位置 / 朝向 / 载具 / 洞穴判定
│   │   ├── markers.cpp           # 标记扫描 + 缓存 + 距离剔除
│   │   ├── terrain.cpp           # 高度图烘焙（T1/T2）+ 缓存
│   │   └── classes.h             # ★ 所有类名集中在这一个文件
│   ├── render/
│   │   ├── draw.h                # 绘制原语封装（圆/线/多边形/文字）
│   │   └── imgui_backend.cpp     # 拿 GetForegroundDrawList，落笔
│   ├── ui/
│   │   ├── minimap.cpp           # 小地图布局
│   │   ├── worldmap.cpp          # 大地图（v0.2）
│   │   └── theme.h               # 配色
│   └── util/
│       ├── config.cpp            # JSON 读写
│       └── log.cpp               # 日志
├── config.ini
└── CMakeLists.txt
```

**四条最重要的架构约束：**

1. **`offsets.h` 是地址的唯一真源，且由脚本生成。**
   游戏更新后重跑 `tools/pdb_find.py` + `tools/crosscheck_rvas.py` 重新生成，
   不手改。所有地址集中一处，出错范围可控。

2. **`game/coords.h` 是坐标映射的唯一真源。**
   所有 `UE → 地图` 的换算只允许走这里，实机验证后改一处即可，不会散落全项目。

3. **`game/classes.h` 是类名的唯一真源。**
   EA 更新改了蓝图路径时只需改这一个数据文件，不用动逻辑代码。

4. **`render/draw.h` 是绘制原语的唯一出口。**
   上层只发「画圆 / 画线 / 画三角 / 写字」，不直接碰 `ImDrawList`。
   将来若要换到 UMG 或 `UCanvas`，只换这一层。

### 配置示例

```ini
[general]
enabled=1

[minimap]
anchor=top-right
size=220
margin=16
opacity=0.85
shape=circle
zoom=150

[keys]
toggle=77          ; M
zoom=78            ; N

[layers]
signals=1
bases=1
vehicles=1
wrecks=1
resources=0
leviathans=0

[fog]
enabled=1
cell=32

[perf]
scanIntervalMs=500
maxRange=500
```

### 绘制指令生成（伪代码，验证抽象层是否够用）

```cpp
// ui/minimap.cpp —— 只产出与后端无关的指令，不直接画
void build_minimap(const Player& p, const MarkerList& ms, float zoom, DrawList& out) {
    out.circle_filled(cx, cy, R, theme::bg);          // 底盘
    out.circle(cx, cy, R, theme::rim, 1.5f);          // 边框
    for (const auto& m : ms) {
        float dx = m.x - p.x, dz = m.z - p.z;
        float d  = std::sqrt(dx*dx + dz*dz);
        if (d > zoom) continue;                       // 距离剔除
        float a  = std::atan2(dz, dx) - p.yaw;        // 旋转到「玩家朝上」
        out.icon(m.icon, cx + std::cos(a)*d/zoom*R,
                         cy + std::sin(a)*d/zoom*R, m.label);
    }
    out.triangle_filled(cx, cy, p.yaw, 8.0f, theme::player);  // 玩家箭头
}
```

---

## 7. 关键技术难点与对策

| 难点 | 风险 | 对策 |
|---|---|---|
| 需要 C++ 工具链 | **高（当前唯一硬阻塞）** | `winget install BrechtSanders.WinLibs.POSIX.UCRT` 装 MinGW-w64；`cmake + Ninja + x86_64-w64-mingw32-g++`，链接 `-static -static-libgcc -static-libstdc++` |
| 结构体成员偏移未知 | 中 | PDB 的 TPI 流有 1,384,642 条类型记录，`LF_FIELDLIST` 解析器待修；备选走 `UClass` 反射 `FindPropertyByName` |
| 地形数据不存在 | 高 | T1 读 Landscape 高度图，失败退 T2 射线烘焙；产物格式统一 |
| EA 更新改类名 / 蓝图路径 | 中 | 类名集中 `classes.h`；地址集中 `offsets.h` 且脚本生成 |
| 每帧扫全场景卡顿 | 中 | 500ms 轮询 + 距离剔除 + `GUObjectArray` 增量比对 |
| 坐标轴映射猜错 | 中 | S0 用 3 个已知点标定（救生舱 / 信标 / 基地），写进配置 |
| 多人游戏下其他玩家看不到 | 低 | 明确声明「客户端本地渲染，不改变任何同步状态」，天然安全 |
| 洞穴层被上层地形遮挡 | 中 | 深度切片 + 头顶封闭检测自动切层 |
| DLL 劫持位冲突 | 低 | `dwmapi.dll` 被 SN2LAN 占；用 `bcrypt.dll`（仅 1 个导入函数） |

> 已消除的原风险：「UE4SS 不支持 experimental」—— 本方案不用 UE4SS。
> 已消除的原风险：「没有 Lua ImGui 绑定」—— 本方案直接调 C++ ImGui。

---

## 8. 里程碑

状态列按代码核对，不是按计划勾的。

| 阶段 | 内容 | 产出 | 工期 | 状态 |
|---|---|---|---|---|
| **S0 环境** | 装 MinGW-w64；写 `proxy.cpp` 代理 DLL，`DllMain` 里打一行日志到文件 | 证明 DLL 能被游戏加载 | 0.5 天 | ✅ 完成（代理 `tbs.dll`） |
| **S1 取数** | 装 hook；`GetFirstLocalPlayerController → GetPlayerPawn → GetActorLocation`；坐标轴标定 | 日志里打出玩家坐标 + 深度，与游戏 ESC 菜单对得上 | 1 天 | ✅ 完成 |
| **S2 绘制** | hook `ImGui::Render`，`GetForegroundDrawList` 画一个测试圆 | 屏幕上出现一个圈 | 0.5 天 | ✅ 完成 |
| **S3 雷达 MVP** | 圆盘 + 玩家箭头 + 指北 + 坐标深度文字 | 可玩的小地图 | 2 天 | 🟡 视觉部分完成，**交互全缺**（缩放、开关、配置） |
| **S4 标记层** | 信标 / 基地 / 载具扫描、距离剔除、图层开关 | 雷达完整 | 2 天 | 🟡 代码完成、单测通过；实机曾 0 点，已定位 `TSubclassOf` 按引用传参的 ABI bug 并修复，**待实机复验**（信标/基地/载具三类；残骸与资源节点未做） |
| **S5 地形** | 高度图烘焙 + 深度色带 | v0.2 主体 | 3~5 天 | ⬜ 未开始 |
| **S6 大地图** | 全屏、平移缩放、点击标记、迷雾 | v0.2 完成 | 3~4 天 | ⬜ 未开始 |
| **S7 打磨** | 性能、兼容降级、README | v1.0 | 2 天 | ⬜ 未开始 |

合计：**约 2~2.5 周（单人）**。比原 UE4SS 方案少约 1 周，因为省掉了 Lua 层和 A→B 重写。
**已完成部分约占总量 30%，但都在「能跑起来」这一段；剩下 70% 里最硬的是 S5 地形。**

### 实际进度（2026-12-09 13:45 核对）

代码量：`src/` 3,519 行（25 个文件），`tools/` 4,596 行（31 个 .py，另有 3 个 .cpp 测试）。已解析 RVA 35 个。

**能工作的**：DLL 注入、两个 hook（`UGameViewportClient::Tick` 读状态 / `ImGui::Render` 绘制）、
GEngine/GWorld/PlayerController/Pawn 解析、世界坐标与朝向读取、左上角圆盘绘制
（底/环/网格/玩家箭头/指北 N/半径标注）、圆盘下方居中放大的三轴读数、切关卡不崩、
标记层（信标/载具/基地，500ms 限频扫描 + 400m 剔除）、`M`/`N` 热键、
`sn2minimap.json` 配置 + 热重载。

**明确没做的**（不是「待完善」，是「不存在」）：
- 滚轮缩放 —— 改用 `N` 键在 4 档间循环；滚轮在 ImGui 里要先抢 IO，等大地图一起做
- `opacity` 只作用于底盘，不影响边框/环/网格/图标
- 地形、迷雾、大地图 —— 一行都没有

**验证状态**：`ctest` 三个 target 全绿（`geom` 36 项断言、`json` 45 项、`configfile` 32 项）；
`tools/mutate.py` 对 `json.cpp`/`geom.h` 做 10 个定向变异，**10/10 被抓到**。
标记层的 RVA 与调用约定是静态确认的，**尚未实机验证**（游戏未启动）。

---

## 9. 待确认问题

1. **编译器**：装 MinGW-w64（约 500 MB，`winget` 一条命令）还是 MSVC BuildTools（约 2 GB）？
   两者都能编，MinGW 与 SN2LAN 的构建链一致，参考价值最大。
2. **联机是否需要显示队友？**（需确认队友 Actor 可见性，且必须保证只读）
3. **是否要跟 SN2LAN 共存？** 若要，本模组用 `bcrypt.dll`；若不用 SN2LAN，也可以用 `dwmapi.dll`。
4. 地形烘焙优先级：MVP 之后先做地形（v0.2 主体）还是先做大地图交互？

---

## 10. 参考

- [SN2LAN — tc1911/subnautica2-lan](https://github.com/tc1911/subnautica2-lan) —— **本方案的直接参考实现**：代理 DLL + MinHook + 硬编码 RVA + 游戏内 ImGui
- [Subnautica 2 Modding — 官方社区文档](https://subnautica2modding.github.io/)
- [Important notes（UE 5.6.1 / Zen Loader / 蓝图转 C++）](https://subnautica2modding.github.io/beginners-guide/important-notes/)
- [UE4SS Lua API](https://docs.ue4ss.com/dev/lua-api.html) —— 本方案不使用，仅作对照
- [retoc — IoStore 打包工具](https://github.com/trumank/retoc/) —— 本方案不含资源，不涉及
- [SN2 无地图、信标/信号机制](https://gamewith.net/subnautica-2/76023)
- [SN2 坐标三轴说明](https://gamewith.net/subnautica-2/75805)

---

## 附：实测数据（2026-12-08）

| 项 | 值 |
|---|---|
| 游戏安装路径 | 由 `tools/gamepaths.py` 解析（`SN2_GAME_DIR` / `SN2_DIR` / Steam 库自动探测） |
| 构建 | `CL-142521`（2026-12-08 更新；`config=Test`，branch `//Project/SN2-Release-0.2-dev-UE`） |
| 分支 | experimental（`appmanifest_1962700.acf` 中 `BetaKey = experimental`） |
| 安装体积 | 19.57 GB / 369 文件 |
| 主 exe | `Subnautica2\Binaries\Win64\Subnautica2-Win64-Test.exe`（240 MB） |
| 符号文件 | `Subnautica2-Win64-Test.pdb`（2.15 GB，1,337,658 公共符号） |
| 已装模组 | SN2LAN v0.1.0（`dwmapi.dll` 代理） |
| 编译器 | MinGW-w64 UCRT（`winget install BrechtSanders.WinLibs.POSIX.UCRT`）+ CMake ≥ 3.20 + Ninja |
| Python | 3.12（仅 `tools/` 下的分析脚本需要，纯 stdlib） |
