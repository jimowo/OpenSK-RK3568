# OpenSK-BananaOS 真机试验版

本项目基于 [OpenSK-Vita v1.3.0](https://github.com/j-w-i/OpenSK-Vita/tree/ef6051cd83ec1f78761ded45eabd8513159eb34a) 的 MIT 引擎，保留上游许可证和原 Vita 构建目标。BananaOS 版是独立的 Linux AArch64 程序，使用 Vulkan 1.1、DRM/KMS、SDL2，直接读取 OpenSK 转换的数据。无需安装 Wine、DXVK、Vita 模拟器或 TESV 可执行文件。

真机范围为 Anbernic RG DS，Mali-G52，两个 640×480 DSI 面板，BananaOS 已有与当前内核匹配的 Vulkan 运行时。未测试其他型号和系统镜像。请仅使用自己合法持有的 PC 版 Skyrim 2011 或传奇版英文数据。所有游戏相关输入、转换文件、存档及截图均限本人本地使用。不要上传或打包分发。

当前分支默认使用[第八阶段近景静态遮挡](PHASE8.md)，沿用[第七阶段当前帧云层遮挡与上屏统计](PHASE7.md)，保留[第六阶段角色 LOD 范围修复](PHASE6.md)，沿用[第五阶段混合材质优化与 GPU 归因工具](PHASE5.md)，保留[第四阶段记录](PHASE4.md)。见 [RK3568 实测、画质取舍与可选纹理缓存](RK3568.md)。下方早期性能记录及 `parallel` 标记保留作基线。

## 简体中文

zh-hans 分支沿用上游 Chinese 资源转换和 letters.osk。设备端 data/zh-Hans 标记启用中文副屏、主菜单确认框、存档标签和取名提示。语音保留英文，首次启动默认开启通用及对话字幕，已有设置优先。键盘可输入英文、数字和部分标点。未安装中文资源时沿用英文。

本机翻译以玩家自己的传奇版英文数据为底本，用 [UESP Chinese Translator](https://github.com/seki0703/UESP-Chinese-Translator/tree/bf24686e5691915799839ab66acb8b3f421f4260) 整理的 BWiki / ANK 术语表匹配专名，用 Argos 英译中 1.9 离线模型补译，并人工校订菜单、开场对白和部分任务。术语来源和许可见该项目 NOTICE.md。机器翻译会有误译、残留英文和前后称谓不一致，未做全文校对。英文资源和翻译工作文件分别留在 local/data 和 local/zh-input，原始安装不改动。中文资源、字体图集、模型、术语表、日志、存档和截图不要提交或分发。

本次 RGDS 部署在 opensk-banana/data，保留 data-en 英文目录。需要切回英文时先退出游戏，确认启动锁及 GPU 锁不存在，将 data 改名至未占用的备份目录，再将 data-en 改名为 data，运行 sh launch.sh --check 验证。不要混用两版的资源清单、字库或菜单文件，勿覆盖 saves。

### 用本地 ANK 补丁更新简中资源

`banana/ank.py` 只读入传奇版 Skyrim 和 Update 的英文表、已有简中回退表及自行解压的 ANK v1.9.4 文本。按英文表的 ID 和已有界面键合并，优先使用含汉字且常用占位符匹配的 ANK 译文。缺失或不匹配时沿用旧译。保留原界面的附加字库键。相同 ID 不能保证跨版本语义完全一致，仍需游戏内抽查。

以下 PowerShell 示例在仓库根目录运行。使用 Python 3.9+，先准备自己的游戏 Data 目录、含 Strings 和 Interface 的回退目录以及转换工具。将补丁的 Data 目录解压到 local/ank194/Data。输出目录必须尚不存在。示例复制 BSA 和 ESM，需要预留足够空间。

```powershell
$game = Read-Host '传奇版 Data 路径'
$bin = Read-Host 'OpenSK 转换器 bin 路径'
$inputDir = 'local/ank-input'
python banana/ank.py merge --game $game --fallback local/zh-input --ank local/ank194/Data --output $inputDir
if ($LASTEXITCODE) { throw 'merge failed' }
Get-ChildItem -LiteralPath $game -File | Where-Object { $_.Name -match '^(Skyrim|Update)( - .+)?\.(bsa|esm)$' } | Copy-Item -Destination $inputDir
python scripts/convert_all.py --data $inputDir --bin $bin --lang Chinese --out local/ank-data
if ($LASTEXITCODE) { throw 'conversion failed' }
python banana/ank.py audit $inputDir local/ank-data/letters.osk
if ($LASTEXITCODE) { throw 'glyph check failed' }
Set-Content local/ank-data/zh-Hans zh-Hans -Encoding ascii
```

全量转换会重建字库。若复用完整转换目录的独立副本，可追加 `--only records,questai,chargen,world2,ui --redo records,questai,chargen,world2,ui`。空目录缺少模型与纹理索引，不能直接做增量转换。部署时保留 zh-Hans 标记并用启动脚本检查清单。字库检查只核对码点和常见异常字符，需另行检查任务正文换行、物品分类末行和页脚按键位置。

## 在设备上玩

从 BananaOS 的 Ports 中选 **OpenSK**。正常启动进入主菜单。新游戏开场有一段脚本控制的黑屏和缓慢淡入。上屏显示游戏，下屏使用本机 HUD 字体、银灰线框和金色选中标记。按下触摸键会短暂亮起，实体键名称短暂显示在右上角。

- 地图朝北，以金色箭头显示角色朝向。拖动浏览，点 + / − 切换 1、2、4、8、16 倍，Find 回到角色并继续跟随。实心与空心菱形区分已发现和已听说的地点。底图来自本地室外单元高度范围，包含建筑物，只作方位参考。室内使用游戏提供的室外入口定位，不显示地牢平面图。
- 捏脸时点 Zoom 切换镜头，Done 后选 Yes 并确认。取名键盘自动出现，首字替换金色默认名。Shift 切换大小写，Space 插入空格，Erase 退格，Clear 清空，Cancel 返回编辑，Done 确认。可混用上屏手柄键盘。触摸键盘支持英文、数字及部分标点，最多 31 字节。
- SSH 隔离测试配置 companion 在开场直接请求新游戏捏脸，chart 从标题进入。仅这两个测试配置会写下屏预览到 /tmp/opensk-lower.rgba，正常退出时清理。

| RG DS 操作 | 功能 |
| --- | --- |
| A / B | 确认、互动 / 返回，游戏中按住 B 冲刺 |
| X / Y | 跳跃 / 拔出或收起武器，界面中对应三角 / 方块 |
| 左摇杆 / 右摇杆 | 移动 / 视角 |
| 方向键上 / 下 | 收藏夹 / 潜行 |
| 方向键左 / 右 | 切换第一、第三人称 / 龙吼 |
| L / R | 格挡或左手动作 / 攻击或右手动作，菜单里切换页签 |
| Select + X / Select + Y | 等待 / 魔法 |
| Start | 任务、统计和系统菜单 |
| 点按 Select / 按住约 0.35 秒 | 十字菜单 / 物品栏 |
| L + Start / R + Start | 快速存档 / 读入快速存档 |
| Start + Select 同时按住约 1.1 秒 | 结束游戏，回到 BananaOS |
| 下屏四个区域 | 确认、返回、物品栏、日志 |

菜单部分图标沿用 Vita 键位。看到叉号按 A，圆圈按 B。角色创建时用方向键选种族，L / R 换页，按 Start，再按 A 确认，使用屏幕键盘后按 Start 提交。退出前先存档，快捷退出本身不会另存一次。

## Windows 本地构建

在仓库根目录使用 PowerShell。准备 Git for Windows、CMake 3.24 以上、Ninja、Zig、glslang 和 RG DS 的 AArch64 sysroot。脚本使用 `rgds-sdk` 目录下的 `ziglang/zig.exe`、`sysroot/include` 和 `sysroot/lib`，优先使用 `tools/cmake/data/bin` 和 `tools/bin` 提供的 CMake 和 Ninja。需要 SDL2、libdrm、Vulkan 的头文件和链接库。glslang 需支持 `-V --vn`，可放入 `local/tools` 或加入 PATH。

```powershell
./banana/build.ps1 -Sdk ../rgds-sdk -Glslang ./local/tools/glslang.exe -Fresh
./banana/check.ps1 -Sdk ../rgds-sdk
```

本次使用 Zig 0.13.0、CMake 3.31.6、Ninja 1.11.1、glslang 16.7.0、Python 3.12.16。目标为 `aarch64-linux-gnu.2.28`。着色器在构建时转为 SPIR-V 并嵌入 ELF，设备上无需编译器。

`build/banana` 存放中间文件，`build/opensk` 为部署程序。增量编译可去掉 `-Fresh`。检查脚本验证 AArch64 ELF、合成纹理解码、启动脚本语法、上游图形依赖约束和私有文件隔离。

### 独立准备 SDK

已有 `rgds-sdk` 时请直接复用，无需执行本节。新目录只需以下布局，其他工程的源码、启动程序和数据均不参与编译。

```text
rgds-sdk/
  ziglang/zig.exe             # 保留 Zig 的 lib 目录
  tools/cmake/data/bin/       # 也可由 PATH 提供 cmake.exe
  tools/bin/                  # 也可由 PATH 提供 ninja.exe
  sysroot/include/
    SDL2/                    # 实测 SDL 2.32.10
    vulkan/                  # 实测 VK_HEADER_VERSION 182
    libdrm/                  # DRM UAPI 头
    xf86drm.h
    xf86drmMode.h
  sysroot/lib/
    libSDL2.so
    libdrm.so
    libvulkan.so
```

头文件使用对应版本的公开开发包。此次链接库的 SHA-256 与设备的 SDL2、libdrm 和 Vulkan 加载器一致。仅需链接副本，运行时使用设备安装的库。以下命令适用于已准备好头文件和工具链的空库目录，先改设备地址，在系统菜单空闲时执行。

```powershell
$Device = 'root@设备地址'
$Identity = "$HOME/.ssh/rgds"
$Lib = '../rgds-sdk/sysroot/lib'
New-Item -ItemType Directory -Force $Lib | Out-Null
$Rt = ssh -i $Identity $Device 'sh /data/store/apps/peel3ds/runtime/vulkan.sh pick'
if ($LASTEXITCODE -or $Rt -notmatch '^/data/store/apps/peel3ds/runtime/vulkan/[a-zA-Z0-9_.-]+$') { throw 'Vulkan runtime unavailable' }
scp.exe -O -i $Identity "${Device}:/usr/lib/libSDL2.so" "$Lib/libSDL2.so"
scp.exe -O -i $Identity "${Device}:/usr/lib/libdrm.so" "$Lib/libdrm.so"
scp.exe -O -i $Identity "${Device}:$Rt/lib/libvulkan.so.1" "$Lib/libvulkan.so"
```

### 可选的 ARM64 回归测试

先构建主程序，测试会链接其中的世界模块。以下命令只编译测试。若要直接在 RG DS 上运行，先回到系统菜单并改好设备地址，再执行第二条。设备版脚本会重新编译，无需先运行第一条。

```powershell
./banana/test-device.ps1 -Sdk ../rgds-sdk
./banana/test-device.ps1 -Sdk ../rgds-sdk -Device 'root@设备地址' -Identity "$HOME/.ssh/rgds"
```

包含分配、排序、远景遮挡与网格范围、灯光范围与淡入、骨骼蒙皮、绘制参数、纹理解码与布局、视野剔除、地形细节选择、ASTC 缓存回退和绘制变换、角色 LOD 索引范围、云层裁剪与可见性、网格分段与包围盒共 18 个合成测试。它们使用临时目录，校验 SHA-256 后运行，结束后清理。无需游戏数据或 GPU 驱动切换。游戏运行时脚本会拒绝上传。

## 准备个人数据

另需 Python 3.9 以上、FFmpeg、Windows 自带的 curl 和 tar。将参数改为本机的英文游戏 Data 路径。单独保留原始安装目录，避免混入 Mod 或非原版档案。脚本使用指定版本的[上游 Windows 转换器](https://github.com/j-w-i/OpenSK-Vita/releases/tag/v1.3.0)，校验 SHA-256 后只解出工具。游戏资源和存档不进入 Git。

```powershell
./banana/prepare.ps1 -Data 'D:/SteamLibrary/steamapps/common/Skyrim/Data' -Python python -FFmpeg ffmpeg.exe
```

- 默认转换英文文本、地图、人物、任务、菜单等内容，另外转换音效、环境声和上游首批任务语音。没有启用音乐、全游戏额外语音和城市预计算可见性。
- `-SkipAudio` 可跳过音频，`-AudioOnly` 可在现有转换结果上补装音频。`-CityVisibility` 可另算围墙城市可见性，默认关闭。跳过某个步骤会保留以前已生成的文件。
- 上游 `opensk_manifest.txt` 的 `complete no` 包括本项目主动省略的阶段。请保留真实标志。部署会检查已转换文件的长度、格式版本和 SHA-256。此次设备数据约 3.8 GiB，转换时另需临时空间。

## 部署与回滚

通过局域网 SSH 安装到自己的设备。先确认已知主机密钥和 SSH 私钥可用，设备停在 BananaOS 菜单。系统需要自带 `/data/store/apps/peel3ds/runtime/vulkan.sh`、匹配当前内核的驱动、SDL2 和 libdrm。构建脚本和仓库均不携带专有驱动。

```powershell
$Device = 'root@设备地址'
$Identity = "$HOME/.ssh/rgds"
./banana/deploy.ps1 -Device $Device -Identity $Identity -DataOnly
./banana/deploy.ps1 -Device $Device -Identity $Identity -Publish
ssh -i $Identity $Device 'sh /data/roms/ports/OpenSK.sh --check'
```

`-DataOnly` 按本地清单增量安装转换包、菜单和清单，并检查可选的三份音频包。普通更新只需重新构建，再运行带 `-Publish` 的命令。传输文件先进入独立暂存目录，逐个校验后替换。安装程序在更新可执行文件前会用新启动脚本预检设备和数据。安装脚本拒绝正在运行的 OpenSK 和同名的非本项目启动器。`--check` 不会切换 GPU。

| 路径 | 用途 |
| --- | --- |
| `/data/roms/ports/OpenSK.sh` | 公开入口 |
| `/data/roms/ports/opensk-banana/` | 独立安装根目录 |
| `bin/opensk`、`launch.sh` | AArch64 程序和目录内启动脚本 |
| `data/` | 本人的转换结果 |
| `saves/`、`test-saves/` | 正式存档和测试存档 |
| `logs/start.log` | 启动、帧率、任务、存档和驱动日志，超过 2 MiB 后下次启动轮换为 `previous.log` |

入口由 BananaOS 前端启动，前端先释放 DRM 和音频。不要从正在显示菜单的 SSH 会话直接执行图形程序。启动器临时复制可执行文件到 `/tmp`，由设备系统提供的脚本切换 GPU 并监护。正常退出或收到终止信号后恢复 Panfrost 和启动时的调频策略，菜单返回后再由前端切回省电模式。

原版工程、原版菜单入口和存档互不依赖。要撤下本移植版，可在退出后将 `OpenSK.sh` 移出 Ports 并保留安装目录和存档。重新部署不会删除正式存档。

## 复测与排障

1. 退出游戏回到系统菜单。可以先执行以下无画面检查，在测试存档目录中加载游戏逻辑、运行 120 帧，不会接管显示、音频或切换 GPU。无画面模式的速度不能用作游戏帧率。

   ```powershell
   ssh -i $Identity $Device 'cd /data/roms/ports/opensk-banana && OSK_HEADLESS=1 OSK_TEST=1 sh launch.sh 120 && tail -8 logs/start.log'
   ```

2. 需要对比帧率时，运行下面的第一条 SSH 命令，随后从 **Ports → OpenSK** 启动一次。等约 267 秒自动返回菜单，再下载日志。第二组同样操作。两轮都保持上屏原生 640×480、同一套数据和音频设置，不碰摇杆或按键。每次启动会消耗一个标记，测试使用 `test-saves/`。正常的下一次启动会返回主菜单。

   ```powershell
   ssh -i $Identity $Device 'echo serial >/run/opensk-banana-benchmark'
   # 在设备上启动一次，等返回系统菜单后再执行下一行
   scp.exe -O -i $Identity "${Device}:/data/roms/ports/opensk-banana/logs/start.log" local/serial.log

   ssh -i $Identity $Device 'echo parallel >/run/opensk-banana-benchmark'
   # 再次启动并等返回系统菜单
   scp.exe -O -i $Identity "${Device}:/data/roms/ports/opensk-banana/logs/start.log" local/parallel.log

   python banana/report.py local/serial.log local/parallel.log
   python banana/report.py --start 147 --end 211 local/serial.log local/parallel.log
   ```

3. 查看最后一段日志的 `run mode=intro`、`capture=0`、`audio=1` 和 `test=1`。串行应有 `serial=1`，默认并行应有 `serial=0`。如已写入标记但希望取消，退出游戏后执行 `ssh -i $Identity $Device 'rm -f /run/opensk-banana-benchmark'`。
4. 如画面异常，先检查 `scanout: DRM PRIME`、`DSI-2`、`DSI-1` 和 `input:`。PRIME 导入失败会回退到 CPU 拷贝，速度会降低。启动器还支持设置 `OSK_COPY=1` 强制回退、`OSK_MUTE=1` 禁用音频、`OSK_INPUT_TRACE=1` 记录按键。仅将调试选项设在本机测试环境，测试后恢复入口。
5. 每次返回后检查日志末尾的退出码和驱动恢复记录。两块屏幕应显示 `enabled`，Panfrost 已载入，临时的 Mali 模块和占用标记消失。若仍被占用，先检查是否有程序运行，避免手工强卸驱动或清除占用标记。

   ```powershell
   ssh -i $Identity $Device 'tail -6 /data/roms/ports/opensk-banana/logs/start.log; cat /sys/class/drm/card*-DSI-*/enabled /sys/class/devfreq/fde60000.gpu/governor; test -d /sys/module/panfrost && test ! -d /sys/module/mali_kbase && test -c /dev/dri/renderD128 && test ! -e /run/peel-gpu && test ! -e /run/opensk-banana && echo GPU-OK'
   ```

### 其他一次性测试

同一个标记文件还支持以下值。下次从 Ports 启动时生效一次，仍使用测试存档和 267 秒时限。

| 值 | 作用 |
| --- | --- |
| `reference` | 保持 CPU 与 GPU 并行，关闭按物体筛选点光源和更窄的视野剔除，用于测量第二轮优化前的帧率 |
| `verify` | 每 120 帧从同一游戏状态渲染两遍三维场景，在内存中检查每个 RGB 通道，忽略界面与透明度通道 |
| `test` | 进入主菜单，允许单独测试读档和操作，不影响正式存档 |

```powershell
ssh -i $Identity $Device 'echo verify >/run/opensk-banana-benchmark'
# 在设备上启动一次并等待退出
scp.exe -O -i $Identity "${Device}:/data/roms/ports/opensk-banana/logs/start.log" local/verify.log
python banana/report.py --verify local/verify.log
python banana/test_report.py
```

`verify` 会强制串行，结果不能用于测速。检查脚本只分析最近一次会话，报告至少一个通道发生变化的像素总数、变化超过 1 级的像素总数和最大通道差。缺少正常退出、驱动恢复记录或通道差超过 1 级时返回非零值。

## 移植范围

- 保留上游的世界流送、动画、脚本、任务、存档与菜单逻辑。平台接入点为 `banana/main.c` 和 `banana/session.c`。Vita 的渲染后端仍由原构建目标选用。
- `vk.c`、`display.c` 负责 Vulkan 离屏渲染、DMA-BUF 导入和 KMS 三缓冲翻页。两套命令池和上传缓冲允许 CPU 准备下一帧时 GPU 执行上一帧。完成栅栏之后再回收旧贴图、顶点和界面资源。上屏每一帧来自实际渲染，没有插帧。
- `render.c` 使用与上游相同的球形包围体测试。超出点光源半径的物体只需计算环境光和太阳光。全不透明且没有额外材质效果时，片元着色器还可省去裁剪分支。4:3 摄像机在绘制静态物体前额外检查左右边界，动态角色保留保守范围。
- `texture.c` 解码矩形 Morton 排列和 BC1 至 BC5 等格式。世界、蒙皮人物、分层地形、雾、部分光源、粒子、火焰和菜单使用移植版着色器。天空、水面、特效、光照和后处理经过简化，未实现完整阴影与折射。部分网格和材质仍会跳过。
- 真机验证覆盖主菜单、新游戏、马车、角色创建和命名、龙袭击、海尔根恢复控制（MQ101 阶段 160）、移动、快速存读档、重新启动后继续、物品预览、世界及局部地图、下屏日志按钮和退出。音频确认了 ALSA 48 kHz 双声道和非静音数据块，未做人工听音验收。
- 本次只测试了开场和上述界面。后续任务、长期存档、其他设备和其他语言没有完整验证。请使用移植版自己的存档，不要导入 PC 版存档或安装 PC 版 Mod。

## 真机性能记录

第一轮使用同一份开发版程序（SHA-256 前 12 位 `9c6a284c90ca`）做串行和并行对照。两轮开启游戏音频，使用 DRM PRIME，关闭抓帧。取每轮开场后第 60 到 258 秒的相同时间段。均值按累计渲染帧数除以时间计算，在两侧采样点间线性插值。其余统计来自区间内 97 个完整报告窗口，每个约两秒。

| 提交方式 | 平均 FPS | 最低窗口 | P10 | 中位数 | 最高窗口 |
| --- | ---: | ---: | ---: | ---: | ---: |
| 串行 | 26.26 | 22.33 | 23.12 | 25.36 | 33.29 |
| CPU 与 GPU 并行 | 35.47 | 29.24 | 31.12 | 33.82 | 47.07 |

并行平均帧率增加 35.1%。取第 147 到 211 秒，平均为 25.48 和 34.45 FPS。两轮退出码为 0，恢复了 Panfrost。并行消除了部分等待，日志中每帧提交与等待合计的窗口中位数由 28.76 ms 降到 16.16 ms。该值包含 CPU 等待栅栏和提交命令的开销，不能直接当作 GPU 渲染耗时。

这些结果只对应 RG DS 上的 OpenSK 开场。最慢窗口是区间帧率，无法描述单帧卡顿。场景脚本、流送和温度会造成波动。

### 光照和可见性优化验证

`2400bb9` 的渲染改动使用同帧对照做过检查。开场 267 秒中抽取 69 组场景，合计 21,196,800 个像素位置，RGB 每通道最大差值为 0。抽样场景的绘制调用从 56,904 次降至 52,588 次，另有 25,793 次绘制可以跳过点光源计算。对照未覆盖地图、菜单、后续任务和所有材质。

正式入口连续运行 267 秒，累计渲染 12,099 帧。使用 DRM PRIME，音频开启，无截图和插帧。两次测量均统计第 60 至 258 秒，各包含 97 个完整窗口。下列数字只描述 OpenSK 引擎，不能直接套用到原 PC 版程序。

| 同一程序的模式 | 平均 FPS | 最低窗口 | P10 | 中位数 | 最高窗口 |
| --- | ---: | ---: | ---: | ---: | ---: |
| 关闭第二轮优化（reference） | 35.51 | 29.19 | 30.97 | 34.09 | 46.21 |
| 默认设置（parallel） | 44.32 | 33.89 | 36.53 | 42.68 | 60.26 |

两轮使用同一份可执行文件（SHA-256 前 12 位 `060aed7950b1`）。打开光源筛选和 4:3 视野剔除后，平均帧率提高 24.8%。第 147 到 211 秒的海尔根路段，平均帧率从 34.47 提升到 43.17 FPS。两轮游戏逻辑耗时的窗口中位数均为 6.84 ms，提交和等待从 16.06 ms 降到 11.22 ms。最高窗口反映应用记录的帧数，采样边界和预提交会影响它，无法据此推断屏幕刷新率。两轮程序退出码均为 0，设备菜单恢复后两块面板启用，Panfrost 已恢复到省电模式。

在默认设置最后约 168 秒内，每 4 秒读取一次进程和系统状态，得到 43 个样本。进程驻留内存的峰值读数为 773 MiB，系统可用内存最低读数为 2,013 MiB，GPU 频率均为 800 MHz。这些采样不能排除任务后期、室内外切换等情况下出现短时峰值。

另一次从新游戏到海尔根的交互测试持续约 526 秒，共 20,500 帧。第 494 秒左右到达 MQ101 阶段 160。该次运行使用较早的移植版，独立于上述性能测量。

安装后的 `2400bb9` 重新加载了这份测试快存。通过设备输入事件移动后，R + Start 读档将位置还原，点击下屏日志按钮打开任务菜单。向该测试进程发送 TERM 后游戏正常退出。再次不带标记从 Ports 启动，日志显示 `mode=title`、`test=0`，主菜单渲染约 60 FPS。Start + Select 正常返回系统，正式存档目录仍为空。

本次 12 项设备合成测试全部通过。视野剔除测试在 200 轮中与标量参考结果一致，远景范围测试覆盖 196,608 组遮挡掩码。Windows 纹理解码测试和四项日志分析测试也已通过。未在本次工作中构建或验证 Vita 版本。
