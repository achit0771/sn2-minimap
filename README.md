# SN2 Minimap

Subnautica 2 的小地图模组。当前版本是一个可运行的骨架：屏幕左上角画一个圆盘，显示朝向、方位和坐标。

支持 **experimental 分支 CL-142521**（2026-12-08 构建；`version.json` 里
`build_server_label` 是 `335_TEST_RELEASE02DEV_CL-142521_B-138`，`config = Test`）。
`src/offsets.h` 里的 RVA 是按这一版重新生成的，换构建要重跑 `tools/gen_offsets.py`。

挂钩前的校验只比对入口的**操作码前缀**，不比 `lea r13,[rip+disp32]` 的位移 ——
那个位移随镜像布局变化（141370 → 142521 就从 `0x07BF0D83` 变成 `0x07BF4D43`），
按全宽比会误判成「不支持的构建」而拒绝加载。

## 它现在做什么

- 左上角一个半透明圆盘，带边框、网格、两道距离环
- 中心三角箭头 = 玩家位置与朝向（玩家永远在中心，永远朝上）
- 圆盘边缘的 `N` 标记 = 正北方向，随玩家转向绕圈
- 圆盘下方三行居中读数：`DEPTH` 深度（米）、`HDG` 罗盘方位（度数 + 16 方位名，如 `HDG 061 ENE`）、`X / Y / Z` 坐标（米），字号是游戏字体的两倍并加粗

圆盘放在左上角，是因为游戏自己的 HUD 全挤在下面和右边（快捷栏在底部中央，状态在右下，任务在右上），左上角是唯一一块空着的角落。读数因此可以放在圆盘下方居中，不会撞上任何东西。

字号是**相对**游戏字体算的（`Config::readoutScale = 2.0`，再钳在 `readoutMinSize` 22 px 与 `readoutMaxSize` 46 px 之间），不是写死的像素值 —— 玩家改 UI 缩放时读数会跟着一起变，但不会在 4K 下大到盖住圆盘、也不会在 1080p 下小到看不清。加粗也不是真的粗体：游戏只加载了一个字重，没有粗体字面可以切，所以把字形错开半个像素画三遍来压粗笔画。

地图平面是世界的 **XY** 平面。UE 的 Z 是竖直轴，实机日志也印证了这点：下潜时 Z 从 2.4 掉到 -13.8，而朝向向量的 Z 分量始终是 0.00。早先版本把 Z 当成水平轴，结果玩家一改变深度圆盘上的东西就乱跳。

还没有：地形、地标、信标、迷雾、大地图。这些是后续里程碑，见 [PLAN.md](PLAN.md)。

## 它怎么工作

不用 UE4SS，也不用 Lua。就是三个步骤：

1. **DLL 代理**。游戏从 `tbs.dll` 导入一个函数（`Tbsi_GetDeviceInfo`）。把一个同名 DLL 放在游戏 exe 旁边，Windows 会先加载它。我们的 `DllMain` 因此获得执行权。
2. **MinHook 挂钩**。挂两个函数：`UGameViewportClient::Tick`（游戏线程，读玩家状态）和 `ImGui::Render`（渲染前画完再往下走）。
3. **用游戏自己的 ImGui 画**。游戏界面本来就是 ImGui，`GetForegroundDrawList()` 直接给我们一块画布。

两个 hook 点是刻意选的：SN2LAN 占着 `UWorld::Tick` 和 `ImGui::NewFrame`，而 MinHook 不支持链式挂钩 —— 后装的会覆盖先装的，先装的 detour 变成孤儿静默失效。所以我们避开这两个点，并且装之前先检查入口首字节是不是 `E9`，是就拒绝安装。

所有函数地址都从**游戏随包发布的 PDB** 里查出来，写进 `src/offsets.h`。不扫内存特征码。

### 世界指针每帧重读

`GWorld` 是个全局变量，每次切关卡都会被换成新世界 —— 退回大厅、读档、开新游戏都算。早先版本只在它是 null 时才重读，于是切关卡后仍拿着已经销毁的旧世界指针，调 `GetPlayerPawn` 时在引擎深处崩掉（`tbs.dll -> UGameplayStatics::GetPlayerPawn -> UEngine::GetWorldFromContextObject`，access violation）。现在每帧直接读一次这个全局，指针一变就把控制器和 pawn 一起清掉重找。读一个全局变量是一次解引用，没有理由缓存它。

引擎自己的 `GIsRequestingExit` 也一并检查：一旦它为真，整个世界图都在拆除中，直接停止采样。

## 安装

```
<游戏安装根>\Subnautica2\Binaries\Win64\
    Subnautica2-Win64-Test.exe
    tbs.dll            <- 放这里
```

把 `build/tbs.dll` 复制进上面那个目录就行。启动游戏，**左上角**应该出现圆盘。

如果游戏还开着（哪怕只剩一个无窗口的残留进程），`tbs.dll` 会被占用、复制失败。先把旧文件改名再拷进去，别让 `copy` 报错后还以为部署成功了：

```
mv tbs.dll tbs.dll.old && cp build/tbs.dll tbs.dll
```

卸载：删掉 `tbs.dll`。

日志在同一个目录下的 `sn2minimap.log`，每次启动重写。出问题先看它。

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

产物是 `build/tbs.dll`（约 274 KB，静态链接，不依赖 libstdc++）。

装好后跑一次冒烟测试，确认 DLL 能加载、导出能转发：

