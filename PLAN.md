# SN2Minimap — 深海迷航 2 小地图模组 · 技术方案 v0.3

> 目标游戏：Subnautica 2（Early Access，UE 5.6.1）
> 模组形态：**SN2Loader 插件**（C++ / MinGW-w64，绘制走游戏自带的 ImGui）
> 本文档定方案与**已落地的实测结论**，不含成品代码正文。

---

## 0. 已锁定的决策

| 决策项 | 结论 | 影响 |
|---|---|---|
| 形态 | **先雷达（v0.1），后地图（v0.2）** | 里程碑拆两期，v0.1 先交付可玩 |
| 技术路线 | **原生 C++ 直调 ImGui**（不用 UE4SS / 不用 Lua） | 见下方「阻塞项已解除」 |
| 加载方式 | **SN2Loader 插件**，不再自带代理 DLL | 见 §2.1 |
| 地形 | **在线采样 `GetHeightAtLocation`**，不烘焙 | 见 §4.3 |
| 受众 | **先自己玩，成熟再发** | 前期砍掉 i18n / 兼容降级层 / 配置 UI |
| 游戏环境 | **experimental 分支** | ✅ 可直接开发，不是阻塞项 |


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

**原方案（UE4SS + Lua 数据层 + C++ 插件）作废，改为原生 C++ 插件。**

- 不需要 UE4SS → 不受「不支持 experimental」限制
- 不需要 Lua → 少一层进程内 IPC，性能更好
- 不需要 C++ 插件走 `AHUD::PostRender` → 直接复用游戏**已经在跑的 ImGui**，`GetForegroundDrawList()` 拿到画布就能画，比 `UCanvas` 反射调用简单一个数量级
- 工程结构与 SN2LAN 同构（RVA 表 + MinHook），有现成参考实现

#### ⚠️ 曾经注意过、现已不需要的问题：DLL 劫持位冲突

> **历史记录。** 这一节讨论的是「自己占哪个系统 DLL 槽」，而那个做法已经废弃 ——
> 现在由 SN2Loader 统一占 `dwmapi.dll`，模组只是 `mods/` 下的一个插件（§2.1）。
> 之所以保留：它解释了为什么早期用 `bcrypt.dll`、后来又换成 `tbs.dll`，
> 以及「每多装一个模组就要再找一个空槽」这个真实痛点 —— 正是它促成了插件化。

当时查过 exe 导入表（44 个 DLL），候选是 `bcrypt.dll`（1 个导入函数，首选）、
`tbs.dll` / `UxTheme.dll` / `PROPSYS.dll`（各 1 个）、`VERSION.dll`（3 个）、
`IPHLPAPI.DLL`（5 个）。

#### 🔄 修正此前判断：「每次更新换特征码不可持续」

这个判断**当时对，现在不对了**。前提变了：

- 旧前提：没有符号，改版本 = 重新逆向 → 不可持续
- 新前提：**有官方 PDB**，改版本 = 跑一遍 `tools/pdb_find.py` 重新生成 RVA 表 → **2 秒，全自动**

所以「跟着 experimental 更新」是**可行**的，代价极低。这也反过来支持「直接在当前 experimental 上开发」：不需要冻结版本，不需要副本。

#### 仍待解决（不阻塞）

1. ~~**结构体成员偏移**~~ —— **已证明不需要**。走 `UClass` 反射那条备选也没用上：
   实际需要的几个调用（`GetHeightAtLocation`、`GetActorLocation`）都是公开符号，
   只需 RVA 和调用约定；少数必须直接读的偏移（`UWorld+0x1C8 Levels[]`、
   `ULevel+0xA0 Actors[]` 等）是**实机探针一步一步试出来的**，记在 `NOTES.md` 里。
   `LF_FIELDLIST` 解析器至今没跑通，也没有再需要它。
2. ~~**需要 C++ 工具链**~~ —— **已装并跑通**：MinGW-w64 UCRT，构建链
   `cmake + Ninja + x86_64-w64-mingw32-g++`，链接 `-static -static-libgcc -static-libstdc++`
   （游戏目录没有 libstdc++）。这一条现在是 `sn2_add_plugin` 帮你加。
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

### 2.1 加载器：SN2Loader 插件（不是自带代理 DLL）

**结论：本模组不再是代理 DLL，而是 SN2Loader 的一个插件。** 这条路走过了三版：

1. **UE4SS —— 一开始就否掉。** 它靠扫描内存特征码定位引擎反射系统，每换一个
   experimental 构建就要重新适配；而且 SN2 版 UE4SS 明确不支持 experimental。
2. **自带代理 DLL（v0~v0.1，已废弃）**：占 `bcrypt.dll` 槽，`DllMain` 里
   `LoadLibrary` 真身并转发导出，自己 MinHook。能用，但**每个模组都要抢一个 DLL 槽**，
   装第二个模组就得翻导入表找下一个空位；`dwmapi.dll` 已被 SN2LAN 占了。
