# Dead Space Mobile Restored Vita 状态

## 维护范围

唯一维护仓库是 `F:\DeadSpaceMobile-Restored-VITA`，远端为
`https://github.com/SomJsA/DeadSpaceMobile-Restored-VITA.git`。该远端在接手时没有提交。
Android、iOS、PC 和 desktop 仓库只作为只读来源。

目标是把 `SomJsA/DeadSpaceMobile-Restored` 的 iOS 1.3.34 运行链带到
Vita，先在 Vita3K 建立可复现的启动路径，再验证真实游戏入口。

## 已核对的来源

| 来源 | 远端停点 | 用途 |
| --- | --- | --- |
| Mobile Restored hub | `b9cac06cf63488f047d802c0dda90d1f1964d7f2` | 项目目标、平台表和发布说明 |
| Android source | `6388d9aed47b07e59f2d32dc63664f4babc9b8b7` | HyperHLE Android 宿主和运行时参考 |
| iOS source | `e95af857959faaa049d2ff205d43c4a617159e87` | ARMv7 AOT 输入、翻译器和 iOS HLE 参考 |
| VitaSDK | `F:\VitaSDK` | ARMv7 hard-float 编译、SELF 和 VPK 工具 |
| Vita3K | `F:\Vita3K-install\app\Vita3K.exe` | 有界模拟器复现 |

iOS AOT 工具明确要求以下用户提供的输入。仓库只记录指纹，不保存文件。

- bundle ID `com.ea.deadspace.bv`
- bundle version `1.3.34`
- ARMv7 Mach-O `Dead Space`，18,428,848 字节
- executable SHA-256 `4732db2574300a5407b783c72e0caa6002e961441379cbb86ef5780fa06d36f0`
- 推荐的 bundled IPA SHA-256 `1381cbd7de15bcaf8085edf8f191cc54261c00376087d4893ac62fb9b9f2da1c`

## 当前真实停点

Vita 目标仓库尚无游戏运行时和提交。已确认可复用的技术边界是

1. 原版 iOS 游戏切片为 ARMv7/Thumb，不是 ARM64 来宾指令。
2. `tools/ios-ci/guest_aot/translate.py` 生成 freestanding C，并通过
   `DSAotFrame`、内存回调、SVC 和 ABI 版本与宿主通信。
3. VitaSDK 提供 `arm-vita-eabi-gcc/g++`、`vita-elf-create`、
   `vita-make-fself`、`vita-mksfoex` 和 VPK 打包工具。
4. 生成 AOT 单元和用户 IPA 保持在仓库外。真实 IPA 入口已经在 Vita3K
   执行到分配器析构链，但还没有资源读取、游戏画面或首章证据。

第一轮工作建立了无数据探针和真实 IPA AOT 停点。探针通过合成 ARMv7/Thumb
指令验证翻译器和 Vita ABI，随后链接最小 Vita SELF 并打包 VPK。真实 IPA
实验已能在 Vita3K 中加载扁平 Mach-O 并执行入口。当前探针已经登记 Mach-O
dyld bind 结果，建立外部符号桩表，并提供最小 Objective-C/UIKit 宿主对象。
它能从 `UIApplicationMain` 走到 AppDelegate、静态库初始化、EASTL 分配表和
后续游戏代码。最近一次有界运行执行 58,983 次分派后停在分配器析构链的栈恢复
路径，统计为 `objc=497`、`gl=0`、`audio=0`、`file=0`。这是真实来宾执行进展，
仍不是真实游戏画面或可玩性证据。

最近一次受限 Vita3K 运行使用外部状态目录
`F:\VitaSDK-install\dsmr-vita3k-state-aot-run60`，VPK SHA-256 为
`a4ebe0db4ab0f300247f2bfb84ba948b349b81f2e2dcbe02d2bebbda1ffef642`。
停点记录为 PC `0x003846f8`，故障编码 `0xe8bd0d00`，原因是分配器析构链的
来宾栈内容仍未被完整恢复。探针中的对象、返回地址和哈希表修复只用于恢复真实
调用链，不能冒充 UIKit 或游戏实现完成。

