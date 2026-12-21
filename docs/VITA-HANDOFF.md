# Dead Space Mobile Restored Vita 交接

更新日期为 2026-12-21。这个文件描述当前可以复现的状态，接手者应先读它，
再读 `docs/VITA-PORT-STATUS.md` 和 `docs/VITA-AOT-EXPERIMENT-20261221.md`。

## 维护边界

- 唯一维护仓库为 `F:\DeadSpaceMobile-Restored-VITA`。
- 远端为 `https://github.com/SomJsA/DeadSpaceMobile-Restored-VITA.git`。
- Android、iOS、Windows 和 desktop 源仓库只读。
- IPA、游戏资源、存档、密钥、着色器模块、AOT 生成源码、AOT 对象、Vita3K
  状态和运行证据全部在仓库外。
- Git 当前只有三个受维护文件有未提交改动，分别是
  `vita/vita_aot_probe.c`、`docs/VITA-PORT-STATUS.md` 和
  `docs/VITA-AOT-EXPERIMENT-20261221.md`。

## 工具链和输入

| 项目 | 路径 | 访问方式 |
| --- | --- | --- |
| VitaSDK | `F:\VitaSDK` | 可读写构建工具链 |
| Vita3K | `F:\Vita3K-install\app\Vita3K.exe` | 有界 SDL 运行 |
| iOS 源代码 | `F:\DeadSpaceMobile-Restored-ios-source` | 只读，翻译器和 ABI 参考 |
| Android 源代码 | `F:\DeadSpaceMobile-Restored-android-source` | 只读，宿主行为参考 |
| IPA | `F:\Virtual Machines\runs\DeadSpaceLegacy\R6-WinX86-20261202-093123\GuestInput-Installer\DeadSpace-1.3.34.ipa` | 只读，不复制进仓库 |
| 来宾 AOT 输入 | `F:\VitaSDK-install\dsmr-aot-input-20261221-run2` | 外部缓存 |
| 来宾内存 | `F:\VitaSDK-install\dsmr-guest-memory-20261221-run14.bin` | 外部缓存，状态目录使用硬链接 |

可选的 `libshacccg.suprx` 位于
`D:\BaiduNetdiskDownload\libshacccg.suprx提取好的插件\3.25M版插件\libshacccg.suprx`，
当前实验没有把它装入 VPK，也没有以它作为游戏画面证据。

## 已完成节点

1. 建立独立 Vita 仓库和公开构建脚本。
2. 验证 ARMv7/Thumb AOT 输入，保留 Mach-O SHA-256
   `4732db2574300a5407b783c72e0caa6002e961441379cbb86ef5780fa06d36f0`。
3. Vita3K 能在外部状态目录中安装并启动只含 `eboot.bin` 与
   `sce_sys/param.sfo` 的 VPK。
4. AOT 真实入口已经执行过 56,000 余次分派，经过 `UIApplicationMain`、
   AppDelegate、分配器初始化、设备 ID、钥匙串、请求对象、组件初始化、
   NSUserDefaults、标签和 EA 配置对象。
5. 宿主已经有 Mach-O 导入表、Objective-C 类元数据 IMP 查找、基础对象分配、
   Foundation 路径和文件元数据选择子、网络可达性最小 HLE、`load/save` HLE。

## 当前可复现运行

### 稳定基线

- VPK：`F:\VitaSDK-install\dsmr-aot-vpk-20261226-nodefix128\dsmr-aot-probe.vpk`
- 状态：`F:\VitaSDK-install\dsmr-vita3k-state-aot-nodefix128`
- 用途：验证 `save` HLE 后的稳定启动链
- 真实停点：`0x0058cb4c`
- 分派数：`56,618`
- 统计：`gl=0`、`audio=0`、`file=0`

### 最新实验基线

- VPK：`F:\VitaSDK-install\dsmr-aot-vpk-20261226-nodefix141\dsmr-aot-probe.vpk`
- SHA-256：`c85419455cc30a3caf4034b6b5e479d5a628b2371f781f4b79dbc5c7592fb6cb`
- 状态：`F:\VitaSDK-install\dsmr-vita3k-state-aot-nodefix141`
- 分派数：`56,619`
- 停点：`0x00589900`，`DS_AOT_MISSING_PC`
- 说明：这一版加入了实验性 SjLj 空异常帧旁路，只用于定位栈恢复问题，不能作为
  正式运行时修复或游戏可玩性证据。

运行模式使用 Windows 反斜杠的 `pref-path`，自定义配置通过 `-f -c <config.yml>
--keep-config` 载入，VPK 通过 SDL 前端的内容路径启动。每次运行应限定在 25 秒
左右，并在退出后确认没有 `Vita3K.exe` 残留。

## 未完成和真实阻塞

- 还没有真实游戏画面、首章入口、输入、音频或存档验收。
- `gl=0`、`audio=0`、`file=0`，说明当前仍停留在平台和组件初始化。
- `0x0058cb4c` 位于 Thumb TBB/SjLj 异常恢复边界。当前来宾栈记录为空，
  `0x005898ef` 的恢复路径会从空记录取出 PC 0。
- VitaSDK `vita-elf-create` 在包含 `save` 新 AOT 分片的 ELF 上发生
  `0xC0000374` 本机崩溃，因此暂时使用 `load/save` 宿主 HLE，保留上一批可封装
  的 AOT 对象。
- Objective-C 宿主返回值仍有合成对象，不能假设已经等同 UIKit/Foundation。

## 下一步顺序

1. 只读核对 SjLj 注册记录的来宾栈布局，修正返回地址和模式位，移除实验性旁路。
2. 在同一有界运行里看到第一个真实 `_open`、`sceIoOpen` 或等价资源读取，并把
   资源根映射到 `ux0:data/DeadSpaceMobileRestored`。
3. 接 OpenGL ES 最小导入，第一目标是记录真实游戏绘制调用和一张 Vita3K 帧图。
4. 接输入、音频和保存，分别增加可复现实验命令和退出清理。
5. 只有同一运行同时具备资源读取、游戏自身画面、输入、音频和保存，才把目标标为
   “新档进入第一章可玩”。

## 空间策略

- 不复制 IPA、来宾资源或整个 AOT 生成树到仓库。
- 增量对象目录优先使用 NTFS 硬链接复用未变化对象。
- Vita3K 状态目录中的 `guest-memory.bin` 使用硬链接，逻辑大小不能相加估算实际
  占用。
- VPK 和状态目录只保留当前基线、最新实验和必要回退点，清理前先保留 SHA-256
  和运行报告。
- 仓库只提交 Vita 源码、构建脚本和公开文档。`*.elf`、`*.velf`、`*.self`、
  `*.vpk` 和 `work/` 已被 `.gitignore` 排除。

## 接手后的第一条命令

```powershell
Set-Location -LiteralPath 'F:\DeadSpaceMobile-Restored-VITA'
$env:VITASDK = 'F:\VitaSDK'
python -B vita\probe.py
git status --short
```

需要复现实验时，先使用“稳定基线”运行，不要直接把实验性 SjLj 旁路当成完成状态。