3. **SN2Loader 插件（当前）**：`dwmapi.dll` 槽由 [SN2Loader](https://github.com/tc1911/subnautica2-loader)
   统一占用，它扫描 `mods/<id>/mod.json` 后加载各个插件 DLL，并**代为安装 hook、
   提供绘制入口**。本模组只剩业务代码。

```
Subnautica2/Binaries/Win64/
├── Subnautica2-Win64-Test.exe
├── Subnautica2-Win64-Test.pdb     ← 游戏自带的 2.15 GB 符号文件
├── dwmapi.dll                     ← SN2Loader
└── mods/
    ├── sn2-minimap/{mod.json, sn2-minimap.dll}
    └── sn2-lan/…
```

**插件契约**（`sdk/` 里的头文件为准）：

- 导出一个 `SN2_PLUGIN_ENTRY`；`SN2_ABI_VERSION` 必须对上加载器
- `mod.json` 声明 `compiler: mingw-w64`、`crt: ucrt`、`arch: x64` —— 不一致加载器会拒载
- 游戏线程回调用 `api->register_world_tick(&callback)`（加载器持有 `UWorld::Tick` 的唯一
  detour 并分发给所有插件），绘制用 `api->register_draw()`；插件自己不再装任何钩子
- 日志统一进 `logs/loader.log`，不再自己开文件

**代价与收益**：代价是依赖上游加载器（已升级到 `60ad3d0e` 并实机验证两插件共存）；
收益是地址解析、hook 安装、崩溃兜底都不用自己维护，且和联机插件不抢槽位。

**地址仍从 PDB 取**：所有需要的调用都是 PDB 里的公开符号，重生成地址表只需
`python tools/gen_offsets.py`，不需要任何逆向工作。

### 2.2 引擎版本与打包

- EA 首发 **UE 5.6.1**，当前 experimental 构建为 `CL-142521`（`config=Test`）。
- 资源类模组必须走 **Zen Loader / IoStore（.pak + .utoc + .ucas）**，工具链 [retoc](https://github.com/trumank/retoc/)。
- **本模组不含任何游戏资源**，只有一个 DLL，不涉及打包 → 这是选 native DLL 的附带好处。

### 2.3 可用 API：直接调引擎 C++

不需要 UE4SS 的 Lua 封装，PDB 里能查到的函数都能直接调。**下表以 `src/offsets.h`
为准**（它由脚本生成，是唯一真源；这里只列实际用到的）：

| 符号 | RVA | 用途 |
|---|---|---|
| `?Tick@UWorld` | `0x0487FC80` | 游戏线程入口（**由加载器装钩并分发**，插件只注册回调） |
| `?ImGui::Render` | `0x06096D70` | 绘制 hook（由加载器装） |
| `?GetForegroundDrawList@ImGui` | `0x0606E0A0` | 拿前景画布 |
| `?GetIO@ImGui` | `0x0606E330` | 显示尺寸 / DPI |
| `?CalcTextSize@ImGui` | `0x05FF2E40` | 文字度量（读数居中） |
| `?AddLine@ImDrawList` | `0x05FDF880` | 网格、连线 |
| `?AddCircle@ImDrawList` | `0x05FDD100` | 距离环 |
| `?AddCircleFilled@ImDrawList` | `0x05FDD1E0` | 圆盘底、标记点 |
| `?AddRect@ImDrawList` | `0x05FE0E40` | 边框 |
| `?AddRectFilled@ImDrawList` | `0x05FE0F40` | **地形块** |
| `?AddTriangleFilled@ImDrawList` | `0x05FE2A20` | 玩家箭头 |
| `?AddPolyline@ImDrawList` | `0x05FDFEF0` | 折线 |
| `?AddConvexPolyFilled@ImDrawList` | `0x05FDE160` | 扇形（预留迷雾） |
| `?AddText@ImDrawList` | `0x05FE13B0` | 文字 |
| `?PathArcTo@ImDrawList` | `0x0608EBC0` | 弧线 |
| `?GEngine` | `0x0DC54ED8` | 对象图根 |
| `?GWorld` | `0x0DC51A08` | 当前世界（`UWorldProxy`） |
| `?GUObjectArray` | `0x0DA89670` | 全局对象表 |
| `?GIsRequestingExit` | `0x0D9955A4` | 关服标志；翻转后一切可疑 |
| `?Engine::GetFirstLocalPlayerController` | `0x04FC6970` | 本地 PlayerController |
| `?PlayerController::GetLocalPlayer` | `0x04B52890` | 本地玩家 |
| `?UGameplayStatics::GetPlayerPawn` | `0x046D7DB0` | 玩家 Pawn |
| `?AActor::GetActorLocation` | `0x041A29C0` | 世界坐标 |
| `?AActor::GetActorForwardVector` | `0x066FD840` | 朝向（箭头旋转） |
| `?APawn::GetPawnViewLocation` | `0x04A69CF0` | 无 RootComponent 时的兜底 |
| `?AActor::StaticClass` | `0x03979990` | 取 UClass（遍历用） |
| `?UObject::GetWorld` | `0x017B3F60` | 拿 UWorld |
| `?FName::GetEntry` | `0x015CE370` | `FNameEntryId → FNameEntry*` |
| `?FNameEntry::GetName` | `0x015D11F0` | `FNameEntry → wchar_t[256]` |
| `?ALandscapeProxy::GetHeightAtLocation` | `0x03985520` | **地形高度**（见 §4.3） |
| `?UWorld::LineTraceSingleByChannel` | `0x04431800` | ⚠️ **不可用**：channel=0 恒 `hit=false`，channel=3 起不了远程线程 |
| `?UGameplayStatics::GetAllActorsOfClass` | `0x046D4370` | ⚠️ **不可用**：对本作的五个 UClass 全返回 0 实例 |

**两个「查得到但用不了」的符号值得记住** —— 它们都是文档里最常推荐的通用做法，
但在 SN2 这个构建上失效，害我分别白跑了一轮：

- `GetAllActorsOfClass` 返回空不是参数写错，是这个游戏的 Actor 不在它枚举的路径上。
  换成**遍历关卡 actor 数组 + 按类名分类**才拿到东西（见 `markers.cpp`）。
- `LineTraceSingleByChannel` 的失败更隐蔽：调用不崩，只是 `hit` 恒 false。

**更新构建时如何重新取地址**（这是「跟着 experimental 更新」可行的关键）：

```bash
python tools/pdb_find.py "@ImGui@@"          # 按修饰名片段搜索
python tools/gen_offsets.py                  # 重新生成 src/offsets.h
python tools/crosscheck_rvas.py              # 全量核对 RVA 表
python tools/verify_rva.py                   # 读 exe 字节，校验前导码
```

PDB 全量扫描 1,337,658 个符号约 **2 秒**，地址表可脚本重新生成，不需要任何逆向工作。

### 2.4 坐标系（已实机验证，与最初的猜测不同）

游戏 HUD 的三轴实测是：

| 游戏坐标 | 含义 | 与 UE 的关系 |
|---|---|---|
| X | 东西 | `SN2.X = UE.X` |
| Y | 南北 | `SN2.Y = UE.Y` |
| Z | 深度 | `SN2.Z = UE.Z / 100`，**`depth = -UE.Z / 100`** |

**最初猜错了**：设计稿写的是「Y 是高度、Z 是南北」，即 UE 的 Z（上）对应游戏 Y。
实机立刻否掉 —— 下潜时 UE 的 **Z 从 2.4 掉到 -13.8**，而 forward 向量的 Z 分量恒为 0.00。
结论是 UE 的 Z 就是竖直轴，游戏也把它叫 Z，`depth = -Z / 100`（厘米→米）。

**北向是 `-Y`，不是猜的，是走出来的**：朝游戏罗盘 `0°`（北）直游 104.6 m，
位移 `dX -0.50 / dY -104.60`；再朝 `90°`（东）游，位移 `dX +51.4 / dY +0.6`。
两次自洽：**罗盘 0° → 世界 -Y，罗盘 90° → 世界 +X**。

> 这几个数是整块地图的基准，任何涉及朝向的改动都要拿它们复核。曾经因为一次
> 采样时机不对（抓图时玩家在转身）得出「差 86°」的错误结论，见 NOTES.md。

实测一致性：模组读数 `X -3370 Y 4339 Z -8` 与游戏 HUD 逐位吻合。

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

### ✅ 决策：**原生 C++ 插件 + ImGui 前景画布**

- **一种产物**：一个插件 DLL，无 Lua、无 UE4SS、无 pak、无资源。
- **一个绘制入口**：加载器在 `ImGui::Render` 前调用 `register_draw` 回调 →
  取 `GetForegroundDrawList()` → 画。
- **一个数据入口**：`GEngine → GetFirstLocalPlayerController → GetPlayerPawn → GetActorLocation`，
  由加载器的 world tick 分发每帧调用（`api->register_world_tick`）。
- **一张地址表**：所有 RVA 集中在 `offsets.h`，更新时用脚本重新生成。

> 相比原「A → B 两段式」：省掉了「先做 Lua 版再推翻重写」的一整轮，
> 也省掉了 Lua↔C++ 的 IPC 层。风险反而更低 —— 因为**地址来自官方符号，不来自猜测**。

> 早期版本还自己占一个系统 DLL 槽（`bcrypt.dll` / `tbs.dll`）。这个做法已废弃：
> 见 §2.1，现在由 SN2Loader 统一占槽并代装 hook。

---

## 4. 数据来源设计

### 4.1 玩家状态（每帧）
- `GetPlayerPawn` → `GetActorLocation`（世界坐标）+ `GetActorForwardVector`（朝向）
- 深度 = `-Z_ue / 100`（UE 的 Z 轴向上，厘米→米）
- 是否在载具内：读 Actor 的类名判断（`tadpole/trident/submersible/vehicle`）
- 是否在洞穴内：从玩家位置向上 `LineTraceSingleByChannel` —— **这条没做成**，
  该函数在本 build 上调不通（§2.3）。洞穴层需要另一条路（v0.3）

### 4.2 动态标记（每 500ms ~ 1s 扫描一次，**不要每帧**）

| 图层 | 数据源 | 状态 |
|---|---|---|
| 信标 / 信号 | 类名 `BP_Beacon_Scannable_C` 等 | ✅ 开 |
| 基地 | `BP_BaseModule_*` 聚类成一个点 | ✅ 开 |
| 载具 | `tadpole/trident/submersible/vehicle` | ✅ 开（世界里没载具时自然为 0） |
| 残骸 / POI | — | ⬜ 未做 |
| 资源节点 | — | ⬜ 未做（可选） |
| 大型生物 | — | ⬜ 未做（可选，破坏紧张感） |

**性能护栏**：扫描 500 ms 限频（不是每帧），400 m 外不参与计算，类名→kind 用
2048 槽线性探测表缓存（每个类只解一次名字）。

> **这一节的原方案被实机推翻两次，两次的方向都是「更笨但更对」。**
>
> 第 1 版：`GetAllActorsOfClass` 抓五个 C++ 类（`UWEPingMarker`、`ASN2Trident`…）。
> 实测**全部 0 实例**——游戏用的是蓝图类，那几个 C++ 类各只有一个 CDO。
>
> 第 2 版：改成 `GUObjectArray` 增量比对 + 类查询。也行不通：增量遍历把「每个对象多读
> 两个指针」摊到一百多万个对象上，而 actor 只占其中很少一部分。
>
> 第 3 版（现行）：遍历 `UWorld+0x1C8 Levels[] → ULevel+0xA0 Actors[]`，
> 读 `+0x10` 拿 UClass、`+0x18` 拿 FNameEntryId，按**类名字符串**分类。
> 唯一的坑：名字要从 `cls + 0x18` 读，不是 `actor + 0x18` ——
> actor 自己那个 FName 是实例标签（`BP_Beacon_Scannable_C_3`，带 `_数字` 后缀），
> 看起来很像对的，实际会把分类表打歪。
>
> 实测基线：`59 shown, 59 in range (actors≈19900 rawBeacons=99 basePieces=459 bases=8
> rawVehicles=7 vehicles=1 classes=380)`。细节见 NOTES.md「根因：不是传参，是那五个类根本没有实例」。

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
接着采；缓存按世界格 key，走动只补新格。全部在游戏线程（world tick 回调里），
渲染线程只读已发布快照。实测 `worst slice 28857 us of 8 calls`（首轮），
稳态 `0 us`。

**填充必须能重启，否则圆盘看起来像「只加载附近」**（2026-12-12 修）。环形填充有两条结束路径：

- **futility 停**：整环 90% 没有 landscape → 置 `fillExhausted_`。玩家跨格时清掉它，
  这条路一直是通的。
- **走满停**：`windowHalf_ > maxRing`（64 > 63）是循环自己的守卫，**不置任何标志**。
  于是站着不动足够久（填满 128 环）之后，这个窗口就被永久钉住了 —— 之后走进去的格
  全部以 NaN 发布，圆盘在那里露底盘背景。因为是「走开的方向先变空」，看起来像一个
  加载半径，而不是一个 bug。

修法是把判定抽成 `terrainFillRestart(moved, fillExhausted, windowHalf)`（`src/game/terrain.h`），
`moved && (fillExhausted || windowHalf > kTerrainHalf - 1)` 都重启。配套的一处同样重要：
`++spent` 从「取格之后」移到「tag 比较之后」—— 重启后的第一趟要重读全部 16129 格，
按 tag 跳过是纯比较，若也计入预算，64 次的预算意味着要游 4 秒才尝试第一个新样本。

实机判据是日志里的 `samples` 是否还在涨、`here` 是否不再是 nan：
修前 `#1620/#1680/#1740/#1800` 全是 `16129 samples ... here nan m`；修后
`#180: 0 ring, 16510 samples ... here -31.5 m`、`#240: 0 ring, 20827 samples ... here -301.3 m`。
单测 `tools/test_terrainfill.cpp` 钉住两条结束路径与「不动不重启」。

**洞穴层：数据不存在，不是没做。** 一度以为只要拿到「某一深度的面」就能画洞穴层，
于是给 `GetHeightAtLocation` 的 `location` 传入不同的 Z 去问（`tools/probe_zslice.py`）：
z=0 与 z=-60000 cm 的返回值**一字不差**（comps=4 族恒 -282.1 m，comps=1 族恒 -45.2 m），
`source` 也只有 =2 有返回值。也就是说引擎的答案与查询高度无关，问不出「脚下 300 m 处是什么」。
所以 v0.3 不做深度切片，改做**头顶警示**（§4.5）：圆盘只画最上面那一层，那就明说哪几块
上面有地形 —— 这是这张图关于「你头顶有东西」唯一能说的真话。

### 4.4 迷雾 / 探索记录 —— 已舍去
原计划以 32×32 格为单位标记已探索、按存档名存 `fog_<saveid>.dat`、未探索区用深色遮罩。
**决定不做**（2026-12-12）：一格 32 m 在 400 m 档上只有 12 px，粒度太粗；而圆盘本身
只有 320 px，一张「哪块去过哪块没去过」的图在这么小的面积上和地形色带抢同一片像素。
真要做等大地图（全屏、能缩放）上的探索记录，那时格子才有地方放。

### 4.5 头顶警示（v0.3 的洞穴替代）
圆盘的地形层只能画**每个位置最高的那个面**（§4.3 说了为什么问不出第二层）。代价很具体：
站在悬垂岩架下面，圆盘画的是岩架，和一片开阔浅滩长得一模一样。

所以不假装画洞穴，只说一件确实知道的事：**这一块上面有地形**。判定是
`ceilingOverhead(surfaceZCm, playerZCm, warnMetres)`（`src/render/ceiling.h`），
高于玩家 `ceilingWarnMetres`（默认 5 m，严格大于）的块用琥珀色叠色
（`ceilingWarnTint` 默认 0.75，叠在深度色带上而不是替换它 —— 悬垂下面的水深仍然是
玩家最想读的信息）。默认开启：要翻配置文件才能发现的警告已经失败了。

0.75 是量出来的不是猜的：同一位置（X -3381 Y 4338 Z -19.7，圆盘 18.3% 的块有头顶地形）
分别用 0.55 / 0.75 / 1.0 拍三张，叠在青绿浅滩上的结果分别是 (164,171,104) /
(196,167,79) / (237,164,46)。0.55 与浅滩本身的亮度太接近，看起来像脏了一块；
0.75 是明确分开的一层，底下的深度色带仍然读得出；1.0 把水深完全盖掉。

带警示的块和不带的块**不能合并成同一个矩形**，否则叠色会漫过悬垂边缘，把边界画错。
这是 `terrain_draw.cpp` 里 run 合并条件多一个 `thisCeiling == runCeiling` 的原因。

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
- [x] 圆盘交互：盘面点击换算世界坐标、盘内滚轮缩放、盘内按下拖动不再转视角
      —— *`ui/mousehook.cpp` 的 WH_MOUSE_LL 钩子在盘内吞掉按钮/滚轮/移动，
      判定发生在事件当刻（绘图时才发现「指针已移开」是错的，见 NOTES《圆盘上的鼠标》）；
      视角用 `AController::SetIgnoreLookInput` 门控。`tools/test_looklock.py` 实机：
      盘内拖动 `0.00°`（`+0x37a` 计数器 = 1）、盘外对照 `+15.70°`（= 0）；
      `tools/test_map_click.py` 点击/缩放全绿*
- [x] 全屏大地图（`M`）：平移（拖拽）、缩放、玩家居中
      —— *底图是离线烤的调色板位图（`assets/sn2map.bin`，6 级、256 色、
      源图 57.147 cm/texel、最细档 0.8 m/texel），运行时同色合并且按预算逐级放粗；
      见 NOTES《全屏大地图》。
      实机：`M` 出图、拖拽平移、滚轮缩放、`C` 居中。**还没做的：迷雾***
- [x] 地图朝向：北必须在上
      —— *投影原本假设「北 = +Y」，而实测北是 **-Y**（§3.3）。修法是把
      world-Y ↔ screen-Y 抽成 `ui/mapprojection.h` 里的纯函数，符号只写一次；
      `test_geom` 加「北在上」断言（此前 8 个单测没有一个测方向，这正是它能混过去的原因）。
      实机判据：`tools/test_orientation.py` 在面板中心上下各落一个点，比世界 Y —— 
      `up dY -180.0 m / down dY +180.0 m`，PASS*
- [x] 底图颜色与 wiki 一致（调色板通道序）
      —— *`MapAsset::paletteColour` 把 R,G,B 当成了 0xFFRRGGBB 拼，而 ImGui 要的是
      `0xAABBGGRR`（红在低字节），红蓝互换 —— 蓝白水域画成米黄、陆地画成蓝绿，
      这才是「全屏地图对不上 wiki」的主因。判据不是看图：底图是不透明矩形，像素必须
      **逐字节等于**某个调色板项，`tools/verify_basemap.py` 实测 ImGui 序命中 98.61%、
      R,G,B 序命中 0.00%（修之前正好相反）。`tools/test_mapasset.cpp` 现在直接读
      `sn2map.bin` 的文件头，逐项断言 `paletteColour` 的红在低字节、蓝在 bit16*
- [x] 点击地图插标记 / 改名 / 换色 / 删除
      —— *落盘 `markers_<saveid>.json`，每行一条（首行是 `{"v":1,"save":...}` 头），
      见 NOTES《玩家自己的标记》。存档 id 按「最新 mtime 的 `savegame_*.sav`」探测，
      配置键 `marksSaveId` 可钉住纠正。`tools/test_marks.py` 实机全绿：点击落点、
      `R` 改名、`F` 换色、再点同一点是选中而非重复落点、`Esc` 只清选中不关图、
      `Delete` 删除并回写、拖拽只平移不落点*
- ~~迷雾（§4.4）~~ 已舍去

### v0.3 — 导航增强
- 方位角 + 距离读数（"目标在 237°，412m"）
- 路径回溯：记录最近 N 分钟轨迹，画出「回程线」
- ~~洞穴层切换 / 深度层切片~~ → 数据不存在（§4.3），改为 **头顶警示**（§4.5）
- 多人：显示队友位置（**只读，不同步任何状态**）

### v0.4 — 打磨
- [ ] 图标风格统一、色盲友好配色
- [x] DPI 适配 —— `Config::uiScale`（0=跟随窗口 DPI，正数为固定系数），`ui/gamewindow.cpp`
      的 `resolveUiScale`；圆盘/大地图/标签/列表/命中半径/拖拽阈值全部乘缩放
- [x] 中英双语（跟随游戏语言）—— 已以界面中文化落地（见 v0.3）
- [x] 性能面板 —— `F3` 开关（`Config::showPerf`），`ui/perfpanel.cpp`
- [ ] 兼容性：游戏版本检测，版本不匹配时降级为只读模式而不是崩

---

## 6. 代码架构

```
sn2-minimap/
├── PLAN.md / NOTES.md / README.md
├── mod.json                      # SN2Loader 清单（abi 1、mingw-w64、ucrt、x64）
├── CMakeLists.txt                # sn2_add_plugin(...) 产出 mods/sn2-minimap/
├── sdk/                          # SN2Loader 的插件头（sn2/plugin.h 等）
├── tools/                        # 逆向与验证工具（纯 Python，无第三方依赖）
│   ├── pdb_find.py               # 按修饰名片段搜 PDB 公共符号 → RVA
│   ├── pdb_enum.py               # 枚举类/结构体，配合 dis_sym.py 找调用约定
│   ├── crosscheck_rvas.py        # 全量核对 RVA 表
│   ├── verify_rva.py             # 读 exe 在指定 RVA 处的字节，验证前导码
│   ├── gen_offsets.py            # 生成 src/offsets.h（唯一地址表）
│   ├── enter_world.py            # 驱动主菜单进存档（实机验证的前提）
│   ├── deploy.py                 # 编译 + 部署到 mods/
│   ├── test_palette.cpp 等       # 七个单测的源码
│   ├── bake_map.py               # 把 wiki 合成图烤成 assets/sn2map.bin（两段：python + C++）
│   ├── bake_compress.cpp         # MSZIP 只能用 Windows 的 Compress()，zlib 写不出合法帧
│   ├── wikimap/                  # 底图源图、8135 个带世界坐标的 wiki 点、投影拟合探针
│   └── scratch/                  # 已退役的一次性探针（git 忽略）
├── src/
│   ├── plugin.cpp                # SN2_PLUGIN_ENTRY：注册 world tick、注册绘制、读配置
│   ├── offsets.h                 # ★ 唯一地址表（脚本生成，勿手改）
│   ├── game/
│   │   ├── types.h               # FVector / 坐标换算等基础类型
│   │   ├── game.cpp              # GEngine→GWorld→PlayerController→Pawn 解析
│   │   ├── markers.cpp           # 标记扫描 + 分类 + 缓存 + 距离剔除
│   │   └── terrain.cpp           # 高度采样（GetHeightAtLocation）+ 增量网格缓存
│   ├── render/
│   │   ├── draw.cpp / draw.h     # 绘制原语封装（圆/线/多边形/文字）+ drawListStats
│   │   ├── imgui_abi.h          # 从游戏 ImGui 上下文取 DrawList 的 ABI 声明
│   │   ├── palette.h             # 深度色带（有单测，见下）
│   │   ├── mapasset.cpp / .h     # 读 assets/sn2map.bin（调色板位图的六级金字塔 + 地点表）
│   │   └── terrain_draw.cpp      # 屏幕块合并 + 深度分层上色
│   └── ui/
│       ├── minimap.cpp / .h      # 小地图布局与三轴读数
│       ├── bigmap.cpp / .h       # 全屏大地图：底图选级/合并/落预算、点、玩家、状态条
│       ├── basemap.h             # 二维贪心合并（纯函数，可单测）
│       ├── basemapgrid.h         # 从 mip 里切一块栅格（纯函数，可单测）
│       ├── config.h              # 全部可调项 + 颜色/缩放纯函数（可单测）
│       ├── configfile.cpp / .h   # sn2minimap.json 读写 + 模板
│       ├── settings.cpp / .h     # 运行时覆盖（控制台命令）
│       └── geom.h                # 圆盘/箭头的几何纯函数（可单测）
└── build/                        # CMake 输出（git 忽略）
```

**四条最重要的架构约束：**

1. **`offsets.h` 是地址的唯一真源，且由脚本生成。**
   游戏更新后重跑 `tools/pdb_find.py` + `tools/crosscheck_rvas.py` 重新生成，
   不手改。所有地址集中一处，出错范围可控。

2. **坐标系换算只有一处。**
   所有 `UE → 地图` 的换算只允许走 `game/types.h` 与 `ui/geom.h`，
   实机验证后改一处即可，不会散落全项目。

3. **类名分类集中在 `markers.cpp` 的一张表里。**
   EA 更新改了蓝图路径时只需改这张表，不用动逻辑代码。

4. **`render/draw.h` 是绘制原语的唯一出口。**
   上层只发「画圆 / 画线 / 画三角 / 写字」，不直接碰 `ImDrawList`。

> 历史注记：早期版本是**自带代理 DLL**（占 `bcrypt.dll` 槽 + MinHook + 自己的
> `dllmain.cpp`/`hooks.cpp`/`proxy.cpp`）。现在这些文件都不存在了 —— 加载、hook、
> 绘制入口全部改由 SN2Loader 提供，本模组只是一个插件。

### 配置（`sn2minimap.json`，不是 ini）

最初的设计稿是一份 ini，落地时改成了 JSON —— 模组已经有 JSON 解析器（`util/json.cpp`，
带 45 项断言），再加一个 ini 解析器等于多一份要维护的语法。键名直接对应 `ui/config.h`
的字段：

```jsonc
{
  "size": 320, "margin": 16, "anchorRight": true, "opacity": 0.85,
  "visible": true, "zoomMetres": 150,          // 读入时吸附到 80/150/250/400

  "showGrid": true, "showRangeRings": true, "showNorthMarker": true,
  "showCoordinates": true, "showDepth": true, "showHeading": true,

  "showBeacons": true, "showVehicles": true, "showBases": true,
  "markerDotMin": 2, "markerDotMax": 5, "markerLabelMetres": 60,
  "clampMarkersToRim": true,

  "readoutScale": 2, "readoutMinSize": 22, "readoutMaxSize": 46, "readoutGap": 6,

  "showTerrain": false, "terrainOpacity": 0.92, "terrainBandMetres": 5,

  "colBackground": "#100A08D0", "colBorder": "#B0A090FF", "colText": "#E0E0E0FF"
  // …其余颜色同此格式，#RRGGBB 或 #RRGGBBAA，**alpha 在最后**
}
```

三条约定：**保存即热重载**（500 ms 轮询写时间，改文件不用重启游戏）；
**未知键忽略并记日志**；**文件写坏时保留旧设置**，不重置成默认值。

> 键一旦发布就不能改名 —— 玩家的文件里已经有它。加键可以，删/改要留别名。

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

| 难点 | 风险 | 现状 / 对策 |
|---|---|---|
| 需要 C++ 工具链 | ~~高~~ **已消除** | MinGW-w64 UCRT（`winget install BrechtSanders.WinLibs.POSIX.UCRT`）+ CMake + Ninja；`sn2_add_plugin` 负责 `-static -static-libgcc -static-libstdc++` |
| 结构体成员偏移未知 | ~~中~~ **已绕开** | `LF_FIELDLIST` 解析器始终没跑通，但所有需要的调用都是**已知签名的公开符号**（`GetHeightAtLocation` 等），只需 RVA + 调用约定，不需要成员偏移 |
| 地形数据不存在 | ~~高~~ **已解决** | 见 §4.3：`ALandscapeProxy::GetHeightAtLocation` 在线采样。读高度图与射线网格两条路均已实测否掉 |
| 地形分族、远处无从验证 | 中 | 采样问所有族取最高面；>400 m 外圈留白是已知可接受行为（§4.3） |
| 深度色带出彩虹 | 低 | 通道差为负导致无符号回绕；`tools/test_palette.cpp` 用单测守住（截图看不出） |
| EA 更新改类名 / 蓝图路径 | 中 | 类名集中一张表；地址集中 `offsets.h` 且脚本生成 |
| 每帧扫全场景卡顿 | 中 | 标记层 500ms 轮询 + 距离剔除；地形按 tick 有界时间片增量采样 |
| 坐标轴映射猜错 | ~~中~~ **已解决** | 实机对过 `X -3370 Y 4339 Z -8` 与游戏 HUD 一致 |
| 多人游戏下其他玩家看不到 | 低 | 明确声明「客户端本地渲染，不改变任何同步状态」，天然安全 |
| 洞穴层被上层地形遮挡 | 中 | 深度切片不可行（引擎忽略查询高度，§4.3），改为头顶警示（§4.5）—— 已做 |
| DLL 劫持位冲突 | ~~低~~ **已消除** | 不再自己占 DLL 槽，挂 SN2Loader 的 `dwmapi.dll` |
| 游戏更新后 RVA 失效 | 中 | 每个 RVA 都附前导码校验（`verify_rva.py`）；失效时插件降级不崩 |

> 已消除的原风险：「UE4SS 不支持 experimental」—— 本方案不用 UE4SS。
> 已消除的原风险：「没有 Lua ImGui 绑定」—— 本方案直接调 C++ ImGui。
> 已消除的原风险：「exp 分支每次更新换特征码」—— 只用 PDB 里的公开符号，测试分支也带 PDB。

---

## 8. 里程碑

状态列按代码核对，不是按计划勾的。

| 阶段 | 内容 | 产出 | 工期 | 状态 |
|---|---|---|---|---|
| **S0 环境** | 工具链 + 能被游戏加载的 DLL | 证明注入可行 | 0.5 天 | ✅ 完成（现已改为 SN2Loader 插件，不再自带代理） |
| **S1 取数** | 游戏线程回调取数；`GetFirstLocalPlayerController → GetPlayerPawn → GetActorLocation`；坐标轴标定 | 日志里打出玩家坐标 + 深度，与游戏 HUD 对得上 | 1 天 | ✅ 完成（`X -3370 Y 4339 Z -8` 与 HUD 逐位一致） |
| **S2 绘制** | 取游戏的 ImGui 前景 DrawList 画一个圆 | 屏幕上出现一个圈 | 0.5 天 | ✅ 完成 |
| **S3 雷达 MVP** | 圆盘 + 玩家箭头 + 指北 + 坐标深度文字 | 可玩的小地图 | 2 天 | ✅ 完成（含 `M`/`N`、读数字号与居中、JSON 配置热重载） |
| **S4 标记层** | 信标 / 基地 / 载具扫描、距离剔除、图层开关 | 雷达完整 | 2 天 | ✅ 完成并实机验证（`59 shown, 59 in range`） |
| **S5 地形** | 深度色带 | v0.2 主体 | 3~5 天 | ✅ 完成（在线采样，§4.3）；洞穴层与迷雾另计 |
| **S6 大地图** | 全屏、平移缩放、点击标记、迷雾 | v0.2 完成 | 3~4 天 | 🟡 底图 + 平移缩放 + 点击标记已完成（烤图 + 调色板位图 + 合并预算 + `markers_<saveid>.json`）；迷雾未开始 |
| **S7 打磨** | 性能、兼容降级、README | v1.0 | 2 天 | ⬜ 未开始 |

实际工期：S0~S5 用了约 2 天（2 人在跑）。
**地形（S5）原估 3~5 天且被标为「最硬」是对的** —— 真正花时间的不在写代码，而在
排掉两条看似合理的路（读高度图、射线网格），见 §4.3 与 NOTES.md 的复盘。

### 实际进度（2026-12-11 21:25 核对）

代码量：`src/` 8,166 行（41 个文件），`tools/` 76 个 .py（另有 8 个 .cpp 测试）。已解析 RVA 38 个。

**能工作的**：DLL 注入、两个入口（加载器 world tick 分发读状态 / `ImGui::Render` 绘制）、
GEngine/GWorld/PlayerController/Pawn 解析、世界坐标与朝向读取、右上角圆盘绘制
（底/环/网格/玩家箭头/指北 N/半径标注）、圆盘下方居中放大的三轴读数、切关卡不崩、
标记层（信标/载具/基地，500ms 限频扫描 + 400m 剔除）、`M`/`N` 热键、
`sn2minimap.json` 配置 + 热重载、**地形深度色带**（在线采样，见 §4.3）、
**圆盘交互**（盘内点击/滚轮/拖动被钩子接管，含视角门控）、
**全屏大地图 `M`**（离线烤的调色板位图底图 + wiki 地点 + 拖拽平移 + 滚轮缩放 +
`C` 居中；`Shift+M` 才是显隐圆盘）。
插件化：作为 SN2Loader 的 `mods/sn2-minimap` 运行，与 sn2-lan 共存。

**明确没做的**（不是「待完善」，是「不存在」）：
- `opacity` 只作用于底盘，不影响边框/环/网格/图标
- 迷雾、洞穴层 —— 一行都没有
- 标记没有文字输入：本模组不建 ImGui 窗口，没地方打字，名字只能从 12 个预设里用 `R` 循环

**已知的、可接受的不完美**：250/400 m 档圆盘最外圈（>400 m）无地形色带。深水（>150 m）
原本在色带末端几乎全黑，实机被读成「这一块没渲染」；色带深端已提亮（320 m `0x14406B`、
700 m `0x0E2E52`），现在最深的一档也读得出是水不是洞。
不是采样没跑，是那里没有贴地 actor 能判决深族数值对错（§4.3），且深族在更远处本就不可验证。

**验证状态**：`ctest` 八个 target 全绿（`geom` 36 项断言、`json` 45 项、`configfile` 32 项、
`palette` 通道/色带回绕、`mapasset` 用 C++ 读回 python 烤的 `sn2map.bin`、
`basemap` 合成网格咬合并语义、`basemap_asset` 在**真实**栅格上验矩形数落进预算、
`usermarks` 存档 id 绑定与增删改落盘读回）；
`tools/mutate.py` 对 `json.cpp`/`geom.h` 做 10 个定向变异，
**10/10 被抓到**。地形、标记层、大地图均已在实机验证。

单独记两个数：`basemap_asset` 在 2560×1600 面板上最坏是 **1.33 m/px 的 11456 个矩形**
（预算 12000），而裸 8 px 在 1.00 m/px 需要 **25669** —— 所以块大小不能固定，
必须按预算重试放粗。矩形数**不是**尺度的单调函数，别用「放大就更便宜」来推。

---

## 9. 待确认问题

**已解决**（留档，说明当初为什么这么选）：

1. ~~编译器选 MinGW 还是 MSVC~~ → **MinGW-w64 UCRT**。理由：与 SN2Loader / SN2LAN
   的构建链一致，`mod.json` 里 `compiler/crt` 必须对上，否则加载器拒载。
2. ~~是否要跟 SN2LAN 共存~~ → **要，且已共存**。同一个加载器下两个插件同时加载并实机验证。
3. ~~地形烘焙优先级~~ → 地形先做且**已完成**（§4.3）。
4. ~~是否显示队友~~ → 未定，但方向已明：**只读**，不改任何同步状态。

**仍然悬着的：**

1. ~~**洞穴层怎么判**~~ → **定了：判不了，也不假装判**。`LineTraceSingleByChannel`
   在本 build 不可用；深度切片也不可行，因为 `GetHeightAtLocation` 忽略查询点的 Z
   （§4.3，`tools/probe_zslice.py` 实测）。改为只回答「头顶有没有地形」（§4.5）。
2. ~~**大地图的交互方式**~~ → **定了：不建窗口，继续画在 `GetForegroundDrawList` 上，
   命中测试手写**。理由：`ImGui::Begin` 会抢 IO、要处理 z-order 与焦点恢复，而这些
   都在游戏自己的 UI 之外；而鼠标本来就有一层「盘内吞掉」的钩子（`mouseHookSetConsumeDisc`），
   把面板换成「包含整个地图矩形的最小圆」就复用了同一套。已实机验证通过。
3. ~~**迷雾存档的粒度**（§4.4）~~ → 迷雾已舍去，这个问题随之作废。

---

## 10. 参考

- [SN2Loader — tc1911/subnautica2-loader](https://github.com/tc1911/subnautica2-loader) —— **现在的宿主**：占 `dwmapi.dll`，扫 `mods/*/mod.json` 加载插件并代装 hook
- [SN2LAN — tc1911/subnautica2-lan](https://github.com/tc1911/subnautica2-lan) —— 第一个插件，架构与早期的「代理 DLL + MinHook + 硬编码 RVA」同源，逆向思路可参照
- [Subnautica 2 Modding — 官方社区文档](https://subnautica2modding.github.io/)
- [Important notes（UE 5.6.1 / Zen Loader / 蓝图转 C++）](https://subnautica2modding.github.io/beginners-guide/important-notes/)
- [UE4SS Lua API](https://docs.ue4ss.com/dev/lua-api.html) —— 本方案不使用，仅作对照
- [retoc — IoStore 打包工具](https://github.com/trumank/retoc/) —— 本方案不含资源，不涉及
- [SN2 无地图、信标/信号机制](https://gamewith.net/subnautica-2/76023)
- [SN2 坐标三轴说明](https://gamewith.net/subnautica-2/75805)

---

## 附：版本与发行（2026-12-12 补发，对齐 §5 功能分层）

**发行 tag 对应 PLAN 的功能分层，不对应代码里曾经写过的数字。**

`mod.json` 里的 `version` 在 `e63ebcf`（2026-12-09 插件化）创建时写的是一次性的 `0.4.0`，
之后没再改过；仓库里**从来没有** `0.1` / `0.2` / `0.3` 这三个版本号。本表把它们补上。

| tag | 提交 | 日期 | 对应 §5 | 发行形态 |
|---|---|---|---|---|
| `v0.1.0` | `e63ebcf` | 2026-12-09 21:54 | MVP（v0.1） | 仅源码 |
| `v0.2.0` | `06694ed` | 2026-12-11 21:28 | v0.2 的地形 / 圆盘交互 / 全屏大地图三项 | 仅源码 |
| `v0.2.1` | `8ffbdc5` | 2026-12-11 22:20 | 同 `v0.2.0`（多一个 PLAN 收尾提交，无代码改动） | 源码 + zip 二进制 |
| `v0.3.0-beta.1` | `3e718c2` | 2026-12-13 14:24 | v0.3 的**方位角+距离读数**（v0.3 只完成 1/4） | 源码 + zip 二进制 |
| `v0.3.0` | `38e0f37` | 2026-12-13 16:27 | v0.3 全部四项（方位读数、路径回溯、队友显示、头顶警示）+ 界面中文化 | 源码 + zip 二进制 |
| `v0.3.1` | — | 2026-12-13 | 大地图最细档 2048→4096（1.6 m→0.8 m/texel），资产 1.13→3.08 MB；**并修掉随之暴露的顶点溢出撕裂**（压预算，见 NOTES「16 位索引这条线又炸了一次」） | 源码 + zip 二进制 |
| `v0.3.2` | — | 2026-12-14 | 大地图底图改纹理绘制（清晰度到 texel 级，整帧顶点 52k→11k）；**修掉大地图拖不动 / 拖动跳动 / 误插标记** | 源码 + zip 二进制 |
| `v0.3.3` | — | 2026-12-14 | **修掉纹理路径的红蓝互换**（底图颜色终于和 wiki 一致，对齐 MAE 32.80→10.00）；调色板 64→256、上传档 2048→4096（0.8 m/texel）、最细缩放 0.05→0.2 m/px；资产 3.08→4.81 MB | 源码 + zip 二进制 |
| `v0.3.4` | — | 2026-12-16 | 大地图标记点 5→8 px；地点名与标记列表字号 1.7×；`L` 坐标点管理列表（选中/删除/3 秒二次确认清空）；修掉字号放大后 CJK 顶点溢出整帧撕裂（HUD 预留 16000 顶点 + 逐条预算 + `textCjk` 硬守卫） | 源码 + zip 二进制 |
| `v0.4.0` | — | 2026-12-17 | v0.4 打磨前两项：**DPI 适配**（`uiScale` 配置，0=跟随窗口 DPI；圆盘/大地图/标签/列表/命中半径/拖拽阈值按 `resolveUiScale` 缩放）与 **性能面板**（`F3`，显示绘制耗时/帧间隔/顶点索引 cmd/剩余余量/当前缩放） | 源码 + zip 二进制 |
| `v0.4.1` | — | 2026-12-19 | 大地图 wiki 点位 Y 镜像（`mirroredWikiY`，仅点位绘制）；小地图独立倍率 `minimapScale`（默认 1.25 → 400 px，不跟随 DPI）；主界面/未进世界时隐藏小地图并释放点击区域 | 源码 + zip 二进制 |

### 重编号记录（2026-12-13）

早期发过三个 tag，全部是照 `mod.json` 里的数字直接起名，**没有对照 §5 的完成度**：

| 旧 tag | 旧名 | 真实内容 | 新 tag |
|---|---|---|---|
| `v0.4.0` | `v0.4.0 — 内容等同 v0.2.0` | 只到 §5 的 v0.2，多一个 PLAN 提交 | `v0.2.1` |
| `v0.5.0` | `v0.5.0 - bearing readout` | v0.3 的 1/4（方位读数） | `v0.3.0-beta.1` |
| `v0.6.0` | `v0.6.0 - trail, teammates, Chinese UI` | v0.3 全部 + 中文化 | `v0.3.0` |

旧 tag 与旧 release 已删除（`v0.4.0` 曾有 2 次下载、`v0.5.0` 有 3 次下载，附件已迁移到新 tag）。
现在版本号与 §5 功能分层**一一对应**：`v0.1` = MVP，`v0.2` = 地图本体，`v0.3` = 导航增强，`v0.4` = 打磨。

三个历史的 tag 指向的提交没变，只是名字改了；旧 tag 名在 git 历史里查不到，因为 tag 本身被删了。

### 更早的提交：`tbs.dll` 代理模式（已废弃，不打 tag、不发版）

`3b0e756`（2026-12-08 首提交）~ `543bac4`（2026-12-09 标记层）这段是**自带代理 DLL** 的形态：

- 产物名是 `tbs.dll`（`CMakeLists.txt` 的 `OUTPUT_NAME=tbs`），要放到游戏根目录
- 自带完整的 `third_party/minhook/`（`buffer.c` / `hook.c` / `trampoline.c` / `hde32.c` / `hde64.c` 等 23 个文件），
  `CMakeLists.txt` 里有 `add_library(minhook)` 与 `smoke_test`
- 源码里有 `src/proxy.cpp`、`src/dllmain.cpp`、`src/hooks.cpp`

**为什么废弃**（`e63ebcf` 起 minhook 与 proxy/dllmain 全删、`OUTPUT_NAME` 改成 `sn2-minimap`）：

1. 与 SN2Loader 的 `dwmapi.dll` 劫持位直接冲突，两个模组无法共存
2. 一个进程里装两套 MinHook 客户端时，后装的会把先装的 detour 变成孤儿
3. 游戏更新后 RVA 全变，要自己维护特征码扫描

插件模式把这三件事都交给加载器：加载器负责注入、持有唯一的 `UWorld::Tick` detour 并分发给所有插件、
持有 `ImGui::Render` detour。本模组不再装任何钩子。**这段历史代码留在 git 里可查，但不提供任何发行物。**

---

## 附：下次开工从哪接

2026-12-12 收尾时的状态：`ctest` **10/10** 绿，`tools/test_marks.py`、
`tools/test_orientation.py`、`tools/verify_basemap.py`、`tools/verify_rows.py` 实机 PASS，
头顶警示已实机验证，地形填充重启已实机验证。

**v0.2 已完成**：大地图点击插标记（落盘 `markers_<saveid>.json`、`R` 改名、`F` 换色、
`Delete` 删除、`Esc` 取消选中）；大地图标记点放大到 8 px（`kUserMarkDotPx`，原 5 px）；
`L` 键开关坐标点管理列表（列出全部标记、行内选中/删除、3 秒二次确认清空全部）；
大地图南北颠倒已修（`ui/mapprojection.h`）；
底图红蓝对调已修（`MapAsset::paletteColour`，实机 `tools/verify_basemap.py` 精确命中 98.61%）；
圆盘深水色带已提亮。

**刚修的一个 bug（不属于任何版本，是 v0.2 遗留）**：地形填充走满 128 环之后永不重启，
玩家游开后圆盘留在原地变成一片底盘背景色，看起来像「只加载了附近一块」。修法见 §4.3，
单测 `tools/test_terrainfill.cpp`。同一个现象在大地图上是另一回事（底图只覆盖 3277 m 见方，
视野最宽 7392 m），不是 bug。

**v0.3 已做的那一项**：头顶警示（§4.5）。原计划是「洞穴层 Z 切片」，但探针证明
`GetHeightAtLocation` 忽略查询点的 Z（§4.3），引擎根本答不出「脚下某深度是什么」，
所以这条路不是工作量问题而是数据不存在。退而求其次，只标注「这一块上面有地形」：
`src/render/ceiling.h` 判定 + 琥珀叠色，默认开、阈值 5 m、叠色强度 0.75。

实机判据是数琥珀像素，不是看截图（这条判据被同一类错误逼出来的，见 NOTES.md）：
同一位置（X -3381 Y 4338 Z -19.7）下，0.55 时 18.30%、0.75 时 18.34%，覆盖面积一致、
只有颜色变；换成 tint 1.0 时主色从 (196,167,79) 变成 (237,164,46)，说明参数确实在起作用。

注意 18.3% 是**这个位置**的数，不是全局的：同一张盘在浅水开阔处只有 0.19%
（头顶没东西），所以任何「打开就是 N%」的说法都是错的，必须连同坐标一起记。

**v0.3 已全部完成**（2026-12-13）：路径回溯 `src/ui/trail.h` / `trail.cpp`（5 分钟窗口、
超过 500 m 按传送清空）、多人队友显示 `src/game/markers.h`（按类名识别其他玩家角色、
默认关闭、本地 pawn 按指针身份排除）、界面中文化（`src/render/cjkfont.h` GDI 运行时
栅格化 + `Painter::textCjk`，纯 ASCII 自动回落原生字体，方位缩写保留英文）。

剩下的：

0. **四个 bug 的进度** —— 见 NOTES.md 末尾「2026-12-17 收尾：四个 bug 的进度」：
   大地图上下镜像（有实机证据，待改底图行序 + 同步点击命中）、焦油平原缺块（待确认源图/掩膜，
   可能需按 `cal-hd.json` 抓 HD 瓦片重烤 `assets/sn2map.bin`）、不显示队友（`showTeammates`
   默认 false，改 true 即可）、联机他人小地图黑盘（无根因，需他人视角日志）。只调查未改代码。
1. **v0.4 打磨** —— DPI 适配与性能面板已完成（2026-12-17，`v0.4.0`）；剩余：图标风格统一、色盲友好配色、游戏版本检测降级。
2. **大地图拖动问题** —— ✅ 已修（2026-12-14）。根因不是拖动算法，是钩子在吞
   `WM_MOUSEMOVE`：吞掉之后系统光标冻结在按下点，`MSLLHOOKSTRUCT::pt` 只带
   「冻结点 + 单帧相对位移」，于是慢拖不动、快拖跳动、松手判成点击。修法是**不吞移动**，
   只吞按下/抬起/滚轮，视角靠既有的 `SetIgnoreLookInput` 门控。见 NOTES。
3. **B 方案：把底图改成纹理绘制** —— ✅ 已落地（2026-12-14）。`ImDrawList::AddImage`
   + `UTexture2D::CreateTransient` + `FImGuiModule::RegisterTexture`，4096×4096 BGRA
   （0.8 m/texel，v0.3.3 从 2048 提上来），一次 draw call 画完整张底图。整帧顶点 52130 → 11566。
   三个坑（都写进 NOTES 了）：`FName` 在两个 API 里传值方式相反；`ImTextureID` 是
   纹理表下标（步长 0xD0）不是 `UTexture*`；造出来的 `UTexture` 必须
   `SetInternalFlags(RootSet)` 钉住，否则 GC 三分钟后回收 → 先白屏再崩溃。

**方位角+距离读数已做**（2026-12-13）：大地图左上角一行 `<名字>   <整度> <16 方位>   <米>`，
有选中标记就报选中的那个，没有就报扫描到的最近信标/载具/基地。算术在 `src/ui/bearing.h`
（`nearestMarkerReadout` / `pointReadout`）与 `src/ui/geom.h` 的 `bearingDegrees`。
两条容易被写错的地方，单测都钉住了：距离是**水平距离**且**按玩家当前位置重算**（不是读
`Marker::distanceMetres`，那是扫描时刻的数）；`atan2(+0, -0)` 等于 pi，所以站在标记上
不特判就会报「正南」。开关是 `sn2minimap.json` 的 `bigMapShowBearing`，默认开。
实机判据：站在 1099 m 外时报 `mark 072 ENE 1099 m`。

**别忘的两条环境事实**：`python` 不在 PATH，要用
`C:/Users/HP/.dsh/dsh-runtimes/dsh-primary-runtime/dependencies/python/python.exe`；
实机验证必须先确认游戏在前台，否则镜头转不动的读数是 0.00，看起来像 PASS。

---

## 附：实测数据

| 项 | 值 |
|---|---|
| 游戏安装路径 | 由 `tools/gamepaths.py` 解析（`SN2_GAME_DIR` / `SN2_DIR` / Steam 库自动探测） |
| 构建 | `CL-142521`（`config=Test`，branch `//Project/SN2-Release-0.2-dev-UE`） |
| 分支 | experimental（`appmanifest_1962700.acf` 中 `BetaKey = experimental`） |
| 安装体积 | 19.57 GB / 369 文件 |
| 主 exe | `Subnautica2\Binaries\Win64\Subnautica2-Win64-Test.exe`（240 MB） |
| 符号文件 | `Subnautica2-Win64-Test.pdb`（2.15 GB，1,337,658 公共符号） |
| 加载器 | SN2Loader 0.1.0（`dwmapi.dll`），commit `60ad3d0e` |
| 已装插件 | `sn2-minimap`（本模组）、`sn2-lan` v0.1.0 |
| 编译器 | MinGW-w64 UCRT（`winget install BrechtSanders.WinLibs.POSIX.UCRT`）+ CMake ≥ 3.20 + Ninja |
| Python | 3.12（仅 `tools/` 下的分析脚本需要，纯 stdlib） |

**实测环境的一处陷阱**：截图工具默认不是 DPI-aware，`GetWindowRect` 会报 1707x1067，
而实际客户区是 2560x1600。右/下锚定的 UI 会因此完全拍不到，看起来像「没画出来」。
`tools/capture_window.py` 已加 `SetProcessDpiAwareness(2)`；判据是截出的图尺寸等于
`GetSystemMetrics` 的值。