```
build\smoke_test.exe build\tbs.dll
```

它会在非游戏宿主里加载 DLL，验证 `Tbsi_GetDeviceInfo` 正确转发到 `System32\tbs.dll`，然后打印 `PASS`。

## 游戏更新后怎么办

重新生成地址表：

```
python tools/gen_offsets.py
```

它读游戏自带的 PDB，2 秒扫完 134 万个公共符号，重写 `src/offsets.h`。如果某个符号找不到了，脚本以非零码退出并列出缺哪个，不会生成半张表。

脚本通过 `tools/gamepaths.py` 定位 PDB，规则同上（`SN2_GAME_DIR` / `SN2_DIR` / Steam 自动探测）。

然后重新编译、重新部署。

运行时还有一道防线：`hooksInstall()` 会先比对两个 hook 点入口的**操作码前缀**。对不上就直接拒绝挂钩并写日志 —— 因为 MinHook 挂错地址不会报错，只会把引擎冻住。

只比操作码，不比紧随其后的常量。`ImGui::Render`（实际是 `lea r13,[rip+disp32]` 那条）原先比了 13 字节，末尾 4 字节是位移；142521 只是重新排了一次镜像布局，位移从 `0x07BF0D83` 变成 `0x07BF4D43`，指令一条没变，却被判成「不支持的构建」。现在 `kRenderPrologue` 只保留 9 字节操作码，`Tick` 那 13 字节本来就不含位移，保持原样。

拒绝时日志写的是 `offsets.h is stale - re-run tools/gen_offsets.py`，直接指向该做的动作。

## 代码结构

```
src/
  dllmain.cpp        进程附加、启动序列、宿主校验
  proxy.cpp          tbs.dll 导出转发
  hooks.cpp          MinHook 安装、前导码校验、两个 detour
  offsets.h          自动生成，别手改
  game/
    types.h          FVector / 数学
    game.h/.cpp      从引擎读玩家状态
  render/
    imgui_abi.h      ImGui 的 ABI 切片（只声明用到的部分）
    draw.h/.cpp      唯一接触 ImGui 的层
  ui/
    config.h         尺寸、颜色、开关
    minimap.h/.cpp   圆盘绘制
  util/
    log.h/.cpp       文件日志
tools/
  gamepaths.py       定位游戏安装（环境变量 + Steam 库探测）
  gen_offsets.py     PDB -> offsets.h
  pdb_symbols.py     纯 stdlib 的 PDB 读取器
  pdb_find.py        按修饰名查符号
  pdb_multi.py       一次扫描批量搜多个片段
  rva_sym.py         反查地址属于哪个符号
  watch_process.py   盯进程与日志，崩溃时定位到最后一行
  push_via_api.py    走 GitHub API 推提交（github.com:443 连不上时的替代）
  dump_prologue.py   导出 hook 点前导码
  measure_north.py   量截图里的圆盘圆心与 N 标记方位（精确配色 + 连通域 + 圆拟合）
  calibrate_north_auto.py  从日志里截取一段直线行走，复核北向 = -Y
  table_error.py     各罗盘朝向下 N 应有的读数（旧变换 vs 新变换）
  test_geom.cpp      圆盘变换的单测，挂在 ctest 的 geom 上
  smoke_test.cpp     离线加载测试
```

### 推不上去的时候

这台机器上 `git push` 会失败：`github.com:443` 连接被重置或 21 秒超时，而 `api.github.com` 和 `codeload.github.com` 正常。用 `tools/push_via_api.py` 走 Git Data API 代替：

```
python tools/push_via_api.py achit0771/sn2-minimap <commit>
```

它把同一个提交在服务端重建 —— 同一个 base tree、同一批 blob、同样的作者/提交者与时间戳。Git 的对象哈希是确定性的，所以只要每个字段都还原正确，服务端算出的 SHA 就等于本地那个，两条历史自然对齐，不需要 merge。脚本会核对 SHA，对不上就拒绝移动 ref。

## 已知限制

- **北向已实测确认是 `-Y`**（不再是推测）。方法是朝游戏罗盘 `0°` 直线游 104.6 m，位移落在 `-Y` 上，偏差 0.3°；再朝罗盘 `90°` 游一次，位移落在 `+X` 上。`tools/calibrate_north_auto.py` 可复跑这条验证。
  像素侧另有两帧独立复核：罗盘 `38.9°` 时 N 量出 `321.0°`（旧代码会给出 `309.0°`，差 12°）；罗盘 `0.3°` 时量出 `359.7°`（旧代码会给出 `270.3°`，差 89°）。`measure_north.py <截图> <罗盘度>` 可直接复现。
- **`AActor::GetActorLocation` 可能返回全零**。它在 actor 没有根组件时会走一条早退分支，直接返回常量 `(0,0,0)`（`GetActorForwardVector` 同样返回 `(1,0,0)`）。代码检测到全零就改调 `APawn::GetPawnViewLocation` 取视点位置，并写一行警告带上根组件指针，方便判断是不是 pawn 本身不对。
- **只支持这一个构建**。别的版本会在前导码校验处拒绝启动，不会崩。
- **和 SN2LAN 不冲突**。它占 `dwmapi.dll`，我们用 `tbs.dll`，互不干扰；hook 点也已避开。

## 许可

MIT，见 [LICENSE](LICENSE)。内嵌的 MinHook 在 `third_party/minhook`，BSD 2-Clause，见其 `LICENSE.txt`。
