# YuanAgent 应用图标 · Orbital Spark（星轨）

![Orbital Spark 设计预览](yuanagent-icon-preview.png)

## 设计概念

从 YuanAgent 界面里已有的「星芒」品牌标记出发，把它升级成一枚可以在桌面、任务栏和窗口标题栏上独立成立的图标。

- **深靛紫圆角底板**：从左上方的极光紫（`#2B236E`）过渡到右下方的近黑宇宙色（`#070716`），四角透出一点点星云青蓝。圆角半径约 22.5%，在 16 px 下仍有清楚的圆角方形轮廓。
- **冰蓝四芒星**：沿用应用内星芒的四点内凹轮廓，用一条从星芒白（`#FFFFFF`）经冰蓝（`#BCEBFF`）到紫蓝（`#876BF5`）的渐变重新绘制；中心有白热高光，背后有一层柔和蓝紫辉光。它是整个图标在最小尺寸下仍然可读的主角。
- **倾斜轨道与行动粒子**：一条与星芒同色系的轨道以 -24° 环绕，从星芒背后穿过，上亮下暗、向底部淡出。轨道右上角的一颗冰青云白粒子就是「行动」的视觉化——YuanAgent 不只思考，也动手完成任务。
- **内描边**：沿底板边缘的一圈细冰蓝高光，让深色图标在深色任务栏和浅色桌面上都能与背景分开。

预览图的色彩条列出了主色：深靛紫 `#171437`、极光蓝 `#6D78FF`、冰蓝 `#BCEBFF`、星芒白 `#F0FAFF`、粒子青 `#79DEFF`。

## 交付文件

| 文件 | 用途 |
| --- | --- |
| `yuanagent-icon.svg` | 可编辑矢量母版，`viewBox="0 0 1024 1024"`，1024 px 画布，所有渐变、滤镜均为内联定义，无外部依赖。 |
| `yuanagent-icon-1024.png` | 由矢量母版渲染的 1024 × 1024 透明背景 RGBA 母版 PNG。 |
| `yuanagent-icon.ico` | Windows 多尺寸图标容器：16、20、24、32、40、48、64、128、256 px，全部为 32 位 BMP 帧，兼容 Windows 7 及以后版本。 |
| `png/yuanagent-icon-{16,20,24,32,40,48,64,128,256,512}.png` | 各尺寸透明 PNG，已按母版用 Lanczos 重采样。窗口/托盘可用 16–32，任务栏与桌面快捷方式可用 48/256。 |
| `yuanagent-icon-preview.png` | 1600 × 1000 设计说明板：主图、多尺寸阵列、深浅背景对照、色板。 |
| `build_assets.py` | 可复现导出脚本：读取 1024 px 母版 PNG，生成 `png/`、ICO 与预览板。 |

## 重新生成

```powershell
# 需要 Pillow、numpy 以及 Windows 字体（Segoe UI / 微软雅黑 / Consolas）
python build_assets.py
```

若要修改造型，请先编辑 `yuanagent-icon.svg`，以 1024 × 1024 透明背景重新渲染并覆盖 `yuanagent-icon-1024.png`，再运行上面的脚本。渲染时请保留透明背景，不要把图纸画进 SVG，否则 Windows 图标的圆角外会变成白色方块。

## 使用与集成

- **桌面快捷方式 / 窗口图标**：直接使用 `yuanagent-icon.ico` 即可；16、20、24、32、40、48 供不同 DPI 下的标题栏和任务栏取用，256 供大图标视图使用。
- **关于页、安装器、宣传图**：优先使用 SVG 或 512/256 PNG。
- **已嵌入应用**：根目录的 `yuanagent.rc` 把 `yuanagent-icon.ico` 注册为图标资源 `IDI_YUANAGENT_APP`（ID 101），`build_win7.bat` 会先用 `windres` 生成 `yuanagent-res.o` 再与程序链接，产物仍是同名的 `YuanAgent.exe`。`agent_ui.inc` 的实际窗口入口用 `WNDCLASSEXW` 的 `hIcon` / `hIconSm` 加载内嵌图标（`yuanagent.cpp` 里被 `#if 0` 停用的旧入口也已同步），因此即使加载失败也会回退到系统默认图标，不会出现空图标。实测重新编译后，Shell 的 `ExtractAssociatedIcon` 能取出 Orbital Spark，运行中窗口的类大小图标中心色也与 48 px / 24 px 导出一致。
