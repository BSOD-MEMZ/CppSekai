# 「透明（Aero 玻璃）」选曲背景

> 从 `AGENTS.md` 拆出（2026-11-19），**内容一字未改**，只补了这一行头。
> 索引与入口：[`AGENTS.md`](../AGENTS.md) → 「设计笔记」。

## 「透明（Aero 玻璃）」选曲背景 2026-09-19

`设置 → 系统 → 选曲背景` 的第三项 `bgStyle = 2`：**完全不填充背景**，窗口自己的像素保持透明，
于是透出桌面 —— Win7 Aero 下就是原生毛玻璃，其它系统是纯透明。选曲界面那层漂浮的三角形/圆形
（`BgShape`）保留，这是这个选项的重点（"关掉填充但留住装饰"）。

不填 = 四件事一起做，少一件都还是黑的：

1. `Renderer::setTransparentBackground(true)`（`main.cpp` 启动时设一次，设置里切换时再设）：
   `renderFrame()` 清屏 alpha 设 0、`drawStaticScene()` 跳过 `background_overlay.png` 那块
   背景板（**舞台/判定区照旧**，不然音符会飘在桌面上）、`presentFrame()` 的黑边也变透明。
2. **选曲界面自己的 ImGui 窗口**也要透明：`ImGuiCol_WindowBg` 默认是 0x06/0.94，铺满全屏，
   是最后一块不透明的东西 —— `setSelectTransparentBackground(true)` 时 push 成全透明，
   卡片/按钮/列表行各自保留底色。梯度与壁纸（`drawFill`）同理跳过。
3. **窗口**：`SDL_GL_ALPHA_SIZE 8`（默认 framebuffer 得带 alpha）+ DWM
   `DwmExtendFrameIntoClientArea(hwnd, {-1,-1,-1,-1})`。这两件本来只有图片启动画面
   （`splashStyle == 0`）需要，现在 `splashStyle == 0 || glassBackground` 都要，
   `main.cpp` 里抽成了 `applyWindowTransparency(window, bool)`（关掉时传 false = 零 margin，
   把不透明的客户区还回来）。
4. **别让窗口铺满显示器**：Windows 会把覆盖整个显示器的窗口提升成 "fullscreen optimized"
   展示、绕过 DWM 合成，透明背景直接变不透明。所以 `windowMode == 2` 时窗口缩 16px
   （原来只有图片启动画面这么做）。**全屏下玻璃失效是系统的锅**，设置里那句灰字就是解释这个。

`bgStyle` 的取值范围随之变成 0..2（`SongSelect.cpp` 的 clamp 要跟着改），
`profiles/*.json` 里存的就是这个数。

**顺带修的一个老 bug**：选曲态那句 `renderer.renderFrame(nullptr, 0, 0.85f)` 没给
`playfieldVisibility`，用的是默认值 1 —— 于是**选曲界面底下一直在画整个舞台/判定区**。
以前看不出来（选曲界面自己不透明的背景盖住了），玻璃模式一开就露馅，看着像"歌单后面摆了个
舞台"。现在传 0（只留背景板），选曲界面玻璃模式下 alpha==0 的像素从 23.8% 涨到 43.1%。
**注意 `--screenshot` 的噪声基线极小（同版本两次运行只差 6 个像素）**，所以"改前改后截图
逐像素比"能当回归用：这次普通模式下有 4903 个像素变化（0.5%），就是那层舞台从半透明 UI
底下消失造成的。

## 2026-12-04：玻璃变成纯黑的两个真因 + 选曲页补 bg_common 底纹

用户报「原本好好的 Aero 玻璃现在显示是纯黑的，不知道改了什么」。查下来是**两个**独立
bug，各修一个：

1. **逐帧补 α 的 `glClear` 还在按启动时的 bgStyle 判断**（`main.cpp` 帧末）：
   `if (!glassBackground)` 里的 `glassBackground` 是启动时那个 `const bool`。设置里一从
   「壁纸」切到「Aero 玻璃」，玻璃模式当场什么都不画（α=0），而这里**仍按旧值把整帧 α
   强制成 1** —— 于是窗口是一整块不透明的黑，只要不重启就一直黑。改成读**当前的**
   `userSettings.bgStyle != 2`。
2. **DWM 合成关着的时候，玻璃在物理上画不出来**：`aeroGlassAvailable()` 只回答"这个系统
   有没有毛玻璃这个效果"（Vista/7），不回答"它现在跑不跑"。Win7 切到「Windows 7 基础 /
   经典」主题、组策略关掉 Aero、或者某些虚拟机里，DWM 是关的 —— 边距设成 -1 的窗口交给
   GDI 画，**alpha 被忽略**，GL 里清成透明的地方就是纯黑。新增 `aeroCompositionOn()`
   （`DwmIsCompositionEnabled`）：启动时玻璃不可用就**回退壁纸并写日志**
   （`[bg] Aero glass is not available on this system, using the wallpaper`），设置里
   选「Aero 玻璃」也会当场退回「桌面壁纸」并写一条 `[bg] Aero glass refused: ...`。
   同一台机器现在还会多两行日志：`[window] dwm composition on|off`，以及开了玻璃但
   `framebuffer alpha=0` 时的 `... it will render black`（开发机 Intel Iris Xe 就是
   alpha=0，见 GPU-GLITCH.md，所以**在开发机上是验不了玻璃的**）。

再补一个同类的边界：**窗口只要铺满整块显示器，Windows 就把它提升成 "fullscreen optimized"
播放并绕过 DWM 合成**（原来只处理了 `windowMode == 2`）。现在窗口模式 + 玻璃 + 铺满桌面
时自动缩 16px 并打一行日志。

### 选曲页的 bg_common 底纹（用户 2026-12-04 要求）

> 「选曲界面的玻璃上面要覆盖一层 bg_common 底纹，演出时和之前一样纯玻璃就行。」

玻璃模式下以前**什么都不画**（只剩漂浮图形），现在 `drawSelectBackground()` 的玻璃分支
**只画 bg_common**：不画壁纸、不压暗、不铺渐变 —— 那层图案自带 alpha（实测 102~184），
所以桌面照样透得出来，不会把 Aero 玻璃盖死。演奏界面不走这个函数（`Renderer` 直接出帧），
仍然是纯玻璃。样张 [`docs/select-glass-bgcommon.png`](../docs/select-glass-bgcommon.png)
（开发机 alpha=0，图案底下那层"桌面"在截图里只能是黑的）。

顺带把选曲页里**那份重复的背景实现删了**：它和 `drawSelectBackground()` 逐行相同，
只有最终确认页在用那个函数，两处迟早漂移（`cover-fit` 的图案换算原本各写一遍，共四份）。
现在两页共用一份，壁纸模式改前改后截图**逐像素一致**（只差频谱条那 168 个动画像素）。

### `CPSEKAI_FORCE_GLASS=1`

Windows 10/11 上 `aeroGlassAvailable()` 永远是 false，玻璃这条路径没法验。这个 env 让它
假装有 Aero，于是**我们画的东西**（窗口透明、选曲页的 bg_common 底纹、设置里那一项）
可以在无头截图里看，配合 `--screenshot` 即可 —— 真的毛玻璃效果仍然只有 Win7 有。