## 2026-12-21 延续运行证据

后续有界运行已经修正 Objective-C IMP 的 Thumb 模式恢复、分配器哈希表节点、
Foundation 路径与文件元数据选择子，并把 `load/save` 作为宿主对象操作处理。
最新可复现状态目录为 `F:\VitaSDK-install\dsmr-vita3k-state-aot-nodefix141`，
VPK SHA-256 为 `c85419455cc30a3caf4034b6b5e479d5a628b2371f781f4b79dbc5c7592fb6cb`。
有界运行执行 56,619 次分派，实验性 SjLj 旁路后的停点为 `0x00589900`，故障编码为
`DS_AOT_MISSING_PC`。旁路只用于确认空异常帧的影响，不能作为正式运行时修复。
Objective-C 尾部已经经过 `save`、EA 配置对象和 `stringWithFormat:`。统计仍为
`gl=0`、`audio=0`、`file=0`，因此尚未取得真实资源读取、画面、音频、输入或第一章证据。

这些增量对象、VPK 和状态目录均在仓库外。访客内存文件使用硬链接复用，不能把
目录的逻辑大小相加当作实际磁盘占用。最新代码改动仍集中在
`vita/vita_aot_probe.c`，尚未提交，原因是当前停点仍未达到 P3 验收。

## 阶段目标和验收

### P0 交接与可复现性

- 目标仓库、来源停点和数据边界写入文档。
- `vita/probe.py` 在主机上检查 VitaSDK 工具和 32 位 ABI。
- `vita/build_probe.py` 生成只含 `eboot.bin` 与 `sce_sys/param.sfo` 的 VPK。

### P1 AOT 启动切片

- 接受外部 IPA，运行来源的 Mach-O 指纹和 bundle 校验。
- 生成并校验 AOT C 分片、翻译记录和编译清单。
- 在 Vita 上映射来宾镜像、执行入口前的初始化和第一批 HLE SVC。
- 每次停点记录来宾 PC、Thumb 状态、SVC 编号和原因。

### P2 平台宿主

- 先接文件和目录、时钟、线程、内存、输入、音频和生命周期。
- 再接 UIKit/CoreGraphics/OpenGLES 的最小调用面，并保持 960×544
  或明确的缩放策略。
- 资源根目录使用 `ux0:data/DeadSpaceMobileRestored`，保存目录独立。

### P3 游戏验收

- 新档进入主菜单并能启动第一章。
- 同一次有界运行中确认真实游戏资源读取、游戏自身呈现、按键、音频和保存。
- 保留仓库外的日志与帧图，记录 Vita3K 版本、VPK SHA-256、输入指纹、
  内存峰值和退出原因。

## 风险清单

- VitaSDK 没有 Rust 标准运行时。现有 touchHLE/HyperHLE 宿主是 Rust，
  需要把 AOT C ABI 接到新的 C/C++ Vita 宿主，或建立可行的 Rust 目标层。
- AOT 生成物依赖具体 IPA 指纹，不能使用其它版本的 ARMv7 二进制混用。
- Objective-C、Mach-O dyld、UIKit、CoreGraphics、OpenGLES、音频和线程
  服务的调用面远大于数据无关的探针。
- Vita3K 通过不能替代实体 Vita 的时序、内存和着色器验证。
- 运行目录、模拟器进程和日志必须有超时、清理和退出状态，避免后台持续运行。

## 下一步

1. 完成当前分配器析构链的栈恢复和回调对象布局，消除 `0xe8bd0d00`。
2. 把已验证的最小 Objective-C/UIKit 宿主扩展为类/实例方法表，避免继续依赖
   通用对象回退。
3. 处理第一个真实文件、OpenGL ES 和音频导入，记录首个游戏渲染调用，再接入
   VitaGL/OpenGL ES、输入和存档路径，验证第一帧和第一章。

